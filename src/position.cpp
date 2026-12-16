#include "position.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <sstream>

#include "movegen.h"

namespace Zobrist {
Key psq[12][64];
Key ep[8];
Key castling[16];
Key side;

void init() {
    uint64_t s = 0x9E3779B97F4A7C15ULL;
    auto rnd = [&]() {
        s ^= s >> 12;
        s ^= s << 25;
        s ^= s >> 27;
        return s * 2685821657736338717ULL;
    };
    for (auto& p : psq)
        for (auto& k : p) k = rnd();
    for (auto& k : ep) k = rnd();
    for (auto& k : castling) k = rnd();
    side = rnd();
}
} // namespace Zobrist

namespace {
const char* PieceChars = "PNBRQKpnbrqk";

struct CastleMaskInit {
    int mask[64];
    CastleMaskInit() {
        for (int& m : mask) m = 15;
        mask[E1] &= ~(CASTLE_WK | CASTLE_WQ);
        mask[H1] &= ~CASTLE_WK;
        mask[A1] &= ~CASTLE_WQ;
        mask[E8] &= ~(CASTLE_BK | CASTLE_BQ);
        mask[H8] &= ~CASTLE_BK;
        mask[A8] &= ~CASTLE_BQ;
    }
} const CastleMask;
} // namespace

Position::Position() { setFEN(START_FEN); }

void Position::put(Piece p, int s) {
    Bitboard b = sqBB(s);
    if (recording) recording->add(p, -1, s);
    board[s] = p;
    byPiece[colorOf(p)][typeOf(p)] |= b;
    byColor[colorOf(p)] |= b;
    occ_ |= b;
}

void Position::remove(int s) {
    Piece p = board[s];
    if (recording) recording->add(p, s, -1);
    Bitboard b = sqBB(s);
    byPiece[colorOf(p)][typeOf(p)] ^= b;
    byColor[colorOf(p)] ^= b;
    occ_ ^= b;
    board[s] = NO_PIECE;
}

void Position::movePiece(int from, int to) {
    Piece p = board[from];
    if (recording) recording->add(p, from, to);
    Bitboard ft = sqBB(from) | sqBB(to);
    byPiece[colorOf(p)][typeOf(p)] ^= ft;
    byColor[colorOf(p)] ^= ft;
    occ_ ^= ft;
    board[to] = p;
    board[from] = NO_PIECE;
}

Bitboard Position::attackersTo(int s, Bitboard occ) const {
    return (BB::PawnAttacks[BLACK][s] & byPiece[WHITE][PAWN]) |
           (BB::PawnAttacks[WHITE][s] & byPiece[BLACK][PAWN]) |
           (BB::KnightAttacks[s] & pieces(KNIGHT)) |
           (BB::bishopAttacks(s, occ) & (pieces(BISHOP) | pieces(QUEEN))) |
           (BB::rookAttacks(s, occ) & (pieces(ROOK) | pieces(QUEEN))) |
           (BB::KingAttacks[s] & pieces(KING));
}

void Position::updateCheckInfo() {
    StateInfo& s = states.back();
    Color us = stm, them = ~stm;
    int ksq = kingSq(us);
    s.checkers = attackersTo(ksq, occ_) & byColor[them];
    s.pinned = 0;
    Bitboard snipers = (BB::rookAttacks(ksq, 0) & (byPiece[them][ROOK] | byPiece[them][QUEEN])) |
                       (BB::bishopAttacks(ksq, 0) & (byPiece[them][BISHOP] | byPiece[them][QUEEN]));
    while (snipers) {
        int sn = popLsb(snipers);
        Bitboard b = BB::BetweenBB[ksq][sn] & occ_;
        if (b && !moreThanOne(b) && (b & byColor[us])) s.pinned |= b;
    }
}

