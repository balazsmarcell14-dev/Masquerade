#include "eval.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace {

struct Score {
    int mg = 0, eg = 0;
    constexpr Score() = default;
    constexpr Score(int m, int e) : mg(m), eg(e) {}
    constexpr Score operator+(Score o) const { return {mg + o.mg, eg + o.eg}; }
    constexpr Score operator-(Score o) const { return {mg - o.mg, eg - o.eg}; }
    constexpr Score operator*(int k) const { return {mg * k, eg * k}; }
    Score& operator+=(Score o) { mg += o.mg; eg += o.eg; return *this; }
    Score& operator-=(Score o) { mg -= o.mg; eg -= o.eg; return *this; }
    Score scaled(int pct) const { return {mg * pct / 100, eg * pct / 100}; }
};
constexpr Score S(int m, int e) { return Score(m, e); }

constexpr int MatMg[6] = {82, 337, 365, 477, 1025, 0};
constexpr int MatEg[6] = {94, 281, 297, 512, 936, 0};
constexpr int PhaseInc[6] = {0, 1, 1, 2, 4, 0};

// Piece-square tables, index 0 = a8 (from White's point of view, flipped for White at lookup).
constexpr int PstMg[6][64] = {
    {  0,   0,   0,   0,   0,   0,  0,   0,
      98, 134,  61,  95,  68, 126, 34, -11,
      -6,   7,  26,  31,  65,  56, 25, -20,
     -14,  13,   6,  21,  23,  12, 17, -23,
     -27,  -2,  -5,  12,  17,   6, 10, -25,
     -26,  -4,  -4, -10,   3,   3, 33, -12,
     -35,  -1, -20, -23, -15,  24, 38, -22,
       0,   0,   0,   0,   0,   0,  0,   0},
    {-167, -89, -34, -49,  61, -97, -15, -107,
      -73, -41,  72,  36,  23,  62,   7,  -17,
      -47,  60,  37,  65,  84, 129,  73,   44,
       -9,  17,  19,  53,  37,  69,  18,   22,
      -13,   4,  16,  13,  28,  19,  21,   -8,
      -23,  -9,  12,  10,  19,  17,  25,  -16,
      -29, -53, -12,  -3,  -1,  18, -14,  -19,
     -105, -21, -58, -33, -17, -28, -19,  -23},
    {-29,   4, -82, -37, -25, -42,   7,  -8,
     -26,  16, -18, -13,  30,  59,  18, -47,
     -16,  37,  43,  40,  35,  50,  37,  -2,
      -4,   5,  19,  50,  37,  37,   7,  -2,
      -6,  13,  13,  26,  34,  12,  10,   4,
       0,  15,  15,  15,  14,  27,  18,  10,
       4,  15,  16,   0,   7,  21,  33,   1,
     -33,  -3, -14, -21, -13, -12, -39, -21},
    { 32,  42,  32,  51, 63,  9,  31,  43,
      27,  32,  58,  62, 80, 67,  26,  44,
      -5,  19,  26,  36, 17, 45,  61,  16,
     -24, -11,   7,  26, 24, 35,  -8, -20,
     -36, -26, -12,  -1,  9, -7,   6, -23,
     -45, -25, -16, -17,  3,  0,  -5, -33,
     -44, -16, -20,  -9, -1, 11,  -6, -71,
     -19, -13,   1,  17, 16,  7, -37, -26},
    {-28,   0,  29,  12,  59,  44,  43,  45,
     -24, -39,  -5,   1, -16,  57,  28,  54,
     -13, -17,   7,   8,  29,  56,  47,  57,
     -27, -27, -16, -16,  -1,  17,  -2,   1,
      -9, -26,  -9, -10,  -2,  -4,   3,  -3,
     -14,   2, -11,  -2,  -5,   2,  14,   5,
     -35,  -8,  11,   2,   8,  15,  -3,   1,
      -1, -18,  -9,  10, -15, -25, -31, -50},
    {-65,  23,  16, -15, -56, -34,   2,  13,
      29,  -1, -20,  -7,  -8,  -4, -38, -29,
      -9,  24,   2, -16, -20,   6,  22, -22,
     -17, -20, -12, -27, -30, -25, -14, -36,
     -49,  -1, -27, -39, -46, -44, -33, -51,
     -14, -14, -22, -46, -44, -30, -15, -27,
       1,   7,  -8, -64, -43, -16,   9,   8,
     -15,  36,  12, -54,   8, -28,  24,  14}};

