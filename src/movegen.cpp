#include "movegen.h"

namespace {

template <Color Us>
inline Bitboard shiftUp(Bitboard b) { return Us == WHITE ? b << 8 : b >> 8; }
template <Color Us>
inline Bitboard shiftCapL(Bitboard b) { return Us == WHITE ? (b & ~FILE_A_BB) << 7 : (b & ~FILE_A_BB) >> 9; }
template <Color Us>
inline Bitboard shiftCapR(Bitboard b) { return Us == WHITE ? (b & ~FILE_H_BB) << 9 : (b & ~FILE_H_BB) >> 7; }

inline void addPromos(MoveList& ml, int from, int to, bool capture) {
    int base = capture ? FLAG_PROMOC_N : FLAG_PROMO_N;
    ml.add(mkMove(from, to, base + 3));  // queen first
    ml.add(mkMove(from, to, base + 0));
    ml.add(mkMove(from, to, base + 2));
    ml.add(mkMove(from, to, base + 1));
}

template <Color Us, GenType T>
void genPawns(const Position& pos, MoveList& ml) {
    constexpr Color Them = Us == WHITE ? BLACK : WHITE;
    constexpr int Up = Us == WHITE ? 8 : -8;
    constexpr int DL = Us == WHITE ? 7 : -9;
    constexpr int DR = Us == WHITE ? 9 : -7;
    constexpr Bitboard Rank7 = Us == WHITE ? RANK_7_BB : RANK_2_BB;
    constexpr Bitboard Rank3 = Us == WHITE ? RANK_3_BB : RANK_6_BB;

    const Bitboard pawns = pos.pieces(Us, PAWN);
    const Bitboard empty = ~pos.occupied();
    const Bitboard enemies = pos.pieces(Them);
    const Bitboard promoting = pawns & Rank7;
    const Bitboard normal = pawns & ~Rank7;

    if constexpr (T != GEN_CAPTURES) {
        Bitboard b1 = shiftUp<Us>(normal) & empty;
        Bitboard b2 = shiftUp<Us>(b1 & Rank3) & empty;
        while (b1) { int to = popLsb(b1); ml.add(mkMove(to - Up, to, FLAG_QUIET)); }
        while (b2) { int to = popLsb(b2); ml.add(mkMove(to - 2 * Up, to, FLAG_DOUBLE)); }
    }
    if constexpr (T != GEN_QUIETS) {
        Bitboard l = shiftCapL<Us>(normal) & enemies;
        Bitboard r = shiftCapR<Us>(normal) & enemies;
        while (l) { int to = popLsb(l); ml.add(mkMove(to - DL, to, FLAG_CAPTURE)); }
        while (r) { int to = popLsb(r); ml.add(mkMove(to - DR, to, FLAG_CAPTURE)); }

        int ep = pos.epSquare();
        if (ep != NO_SQ) {
            Bitboard b = BB::PawnAttacks[Them][ep] & normal;
            while (b) ml.add(mkMove(popLsb(b), ep, FLAG_EP));
        }
        if (promoting) {
            Bitboard p = shiftUp<Us>(promoting) & empty;
            Bitboard pl = shiftCapL<Us>(promoting) & enemies;
            Bitboard pr = shiftCapR<Us>(promoting) & enemies;
            while (p) { int to = popLsb(p); addPromos(ml, to - Up, to, false); }
            while (pl) { int to = popLsb(pl); addPromos(ml, to - DL, to, true); }
            while (pr) { int to = popLsb(pr); addPromos(ml, to - DR, to, true); }
        }
    }
}

template <Color Us, GenType T>
void genAll(const Position& pos, MoveList& ml) {
    genPawns<Us, T>(pos, ml);
    const Bitboard occ = pos.occupied();
    const Bitboard target = T == GEN_CAPTURES ? pos.pieces(~Us) : T == GEN_QUIETS ? ~occ : ~pos.pieces(Us);
    for (int pt = KNIGHT; pt <= KING; ++pt) {
        Bitboard b = pos.pieces(Us, PieceType(pt));
        while (b) {
            int from = popLsb(b);
            Bitboard a = BB::attacks(PieceType(pt), from, occ) & target;
            while (a) {
                int to = popLsb(a);
                ml.add(mkMove(from, to, pos.pieceOn(to) != NO_PIECE ? FLAG_CAPTURE : FLAG_QUIET));
            }
        }
    }
    if constexpr (T != GEN_CAPTURES) {
        if (!pos.checkers() && pos.castlingRights()) {
            if (Us == WHITE) {
                if (pos.canCastle(CASTLE_WK)) ml.add(mkMove(E1, G1, FLAG_KCASTLE));
                if (pos.canCastle(CASTLE_WQ)) ml.add(mkMove(E1, C1, FLAG_QCASTLE));
            } else {
                if (pos.canCastle(CASTLE_BK)) ml.add(mkMove(E8, G8, FLAG_KCASTLE));
                if (pos.canCastle(CASTLE_BQ)) ml.add(mkMove(E8, C8, FLAG_QCASTLE));
            }
        }
    }
}

} // namespace

template <GenType T>
void generate(const Position& pos, MoveList& ml) {
    if (pos.sideToMove() == WHITE) genAll<WHITE, T>(pos, ml);
    else genAll<BLACK, T>(pos, ml);
}

template void generate<GEN_ALL>(const Position&, MoveList&);
template void generate<GEN_CAPTURES>(const Position&, MoveList&);
template void generate<GEN_QUIETS>(const Position&, MoveList&);

void generateLegal(const Position& pos, MoveList& ml) {
    MoveList all;
    generate<GEN_ALL>(pos, all);
    ml.size = 0;
    for (int i = 0; i < all.size; ++i)
        if (pos.legal(all.moves[i])) ml.add(all.moves[i]);
}