bool Position::setFEN(const std::string& fenStr) {
    std::istringstream ss(fenStr);
    std::string bd, side, cast, ep;
    int hm = 0, fm = 1;
    if (!(ss >> bd >> side)) return false;
    if (!(ss >> cast)) cast = "-";
    if (!(ss >> ep)) ep = "-";
    if (!(ss >> hm)) hm = 0;
    if (!(ss >> fm)) fm = 1;

    // Parse into temporaries first so a malformed FEN leaves the position untouched.
    Piece tmp[64];
    for (Piece& p : tmp) p = NO_PIECE;
    int sq = 56, kings[2] = {0, 0};
    for (char c : bd) {
        if (c >= '1' && c <= '8') {
            sq += c - '0';
        } else if (c == '/') {
            sq -= 16;
        } else {
            const char* idx = std::strchr(PieceChars, c);
            if (!idx || sq < 0 || sq > 63) return false;
            Piece p = Piece(idx - PieceChars);
            if (typeOf(p) == KING) kings[colorOf(p)]++;
            tmp[sq++] = p;
        }
    }
    if (kings[WHITE] != 1 || kings[BLACK] != 1) return false;

    std::memset(byPiece, 0, sizeof(byPiece));
    std::memset(byColor, 0, sizeof(byColor));
    occ_ = 0;
    for (int s = 0; s < 64; ++s) {
        board[s] = NO_PIECE;
        if (tmp[s] != NO_PIECE) put(tmp[s], s);
    }
    stm = (side == "b") ? BLACK : WHITE;

    StateInfo s;
    for (char c : cast) {
        if (c == 'K' && board[E1] == W_KING && board[H1] == W_ROOK) s.castling |= CASTLE_WK;
        if (c == 'Q' && board[E1] == W_KING && board[A1] == W_ROOK) s.castling |= CASTLE_WQ;
        if (c == 'k' && board[E8] == B_KING && board[H8] == B_ROOK) s.castling |= CASTLE_BK;
        if (c == 'q' && board[E8] == B_KING && board[A8] == B_ROOK) s.castling |= CASTLE_BQ;
    }
    if (ep.size() == 2 && ep[0] >= 'a' && ep[0] <= 'h' && (ep[1] == '3' || ep[1] == '6')) {
        int e = makeSq(ep[0] - 'a', ep[1] - '1');
        // Only keep the e.p. square if a pawn can actually capture there.
        if (BB::PawnAttacks[~stm][e] & byPiece[stm][PAWN]) s.ep = e;
    }
    s.rule50 = std::max(0, hm);
    gamePly_ = std::max(0, 2 * (fm - 1)) + (stm == BLACK ? 1 : 0);

    for (int q = 0; q < 64; ++q) {
        if (board[q] == NO_PIECE) continue;
        s.key ^= Zobrist::psq[board[q]][q];
        if (typeOf(board[q]) == PAWN) s.pawnKey ^= Zobrist::psq[board[q]][q];
    }
    if (stm == BLACK) s.key ^= Zobrist::side;
    if (s.ep != NO_SQ) s.key ^= Zobrist::ep[fileOf(s.ep)];
    s.key ^= Zobrist::castling[s.castling];

    states.clear();
    states.reserve(1024);
    states.push_back(s);
    updateCheckInfo();
    return true;
}

std::string Position::fen() const {
    std::string out;
    for (int r = 7; r >= 0; --r) {
        int empty = 0;
        for (int f = 0; f < 8; ++f) {
            Piece p = board[makeSq(f, r)];
            if (p == NO_PIECE) {
                ++empty;
            } else {
                if (empty) out += char('0' + empty), empty = 0;
                out += PieceChars[p];
            }
        }
        if (empty) out += char('0' + empty);
        if (r) out += '/';
    }
    out += stm == WHITE ? " w " : " b ";
    int c = st().castling;
    if (!c) out += '-';
    if (c & CASTLE_WK) out += 'K';
    if (c & CASTLE_WQ) out += 'Q';
    if (c & CASTLE_BK) out += 'k';
    if (c & CASTLE_BQ) out += 'q';
    out += ' ';
    if (st().ep == NO_SQ) out += '-';
    else out += std::string{char('a' + fileOf(st().ep)), char('1' + rankOf(st().ep))};
    out += " " + std::to_string(st().rule50) + " " + std::to_string(1 + gamePly_ / 2);
    return out;
}