constexpr int PstEg[6][64] = {
    {  0,   0,   0,   0,   0,   0,   0,   0,
     178, 173, 158, 134, 147, 132, 165, 187,
      94, 100,  85,  67,  56,  53,  82,  84,
      32,  24,  13,   5,  -2,   4,  17,  17,
      13,   9,  -3,  -7,  -7,  -8,   3,  -1,
       4,   7,  -6,   1,   0,  -5,  -1,  -8,
      13,   8,   8,  10,  13,   0,   2,  -7,
       0,   0,   0,   0,   0,   0,   0,   0},
    {-58, -38, -13, -28, -31, -27, -63, -99,
     -25,  -8, -25,  -2,  -9, -25, -24, -52,
     -24, -20,  10,   9,  -1,  -9, -19, -41,
     -17,   3,  22,  22,  22,  11,   8, -18,
     -18,  -6,  16,  25,  16,  17,   4, -18,
     -23,  -3,  -1,  15,  10,  -3, -20, -22,
     -42, -20, -10,  -5,  -2, -20, -23, -44,
     -29, -51, -23, -15, -22, -18, -50, -64},
    {-14, -21, -11,  -8, -7,  -9, -17, -24,
      -8,  -4,   7, -12, -3, -13,  -4, -14,
       2,  -8,   0,  -1, -2,   6,   0,   4,
      -3,   9,  12,   9, 14,  10,   3,   2,
      -6,   3,  13,  19,  7,  10,  -3,  -9,
     -12,  -3,   8,  10, 13,   3,  -7, -15,
     -14, -18,  -7,  -1,  4,  -9, -15, -27,
     -23,  -9, -23,  -5, -9, -16,  -5, -17},
    { 13, 10, 18, 15, 12,  12,   8,   5,
      11, 13, 13, 11, -3,   3,   8,   3,
       7,  7,  7,  5,  4,  -3,  -5,  -3,
       4,  3, 13,  1,  2,   1,  -1,   2,
       3,  5,  8,  4, -5,  -6,  -8, -11,
      -4,  0, -5, -1, -7, -12,  -8, -16,
      -6, -6,  0,  2, -9,  -9, -11,  -3,
      -9,  2,  3, -1, -5, -13,   4, -20},
    { -9,  22,  22,  27,  27,  19,  10,  20,
     -17,  20,  32,  41,  58,  25,  30,   0,
     -20,   6,   9,  49,  47,  35,  19,   9,
       3,  22,  24,  45,  57,  40,  57,  36,
     -18,  28,  19,  47,  31,  34,  39,  23,
     -16, -27,  15,   6,   9,  17,  10,   5,
     -22, -23, -30, -16, -16, -23, -36, -32,
     -33, -28, -22, -43,  -5, -32, -20, -41},
    {-74, -35, -18, -18, -11,  15,   4, -17,
     -12,  17,  14,  17,  17,  38,  23,  11,
      10,  17,  23,  15,  20,  45,  44,  13,
      -8,  22,  24,  27,  26,  33,  26,   3,
     -18,  -4,  21,  24,  27,  23,   9, -11,
     -19,  -3,  11,  21,  23,  16,   7,  -9,
     -27, -11,   4,  13,  14,   4,  -5, -17,
     -53, -34, -21, -11, -28, -14, -24, -43}};