void Position::makeMove(Move m) {
    states.push_back(states.back());
    StateInfo& s = states.back();
    s.move = m;
    s.dirty.n = 0;
    s.accReady = false;
    recording = &s.dirty;
    s.rule50++;
    s.pliesFromNull++;
    s.captured = NO_PIECE;

    Key k = s.key ^ Zobrist::side;
    if (s.ep != NO_SQ) {
        k ^= Zobrist::ep[fileOf(s.ep)];
        s.ep = NO_SQ;
    }

    const Color us = stm, them = ~stm;
    const int from = fromSq(m), to = toSq(m), flag = moveFlag(m);
    const Piece pc = board[from];

    if (flag == FLAG_KCASTLE || flag == FLAG_QCASTLE) {
        int rf = flag == FLAG_KCASTLE ? to + 1 : to - 2;
        int rt = flag == FLAG_KCASTLE ? to - 1 : to + 1;
        Piece rook = board[rf];
        movePiece(from, to);
        movePiece(rf, rt);
        k ^= Zobrist::psq[pc][from] ^ Zobrist::psq[pc][to] ^ Zobrist::psq[rook][rf] ^ Zobrist::psq[rook][rt];
    } else {
        if (isCapture(m)) {
            int capsq = flag == FLAG_EP ? (to ^ 8) : to;
            Piece cap = board[capsq];
            remove(capsq);
            k ^= Zobrist::psq[cap][capsq];
            if (typeOf(cap) == PAWN) s.pawnKey ^= Zobrist::psq[cap][capsq];
            s.captured = cap;
            s.rule50 = 0;
        }
        movePiece(from, to);
        k ^= Zobrist::psq[pc][from] ^ Zobrist::psq[pc][to];
        if (typeOf(pc) == PAWN) {
            s.rule50 = 0;
            s.pawnKey ^= Zobrist::psq[pc][from] ^ Zobrist::psq[pc][to];
            if (flag == FLAG_DOUBLE) {
                int epsq = (from + to) / 2;
                if (BB::PawnAttacks[us][epsq] & byPiece[them][PAWN]) {
                    s.ep = epsq;
                    k ^= Zobrist::ep[fileOf(epsq)];
                }
            } else if (isPromotion(m)) {
                Piece promo = makePiece(us, promoType(m));
                remove(to);
                put(promo, to);
                k ^= Zobrist::psq[pc][to] ^ Zobrist::psq[promo][to];
                s.pawnKey ^= Zobrist::psq[pc][to];
            }
        }
    }

    int newCastling = s.castling & CastleMask.mask[from] & CastleMask.mask[to];
    if (newCastling != s.castling) {
        k ^= Zobrist::castling[s.castling] ^ Zobrist::castling[newCastling];
        s.castling = newCastling;
    }

    s.key = k;
    recording = nullptr;
    stm = them;
    ++gamePly_;
    updateCheckInfo();
}

void Position::unmakeMove(Move m) {
    const StateInfo& s = states.back();
    stm = ~stm;
    const Color us = stm;
    const int from = fromSq(m), to = toSq(m), flag = moveFlag(m);

    if (flag == FLAG_KCASTLE || flag == FLAG_QCASTLE) {
        int rf = flag == FLAG_KCASTLE ? to + 1 : to - 2;
        int rt = flag == FLAG_KCASTLE ? to - 1 : to + 1;
        movePiece(to, from);
        movePiece(rt, rf);
    } else {
        if (isPromotion(m)) {
            remove(to);
            put(makePiece(us, PAWN), to);
        }
        movePiece(to, from);
        if (s.captured != NO_PIECE) put(s.captured, flag == FLAG_EP ? (to ^ 8) : to);
    }
    states.pop_back();
    --gamePly_;
}

void Position::makeNull() {
    states.push_back(states.back());
    StateInfo& s = states.back();
    s.move = MOVE_NULL;
    s.dirty.n = 0;
    s.accReady = false;
    s.key ^= Zobrist::side;
    if (s.ep != NO_SQ) {
        s.key ^= Zobrist::ep[fileOf(s.ep)];
        s.ep = NO_SQ;
    }
    s.rule50++;
    s.pliesFromNull = 0;
    s.captured = NO_PIECE;
    stm = ~stm;
    ++gamePly_;
    updateCheckInfo();
}

void Position::unmakeNull() {
    states.pop_back();
    stm = ~stm;
    --gamePly_;
}

bool Position::canCastle(int right) const {
    const int c = st().castling;
    if (!(c & right)) return false;
    switch (right) {
    case CASTLE_WK:
        return board[E1] == W_KING && board[H1] == W_ROOK && !(occ_ & (sqBB(F1) | sqBB(G1))) &&
               !attacked(E1, BLACK) && !attacked(F1, BLACK) && !attacked(G1, BLACK);
    case CASTLE_WQ:
        return board[E1] == W_KING && board[A1] == W_ROOK && !(occ_ & (sqBB(B1) | sqBB(C1) | sqBB(D1))) &&
               !attacked(E1, BLACK) && !attacked(D1, BLACK) && !attacked(C1, BLACK);
    case CASTLE_BK:
        return board[E8] == B_KING && board[H8] == B_ROOK && !(occ_ & (sqBB(F8) | sqBB(G8))) &&
               !attacked(E8, WHITE) && !attacked(F8, WHITE) && !attacked(G8, WHITE);
    case CASTLE_BQ:
        return board[E8] == B_KING && board[A8] == B_ROOK && !(occ_ & (sqBB(B8) | sqBB(C8) | sqBB(D8))) &&
               !attacked(E8, WHITE) && !attacked(D8, WHITE) && !attacked(C8, WHITE);
    default:
        return false;
    }
}

bool Position::legal(Move m) const {
    const Color us = stm;
    const int from = fromSq(m), to = toSq(m);
    const int ksq = kingSq(us);
    const StateInfo& s = st();

    if (isCastle(m)) return true;  // fully validated during generation
    if (moveFlag(m) == FLAG_EP) {
        Bitboard o = (occ_ ^ sqBB(from) ^ sqBB(to ^ 8)) | sqBB(to);
        return !(attackersTo(ksq, o) & byColor[~us] & o);
    }
    if (from == ksq) return !(attackersTo(to, occ_ ^ sqBB(from)) & byColor[~us]);
    if (s.checkers) {
        if (moreThanOne(s.checkers)) return false;
        int c = lsb(s.checkers);
        if (!((BB::BetweenBB[ksq][c] | s.checkers) & sqBB(to))) return false;
    }
    if (s.pinned & sqBB(from)) return (BB::LineBB[ksq][from] & sqBB(to)) != 0;
    return true;
}

bool Position::pseudoLegal(Move m) const {
    if (m == MOVE_NONE || m == MOVE_NULL) return false;
    const Color us = stm;
    const int from = fromSq(m), to = toSq(m), flag = moveFlag(m);
    if (flag == 6 || flag == 7) return false;
    const Piece pc = board[from];
    if (pc == NO_PIECE || colorOf(pc) != us) return false;
    if (byColor[us] & sqBB(to)) return false;
    const PieceType pt = typeOf(pc);
    const Piece cap = board[to];

    if (flag == FLAG_KCASTLE || flag == FLAG_QCASTLE) {
        if (pt != KING || st().checkers) return false;
        if (us == WHITE) return from == E1 && ((flag == FLAG_KCASTLE && to == G1 && canCastle(CASTLE_WK)) ||
                                               (flag == FLAG_QCASTLE && to == C1 && canCastle(CASTLE_WQ)));
        return from == E8 && ((flag == FLAG_KCASTLE && to == G8 && canCastle(CASTLE_BK)) ||
                              (flag == FLAG_QCASTLE && to == C8 && canCastle(CASTLE_BQ)));
    }
    if (flag == FLAG_EP)
        return pt == PAWN && to == st().ep && (BB::PawnAttacks[us][from] & sqBB(to)) && cap == NO_PIECE;

    const bool capFlag = isCapture(m);
    if (capFlag != (cap != NO_PIECE)) return false;
    if (cap != NO_PIECE && typeOf(cap) == KING) return false;

    if (pt == PAWN) {
        const bool lastRank = relRank(us, to) == 7;
        if (lastRank != isPromotion(m)) return false;
        if (capFlag) return (BB::PawnAttacks[us][from] & sqBB(to)) != 0;
        if (flag == FLAG_DOUBLE)
            return relRank(us, from) == 1 && to == from + 2 * pawnPush(us) &&
                   board[from + pawnPush(us)] == NO_PIECE && cap == NO_PIECE;
        return to == from + pawnPush(us);
    }
    if (isPromotion(m) || flag == FLAG_DOUBLE) return false;
    return (BB::attacks(pt, from, occ_) & sqBB(to)) != 0;
}