constexpr Score MobW[5] = {S(0, 0), S(4, 4), S(5, 5), S(2, 4), S(1, 2)};
constexpr int MobBase[5] = {0, 4, 6, 7, 13};
constexpr int AttW[5] = {0, 2, 2, 3, 5};
constexpr Score ActBonus[5] = {S(0, 0), S(6, 2), S(4, 2), S(3, 2), S(2, 2)};
constexpr int Connected[8] = {0, 4, 6, 10, 18, 32, 55, 0};
constexpr int PassedMg[8] = {0, 3, 6, 10, 20, 40, 70, 0};
constexpr int PassedEg[8] = {0, 8, 12, 20, 40, 70, 110, 0};
constexpr int MaxNonPawnMaterial = 2 * (2 * 337 + 2 * 365 + 2 * 477 + 1025);

inline int taper(Score s, int phase) { return (s.mg * phase + s.eg * (24 - phase)) / 24; }

inline Bitboard fileFill(Bitboard b) {
    b |= b >> 8;
    b |= b >> 16;
    b |= b >> 32;
    return b & RANK_1_BB;
}

} // namespace

struct EvalTerms {
    Score material, psqt, pawns, passed, mobility, pieces, king, threats, space, activity, kingEg, mopup;
    int style = 0, phase = 0, scale = 64, sacrificeAdj = 0;
};

Evaluator::Evaluator() : pawnTable(16384) {}

void Evaluator::clearCache() { std::fill(pawnTable.begin(), pawnTable.end(), PawnEntry{}); }

const Evaluator::PawnEntry& Evaluator::probePawns(const Position& pos) {
    const Key k = pos.pawnKey();
    PawnEntry& e = pawnTable[k & (pawnTable.size() - 1)];
    if (e.key == k) return e;
    e.key = k;
    for (int c = 0; c < 2; ++c) {
        const Color us = Color(c), them = ~us;
        const Bitboard our = pos.pieces(us, PAWN), their = pos.pieces(them, PAWN);
        e.attacks[c] = BB::pawnAttacksBB(us, our);
        e.attackSpan[c] = 0;
        e.passed[c] = 0;
        Score sc;
        Bitboard b = our;
        while (b) {
            const int s = popLsb(b);
            const int r = relRank(us, s);
            e.attackSpan[c] |= BB::PawnAttackSpan[us][s];
            const Bitboard adj = BB::AdjacentFiles[fileOf(s)];
            const bool doubled = (our & BB::ForwardFile[us][s]) != 0;
            const bool isolated = !(our & adj);
            const Bitboard supporters = BB::PawnAttacks[them][s] & our;
            const bool phalanx = (our & adj & rankBB(s)) != 0;
            const bool opposed = (their & BB::ForwardFile[us][s]) != 0;

            if (doubled) sc += S(-11, -24);
            if (isolated) {
                sc += opposed ? S(-10, -14) : S(-18, -18);
            } else if (!supporters && !phalanx) {
                const int stop = s + pawnPush(us);
                const bool noBackSupport = !(our & (BB::PawnAttackSpan[them][s] | (adj & rankBB(s))));
                if (noBackSupport && (BB::PawnAttacks[us][stop] & their)) sc += S(-9, -12);
            }
            if (supporters || phalanx) {
                int v = Connected[r] * (phalanx ? 3 : 2) / 2 + 4 * popcount(supporters);
                sc += S(v, v * 3 / 4);
            }
            if (!doubled && !(their & BB::PassedMask[us][s])) e.passed[c] |= sqBB(s);
        }
        e.mg[c] = sc.mg;
        e.eg[c] = sc.eg;
    }
    return e;
}

int Evaluator::evaluate(const Position& pos) { return evalImpl(pos, nullptr); }