bool Position::givesCheck(Move m) const {
    const Color us = stm, them = ~stm;
    const int from = fromSq(m), to = toSq(m), flag = moveFlag(m);
    const int ksq = kingSq(them);
    const Bitboard kbb = sqBB(ksq);

    if (flag == FLAG_KCASTLE || flag == FLAG_QCASTLE) {
        int rf = flag == FLAG_KCASTLE ? to + 1 : to - 2;
        int rt = flag == FLAG_KCASTLE ? to - 1 : to + 1;
        Bitboard o = (occ_ ^ sqBB(from) ^ sqBB(rf)) | sqBB(to) | sqBB(rt);
        return (BB::rookAttacks(rt, o) & kbb) != 0;
    }
    Bitboard o = (occ_ ^ sqBB(from)) | sqBB(to);
    if (flag == FLAG_EP) o ^= sqBB(to ^ 8);
    PieceType pt = isPromotion(m) ? promoType(m) : typeOf(board[from]);
    Bitboard direct = pt == PAWN ? BB::PawnAttacks[us][to] : BB::attacks(pt, to, o);
    if (direct & kbb) return true;
    // Discovered checks by sliders.
    Bitboard rq = (byPiece[us][ROOK] | byPiece[us][QUEEN]) & ~sqBB(from);
    Bitboard bq = (byPiece[us][BISHOP] | byPiece[us][QUEEN]) & ~sqBB(from);
    return (BB::rookAttacks(ksq, o) & rq) || (BB::bishopAttacks(ksq, o) & bq);
}

int Position::see(Move m) const {
    if (isCastle(m)) return 0;
    const int from = fromSq(m), to = toSq(m);
    int gain[32];
    int d = 0;
    Bitboard occ = occ_;
    PieceType moving = typeOf(board[from]);
    int captured = moveFlag(m) == FLAG_EP ? SeeValue[PAWN] : (board[to] != NO_PIECE ? SeeValue[typeOf(board[to])] : 0);
    int lastVal = SeeValue[moving];
    gain[0] = captured;
    if (isPromotion(m)) {
        gain[0] += SeeValue[promoType(m)] - SeeValue[PAWN];
        lastVal = SeeValue[promoType(m)];
    }
    occ ^= sqBB(from);
    if (moveFlag(m) == FLAG_EP) occ ^= sqBB(to ^ 8);
    Bitboard attackers = attackersTo(to, occ) & occ;
    Color side = ~stm;
    const Bitboard diag = pieces(BISHOP) | pieces(QUEEN);
    const Bitboard orth = pieces(ROOK) | pieces(QUEEN);

    while (true) {
        Bitboard mine = attackers & byColor[side];
        if (!mine) break;
        int pt;
        Bitboard b = 0;
        for (pt = PAWN; pt <= KING; ++pt)
            if ((b = mine & byPiece[side][pt])) break;
        if (pt == KING && (attackers & byColor[~side])) break;  // king cannot capture into an attack
        ++d;
        gain[d] = lastVal - gain[d - 1];
        if (std::max(-gain[d - 1], gain[d]) < 0) break;
        occ ^= b & (~b + 1);
        lastVal = SeeValue[pt];
        attackers |= (BB::bishopAttacks(to, occ) & diag) | (BB::rookAttacks(to, occ) & orth);
        attackers &= occ;
        side = ~side;
        if (d >= 30) break;
    }
    while (d > 0) {
        gain[d - 1] = -std::max(-gain[d - 1], gain[d]);
        --d;
    }
    return gain[0];
}

bool Position::isRepetition(int ply) const {
    const StateInfo& cur = st();
    int n = int(states.size()) - 1;
    int end = std::min({cur.rule50, cur.pliesFromNull, n});
    int count = 0;
    for (int i = 4; i <= end; i += 2) {
        if (states[n - i].key == cur.key) {
            if (i < ply) return true;  // repeated inside the search tree
            if (++count >= 2) return true;
        }
    }
    return false;
}

bool Position::isThreefold() const {
    const StateInfo& cur = st();
    int n = int(states.size()) - 1;
    int end = std::min({cur.rule50, cur.pliesFromNull, n});
    int count = 0;
    for (int i = 4; i <= end; i += 2)
        if (states[n - i].key == cur.key && ++count >= 2) return true;
    return false;
}