int Evaluator::evalImpl(const Position& pos, EvalTerms* T) {
    const EvalParams& P = params;
    const Color eng = engineColor;
    const Color stm = pos.sideToMove();
    const Bitboard occ = pos.occupied();
    const int ksq[2] = {pos.kingSq(WHITE), pos.kingSq(BLACK)};

    // ---- Material, piece-square tables, game phase ----
    Score mat[2], psq[2];
    int cnt[2][6] = {};
    int phase = 0, npmVal[2] = {0, 0};
    for (int c = 0; c < 2; ++c)
        for (int pt = PAWN; pt <= KING; ++pt) {
            Bitboard b = pos.pieces(Color(c), PieceType(pt));
            cnt[c][pt] = popcount(b);
            phase += PhaseInc[pt] * cnt[c][pt];
            mat[c] += S(MatMg[pt], MatEg[pt]) * cnt[c][pt];
            if (pt != PAWN) npmVal[c] += MatMg[pt] * cnt[c][pt];
            while (b) {
                int s = popLsb(b);
                int idx = c == WHITE ? (s ^ 56) : s;
                psq[c] += S(PstMg[pt][idx], PstEg[pt][idx]);
            }
        }
    phase = std::min(phase, 24);

    const PawnEntry& pe = probePawns(pos);

    // ---- Attack maps, mobility, piece terms ----
    Bitboard attackedBy[2][7] = {};
    Bitboard attacked2[2] = {0, 0};
    Bitboard kingZone[2];
    int attackUnits[2] = {0, 0}, attackers[2] = {0, 0};
    for (int c = 0; c < 2; ++c) {
        attackedBy[c][PAWN] = pe.attacks[c];
        attackedBy[c][KING] = BB::KingAttacks[ksq[c]];
        attacked2[c] = attackedBy[c][PAWN] & attackedBy[c][KING];
        attackedBy[c][6] = attackedBy[c][PAWN] | attackedBy[c][KING];
        Bitboard z = BB::KingAttacks[ksq[c]] | sqBB(ksq[c]);
        z |= c == WHITE ? z << 8 : z >> 8;
        kingZone[c] = z;
    }

    Score mob[2], pcs[2], act[2], thr[2], spc[2], kingS[2], passed[2], kEg[2];
    for (int c = 0; c < 2; ++c) {
        const Color us = Color(c), them = ~us;
        const Bitboard mobArea = ~(pos.pieces(us, PAWN) | pos.pieces(us, KING) | pe.attacks[them]);
        const Bitboard ourQ = pos.pieces(us, QUEEN), ourR = pos.pieces(us, ROOK);
        for (int pt = KNIGHT; pt <= QUEEN; ++pt) {
            Bitboard b = pos.pieces(us, PieceType(pt));
            while (b) {
                const int s = popLsb(b);
                Bitboard a;
                if (pt == BISHOP) a = BB::bishopAttacks(s, occ ^ ourQ);
                else if (pt == ROOK) a = BB::rookAttacks(s, occ ^ ourQ ^ ourR);
                else if (pt == QUEEN) a = BB::queenAttacks(s, occ);
                else a = BB::KnightAttacks[s];

                attacked2[c] |= attackedBy[c][6] & a;
                attackedBy[c][pt] |= a;
                attackedBy[c][6] |= a;
                mob[c] += MobW[pt] * (popcount(a & mobArea) - MobBase[pt]);
                if (a & kingZone[them]) {
                    attackers[c]++;
                    attackUnits[c] += AttW[pt] * popcount(a & kingZone[them]);
                }
                const int r = relRank(us, s);
                if (r >= 4) act[c] += ActBonus[pt];

                if (pt == KNIGHT || pt == BISHOP) {
                    if (r >= 3 && r <= 5 && (pe.attacks[c] & sqBB(s)) && !(pe.attackSpan[them] & sqBB(s)))
                        pcs[c] += pt == KNIGHT ? S(30, 18) : S(16, 8);
                    if (pt == BISHOP) {
                        Bitboard same = (DARK_SQUARES & sqBB(s)) ? DARK_SQUARES : ~DARK_SQUARES;
                        pcs[c] -= S(2, 4) * popcount(pos.pieces(us, PAWN) & same);
                    }
                } else if (pt == ROOK) {
                    const Bitboard f = fileBB(s);
                    if (!(pos.pieces(us, PAWN) & f)) pcs[c] += (pos.pieces(them, PAWN) & f) ? S(14, 7) : S(28, 10);
                    const Bitboard rel7 = us == WHITE ? RANK_7_BB : RANK_2_BB;
                    if (r == 6 && (relRank(us, ksq[them]) == 7 || (pos.pieces(them, PAWN) & rel7))) pcs[c] += S(10, 24);
                }
            }
        }
        if (cnt[c][BISHOP] >= 2) pcs[c] += S(30, 55);
    }

    // ---- King safety, threats, space, passed pawns, king activity ----
    int tension = 0;
    for (int c = 0; c < 2; ++c) {
        const Color us = Color(c), them = ~us;
        const int k = ksq[us];

        // Attack units against our king, plus safe checks and weak zone squares.
        int units = attackUnits[them];
        const Bitboard safe = ~pos.pieces(them) & ~attackedBy[us][6];
        const Bitboard rChk = BB::rookAttacks(k, occ), bChk = BB::bishopAttacks(k, occ);
        if ((rChk | bChk) & attackedBy[them][QUEEN] & safe) units += 6;
        if (rChk & attackedBy[them][ROOK] & safe) units += 5;
        if (bChk & attackedBy[them][BISHOP] & safe) units += 3;
        if (BB::KnightAttacks[k] & attackedBy[them][KNIGHT] & safe) units += 3;
        const Bitboard defendedByPieces = attackedBy[us][6] & ~(attackedBy[us][KING] & ~attacked2[us]);
        units += popcount(kingZone[us] & attackedBy[them][6] & ~defendedByPieces);
        int danger = 0;
        if (attackers[them] >= 2 || (attackers[them] >= 1 && pos.pieces(them, QUEEN) && units >= 8)) {
            danger = std::min(500, units * units / 6);
            if (!pos.pieces(them, QUEEN)) danger /= 2;
        }

        // Pawn shelter, open files and pawn storms around the king.
        int shelter = 0;
        const int kf = fileOf(k), kr = relRank(us, k);
        for (int f = std::max(0, kf - 1); f <= std::min(7, kf + 1); ++f) {
            const Bitboard fb = FILE_A_BB << f;
            const Bitboard ours = pos.pieces(us, PAWN) & fb, theirs = pos.pieces(them, PAWN) & fb;
            int best = 8;
            for (Bitboard b = ours; b;) {
                int rr = relRank(us, popLsb(b));
                if (rr >= kr && rr < best) best = rr;
            }
            if (best == 8) shelter -= 20;
            else shelter += (best - kr <= 1) ? 14 : (best - kr == 2) ? 7 : 0;
            if (!ours && !theirs) shelter -= 14;
            int storm = 8;
            for (Bitboard b = theirs; b;) {
                int rr = relRank(us, popLsb(b));
                if (rr > kr && rr < storm) storm = rr;
            }
            if (storm < 8) shelter -= (storm - kr <= 2) ? 14 : (storm - kr == 3) ? 7 : 0;
        }
        if (!pos.pieces(them, QUEEN)) shelter /= 2;
        kingS[c] = S(shelter - danger, -danger / 4);

        // Threats.
        const Bitboard enemyNP = pos.pieces(them) & ~pos.pieces(them, PAWN) & ~pos.pieces(them, KING);
        const Bitboard enemyMajors = pos.pieces(them, ROOK) | pos.pieces(them, QUEEN);
        thr[c] += S(48, 36) * popcount(attackedBy[c][PAWN] & enemyNP);
        thr[c] += S(32, 22) * popcount((attackedBy[c][KNIGHT] | attackedBy[c][BISHOP]) & enemyMajors);
        thr[c] += S(26, 14) * popcount(attackedBy[c][ROOK] & pos.pieces(them, QUEEN));
        const Bitboard targets = pos.pieces(them) & ~pos.pieces(them, KING) & attackedBy[c][6];
        thr[c] += S(18, 12) * popcount(targets & ~attackedBy[them][6]);
        tension += popcount(targets);

        // Space and centre control.
        const Bitboard area = (us == WHITE ? (RANK_2_BB | RANK_3_BB | RANK_4_BB) : (RANK_5_BB | RANK_6_BB | RANK_7_BB)) &
                              (FILE_C_BB | FILE_D_BB | FILE_E_BB | FILE_F_BB);
        const Bitboard safeArea = area & ~pos.pieces(us, PAWN) & ~attackedBy[them][PAWN];
        Bitboard behind = pos.pieces(us, PAWN);
        behind |= us == WHITE ? (behind >> 8) | (behind >> 16) : (behind << 8) | (behind << 16);
        const int bonus = popcount(safeArea) + popcount(behind & safeArea);
        spc[c] = S(bonus * popcount(pos.pieces(us)) / 8, 0) + S(4, 0) * popcount(attackedBy[c][6] & CENTER4);

        // Passed pawns.
        for (Bitboard b = pe.passed[c]; b;) {
            const int s = popLsb(b);
            const int r = relRank(us, s);
            const int block = s + pawnPush(us);
            Score v = S(PassedMg[r], PassedEg[r]);
            if (r >= 3) {
                const int w = r - 2;
                v.eg += (BB::Distance[ksq[them]][block] * 5 - BB::Distance[k][block] * 2) * w;
                if (pos.pieceOn(block) == NO_PIECE) {
                    if (!(BB::ForwardFile[us][s] & (attackedBy[them][6] | pos.pieces(them)))) v += S(4 * w, 10 * w);
                    else if (!(attackedBy[them][6] & sqBB(block))) v += S(2 * w, 4 * w);
                } else {
                    v -= S(PassedMg[r] / 3, PassedEg[r] / 3);
                }
            }
            if (pos.nonPawnCount(them) == 0) {
                // Rule of the square: unstoppable pawn against a bare king (+ pawns).
                const int promo = makeSq(fileOf(s), us == WHITE ? 7 : 0);
                const int pawnMoves = std::min(5, 7 - r);
                const int kd = BB::Distance[ksq[them]][promo] - (stm == them ? 1 : 0);
                if (kd > pawnMoves && !(BB::ForwardFile[us][s] & occ)) v.eg += 350;
            }
            passed[c] += v;
        }

        kEg[c] = S(0, (3 - BB::CenterDist[k]) * 7);
    }

    // ---- Mop-up: drive a bare king to the edge when winning ----
    Score mop;
    for (int c = 0; c < 2; ++c) {
        const Color us = Color(c), them = ~us;
        if (cnt[them][PAWN] || pos.nonPawnCount(them)) continue;
        const bool bn = cnt[us][BISHOP] == 1 && cnt[us][KNIGHT] == 1 && !cnt[us][ROOK] && !cnt[us][QUEEN];
        if (!(cnt[us][ROOK] || cnt[us][QUEEN] || cnt[us][BISHOP] >= 2 || bn)) continue;
        const int weak = ksq[them];
        const int md = std::abs(fileOf(ksq[us]) - fileOf(weak)) + std::abs(rankOf(ksq[us]) - rankOf(weak));
        int v = 20 * BB::CenterManhattan[weak] + 8 * (14 - md);
        if (bn) {
            const bool dark = (pos.pieces(us, BISHOP) & DARK_SQUARES) != 0;
            const int d = dark ? std::min(BB::Distance[weak][A1], BB::Distance[weak][H8])
                               : std::min(BB::Distance[weak][A8], BB::Distance[weak][H1]);
            v += 30 * (7 - d);
        }
        mop += us == WHITE ? S(0, v) : S(0, -v);
    }

    // ---- Assemble (white perspective) ----
    auto pctFor = [&](Color c, int engPct, int oppPct) { return c == eng ? engPct : oppPct; };
    Score material = mat[WHITE] - mat[BLACK];

    // Aggressive discount: while the engine's king attack is strong, material it has sacrificed counts less.
    if (attackers[eng] >= 2 && attackUnits[eng] >= 10) {
        const Color opp = ~eng;
        const int sgn = eng == WHITE ? 1 : -1;
        const int pawnDef = std::max(0, cnt[opp][PAWN] - cnt[eng][PAWN]);
        const int minorDef = std::max(0, cnt[opp][KNIGHT] + cnt[opp][BISHOP] - cnt[eng][KNIGHT] - cnt[eng][BISHOP]);
        const int refundMg = (pawnDef * MatMg[PAWN] * (100 - P.attackPawnDiscount) +
                              minorDef * MatMg[KNIGHT] * (100 - P.attackMinorDiscount)) / 100;
        const int refundEg = (pawnDef * MatEg[PAWN] * (100 - P.attackPawnDiscount) +
                              minorDef * MatEg[KNIGHT] * (100 - P.attackMinorDiscount)) / 100;
        material += S(refundMg, refundEg) * sgn;
    }
    material = material.scaled(P.material);

    const Score psqtT = (psq[WHITE] - psq[BLACK]).scaled(P.psqt);
    const Score pawnsT = S(pe.mg[WHITE] - pe.mg[BLACK], pe.eg[WHITE] - pe.eg[BLACK]).scaled(P.pawnStructure);
    const Score passedT = (passed[WHITE] - passed[BLACK]).scaled(P.passedPawns);
    const Score mobT = (mob[WHITE] - mob[BLACK]).scaled(P.mobility);
    const Score pcsT = (pcs[WHITE] - pcs[BLACK]).scaled(P.pieces);
    const Score kingT = kingS[WHITE].scaled(pctFor(WHITE, P.kingSafety, P.kingAttack)) -
                        kingS[BLACK].scaled(pctFor(BLACK, P.kingSafety, P.kingAttack));
    const Score thrT = (thr[WHITE] - thr[BLACK]).scaled(P.threats);
    const Score spcT = (spc[WHITE] - spc[BLACK]).scaled(P.space);
    const Score actT = act[WHITE].scaled(pctFor(WHITE, P.activity, 100)) - act[BLACK].scaled(pctFor(BLACK, P.activity, 100));
    const Score kEgT = (kEg[WHITE] - kEg[BLACK]).scaled(P.kingEndgame);
    const Score positional = psqtT + pawnsT + passedT + mobT + pcsT + kingT + thrT + spcT + actT + kEgT + mop;

    // Drawishness scaling of the endgame component.
    int scale = 64;
    {
        const int egTotal = material.eg + positional.eg;
        const Color strong = egTotal >= 0 ? WHITE : BLACK, weak = ~strong;
        if (cnt[strong][PAWN] == 0 && npmVal[strong] - npmVal[weak] < MatMg[ROOK]) {
            scale = npmVal[strong] <= MatMg[BISHOP] ? 0 : 16;
        } else if (pos.nonPawnCount(WHITE) == 1 && pos.nonPawnCount(BLACK) == 1 && cnt[WHITE][BISHOP] == 1 &&
                   cnt[BLACK][BISHOP] == 1) {
            const bool wDark = (pos.pieces(WHITE, BISHOP) & DARK_SQUARES) != 0;
            const bool bDark = (pos.pieces(BLACK, BISHOP) & DARK_SQUARES) != 0;
            if (wDark != bDark) scale = 32;
        }
    }

    const int matT = (material.mg * phase + material.eg * scale / 64 * (24 - phase)) / 24;
    int posT = (positional.mg * phase + positional.eg * scale / 64 * (24 - phase)) / 24;

    // Sacrifice compensation: when the engine is down material, scale its positional compensation.
    const int sgn = eng == WHITE ? 1 : -1;
    int sacAdj = 0;
    if (P.sacrificeComp != 100 && sgn * matT <= -80 && sgn * posT > 0) {
        int adjusted = posT * P.sacrificeComp / 100;
        sacAdj = adjusted - posT;
        posT = adjusted;
    }
    int v = matT + posT;

    // Style terms from the engine's point of view.
    int style = 0;
    style += P.tension * std::min(tension, 14);
    if (P.imbalance) {
        int imb = 0;
        for (int pt = KNIGHT; pt <= QUEEN; ++pt) imb += std::abs(cnt[WHITE][pt] - cnt[BLACK][pt]);
        imb += popcount(fileFill(pos.pieces(WHITE, PAWN)) ^ fileFill(pos.pieces(BLACK, PAWN))) / 2;
        style += P.imbalance * std::min(imb, 8);
    }
    if (P.oppositeCastling && phase >= 12 && std::abs(fileOf(ksq[WHITE]) - fileOf(ksq[BLACK])) >= 3)
        style += P.oppositeCastling;
    if (P.tradeBias || P.keepPieces) {
        const int traded = std::max(0, MaxNonPawnMaterial - npmVal[WHITE] - npmVal[BLACK]) * 100 / MaxNonPawnMaterial;
        const int engMat = sgn * matT;
        if (engMat >= 80) style += traded * P.tradeBias / 100;
        else if (engMat <= -80) style -= traded * P.tradeBias / 100;
        style -= traded * P.keepPieces / 100;
    }
    if (P.noise > 0) {
        uint64_t h = (pos.key() ^ P.noiseSeed) * 0x9E3779B97F4A7C15ULL;
        h ^= h >> 29;
        style += int((h >> 20) % uint64_t(2 * P.noise + 1)) - P.noise;
    }
    v += sgn * style;
    v += stm == WHITE ? P.tempo : -P.tempo;

    // Fade the score as the 50-move counter grows so that progress is preferred.
    if (pos.rule50() > 20) v = v * (120 - std::min(pos.rule50(), 100)) / 100;

    if (T) {
        T->material = material;
        T->psqt = psqtT;
        T->pawns = pawnsT;
        T->passed = passedT;
        T->mobility = mobT;
        T->pieces = pcsT;
        T->king = kingT;
        T->threats = thrT;
        T->space = spcT;
        T->activity = actT;
        T->kingEg = kEgT;
        T->mopup = mop;
        T->style = sgn * style;
        T->phase = phase;
        T->scale = scale;
        T->sacrificeAdj = sacAdj;
    }
    return stm == WHITE ? v : -v;
}

std::string Evaluator::trace(const Position& pos) {
    EvalTerms t;
    const int v = evalImpl(pos, &t);
    std::ostringstream os;
    char buf[128];
    os << "      Term    |   MG     EG   | Tapered (White's view, pawns)\n";
    os << " -------------+---------------+--------\n";
    auto row = [&](const char* name, Score s) {
        std::snprintf(buf, sizeof buf, " %-12s | %6.2f %6.2f | %6.2f\n", name, s.mg / 100.0, s.eg / 100.0,
                      taper(s, t.phase) / 100.0);
        os << buf;
    };
    row("Material", t.material);
    row("PSQT", t.psqt);
    row("Pawns", t.pawns);
    row("Passed", t.passed);
    row("Mobility", t.mobility);
    row("Pieces", t.pieces);
    row("King safety", t.king);
    row("Threats", t.threats);
    row("Space", t.space);
    row("Activity", t.activity);
    row("King (eg)", t.kingEg);
    row("Mop-up", t.mopup);
    std::snprintf(buf, sizeof buf, " %-12s |               | %6.2f\n", "Style", t.style / 100.0);
    os << buf;
    std::snprintf(buf, sizeof buf, " %-12s |               | %6.2f\n", "Sac. comp.", t.sacrificeAdj / 100.0);
    os << buf;
    os << " -------------+---------------+--------\n";
    const int white = pos.sideToMove() == WHITE ? v : -v;
    std::snprintf(buf, sizeof buf, " Phase %d/24, endgame scale %d/64\n Final (White's view, incl. tempo): %+.2f\n",
                  t.phase, t.scale, white / 100.0);
    os << buf;
    return os.str();
}