bool Position::insufficientMaterial() const {
    if (pieces(PAWN) | pieces(ROOK) | pieces(QUEEN)) return false;
    int minors = popcount(pieces(KNIGHT) | pieces(BISHOP));
    if (minors <= 1) return true;
    // Only bishops, all on the same colour complex.
    if (!pieces(KNIGHT)) {
        Bitboard b = pieces(BISHOP);
        return !(b & DARK_SQUARES) || !(b & ~DARK_SQUARES);
    }
    return false;
}

bool Position::hasLegalMove() const {
    MoveList ml;
    generate<GEN_ALL>(*this, ml);
    for (int i = 0; i < ml.size; ++i)
        if (legal(ml.moves[i])) return true;
    return false;
}

bool Position::isDraw(int ply) const {
    if (st().rule50 >= 100 && (!st().checkers || hasLegalMove())) return true;
    if (insufficientMaterial()) return true;
    return isRepetition(ply);
}

std::string Position::uci(Move m) {
    if (m == MOVE_NONE) return "0000";
    if (m == MOVE_NULL) return "0000";
    std::string s;
    s += char('a' + fileOf(fromSq(m)));
    s += char('1' + rankOf(fromSq(m)));
    s += char('a' + fileOf(toSq(m)));
    s += char('1' + rankOf(toSq(m)));
    if (isPromotion(m)) s += "nbrq"[promoType(m) - KNIGHT];
    return s;
}

Move Position::parseMove(const std::string& str) const {
    MoveList ml;
    generateLegal(*this, ml);
    std::string low = str;
    for (char& c : low) c = char(std::tolower(static_cast<unsigned char>(c)));
    for (int i = 0; i < ml.size; ++i)
        if (uci(ml.moves[i]) == low) return ml.moves[i];
    return MOVE_NONE;
}

std::string Position::san(Move m) {
    if (m == MOVE_NONE) return "--";
    std::string s;
    const int from = fromSq(m), to = toSq(m);
    const PieceType pt = typeOf(board[from]);
    if (moveFlag(m) == FLAG_KCASTLE) {
        s = "O-O";
    } else if (moveFlag(m) == FLAG_QCASTLE) {
        s = "O-O-O";
    } else {
        if (pt == PAWN) {
            if (isCapture(m)) s += char('a' + fileOf(from));
        } else {
            s += "PNBRQK"[pt];
            MoveList ml;
            generateLegal(*this, ml);
            bool ambiguous = false, sameFile = false, sameRank = false;
            for (int i = 0; i < ml.size; ++i) {
                Move o = ml.moves[i];
                if (o == m || toSq(o) != to || typeOf(board[fromSq(o)]) != pt) continue;
                ambiguous = true;
                if (fileOf(fromSq(o)) == fileOf(from)) sameFile = true;
                if (rankOf(fromSq(o)) == rankOf(from)) sameRank = true;
            }
            if (ambiguous) {
                if (!sameFile) s += char('a' + fileOf(from));
                else if (!sameRank) s += char('1' + rankOf(from));
                else s += std::string{char('a' + fileOf(from)), char('1' + rankOf(from))};
            }
        }
        if (isCapture(m)) s += 'x';
        s += char('a' + fileOf(to));
        s += char('1' + rankOf(to));
        if (isPromotion(m)) {
            s += '=';
            s += "NBRQ"[promoType(m) - KNIGHT];
        }
    }
    makeMove(m);
    if (inCheck()) s += hasLegalMove() ? '+' : '#';
    unmakeMove(m);
    return s;
}

std::string Position::pretty() const {
    std::ostringstream os;
    os << "\n +---+---+---+---+---+---+---+---+\n";
    for (int r = 7; r >= 0; --r) {
        for (int f = 0; f < 8; ++f) {
            Piece p = board[makeSq(f, r)];
            os << " | " << (p == NO_PIECE ? ' ' : PieceChars[p]);
        }
        os << " | " << (r + 1) << "\n +---+---+---+---+---+---+---+---+\n";
    }
    os << "   a   b   c   d   e   f   g   h\n\nFen: " << fen() << "\nKey: " << std::hex << key() << std::dec
       << "\nCheckers:";
    Bitboard c = checkers();
    while (c) {
        int s = popLsb(c);
        os << ' ' << char('a' + fileOf(s)) << char('1' + rankOf(s));
    }
    os << "\n";
    return os.str();
}
