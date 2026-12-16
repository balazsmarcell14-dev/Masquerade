#include "eval.h"
#include "nnue.h"

#ifdef MASQ_TRACE
#include "eval_trace.h"
thread_local EvalTrace* gTrace = nullptr;
#define TR(stmt) do { if (gTrace) { stmt; } } while (0)
#else
#define TR(stmt) do { } while (0)
#endif

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace {

using namespace EvalW;

constexpr int PhaseInc[6] = {0, 1, 1, 2, 4, 0};
// Fixed piece values for game-phase style decisions (drawishness, trades); not tuned.
constexpr int NpmValue[6] = {0, 337, 365, 477, 1025, 0};
constexpr int MaxNonPawnMaterial = 2 * (2 * 337 + 2 * 365 + 2 * 477 + 1025);
constexpr int DangerCap = 500, DangerDiv = 96, DangerGate = 32;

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
#ifdef MASQ_TRACE
    if (e.key == k && !gTrace) return e;
#else
    if (e.key == k) return e;
#endif
    e.key = k;
    for (int c = 0; c < 2; ++c) {
        const Color us = Color(c), them = ~us;
        [[maybe_unused]] const float sg = c == WHITE ? 1.0f : -1.0f;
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

            if (doubled) {
                sc += Doubled;
                TR(gTrace->doubled += sg);
            }
            if (isolated) {
                sc += opposed ? IsolatedOpposed : Isolated;
                TR((opposed ? gTrace->isolatedOpposed : gTrace->isolated) += sg);
            } else if (!supporters && !phalanx) {
                const int stop = s + pawnPush(us);
                const bool noBackSupport = !(our & (BB::PawnAttackSpan[them][s] | (adj & rankBB(s))));
                if (noBackSupport && (BB::PawnAttacks[us][stop] & their)) {
                    sc += Backward;
                    TR(gTrace->backward += sg);
                }
            }
            if (supporters || phalanx) {
                sc += Connected[r] * (phalanx ? 3 : 2) / 2 + Supported * popcount(supporters);
                TR(gTrace->connected[r] += sg * (phalanx ? 1.5f : 1.0f); gTrace->supported += sg * popcount(supporters));
            }
            if (!doubled && !(their & BB::PassedMask[us][s])) e.passed[c] |= sqBB(s);
        }
        e.mg[c] = sc.mg;
        e.eg[c] = sc.eg;
    }
    return e;
}

int Evaluator::evaluate(const Position& pos) {
    if (params.useNnue) {
        int v = NNUE::evaluate(pos);
        if (pos.rule50() > 20) v = v * (120 - std::min(pos.rule50(), 100)) / 100;
        return v;
    }
    return evalImpl(pos, nullptr);
}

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
    for (int c = 0; c < 2; ++c) {
        [[maybe_unused]] const float sg = c == WHITE ? 1.0f : -1.0f;
        for (int pt = PAWN; pt <= KING; ++pt) {
            Bitboard b = pos.pieces(Color(c), PieceType(pt));
            cnt[c][pt] = popcount(b);
            phase += PhaseInc[pt] * cnt[c][pt];
            mat[c] += Material[pt] * cnt[c][pt];
            npmVal[c] += NpmValue[pt] * cnt[c][pt];
            TR(gTrace->material[pt] += sg * float(cnt[c][pt]));
            while (b) {
                const int s = popLsb(b);
                const int idx = c == WHITE ? (s ^ 56) : s;
                psq[c] += S(PstMg[pt][idx], PstEg[pt][idx]);
                TR(gTrace->pst[pt][idx] += sg);
            }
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
        [[maybe_unused]] const float sg = c == WHITE ? 1.0f : -1.0f;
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
                const int n = popcount(a & mobArea);
                mob[c] += Mobility[pt][n];
                TR(gTrace->mobility[pt][n] += sg);
                if (a & kingZone[them]) {
                    const int hits = popcount(a & kingZone[them]);
                    attackers[c]++;
                    attackUnits[c] += KingAttackWeight[pt] * hits;
                    TR(gTrace->danger[them].hits[pt] += float(hits));
                }
                const int r = relRank(us, s);
                if (r >= 4) {
                    act[c] += Activity[pt];
                    TR(gTrace->activity[pt] += sg);
                }

                if (pt == KNIGHT || pt == BISHOP) {
                    if (r >= 3 && r <= 5 && (pe.attacks[c] & sqBB(s)) && !(pe.attackSpan[them] & sqBB(s))) {
                        pcs[c] += pt == KNIGHT ? KnightOutpost : BishopOutpost;
                        TR((pt == KNIGHT ? gTrace->knightOutpost : gTrace->bishopOutpost) += sg);
                    }
                    if (pt == BISHOP) {
                        const Bitboard same = (DARK_SQUARES & sqBB(s)) ? DARK_SQUARES : ~DARK_SQUARES;
                        const int blocked = popcount(pos.pieces(us, PAWN) & same);
                        pcs[c] += BadBishopPawn * blocked;
                        TR(gTrace->badBishopPawn += sg * float(blocked));
                    }
                } else if (pt == ROOK) {
                    const Bitboard f = fileBB(s);
                    if (!(pos.pieces(us, PAWN) & f)) {
                        const bool semi = (pos.pieces(them, PAWN) & f) != 0;
                        pcs[c] += semi ? RookSemiOpen : RookOpen;
                        TR((semi ? gTrace->rookSemiOpen : gTrace->rookOpen) += sg);
                    }
                    const Bitboard rel7 = us == WHITE ? RANK_7_BB : RANK_2_BB;
                    if (r == 6 && (relRank(us, ksq[them]) == 7 || (pos.pieces(them, PAWN) & rel7))) {
                        pcs[c] += RookSeventh;
                        TR(gTrace->rookSeventh += sg);
                    }
                }
            }
        }
        if (cnt[c][BISHOP] >= 2) {
            pcs[c] += BishopPair;
            TR(gTrace->bishopPair += sg);
        }
    }

    // ---- King safety, threats, space, passed pawns, king activity ----
    int tension = 0;
    for (int c = 0; c < 2; ++c) {
        const Color us = Color(c), them = ~us;
        [[maybe_unused]] const float sg = c == WHITE ? 1.0f : -1.0f;
        const int k = ksq[us];
        const bool enemyQueen = pos.pieces(them, QUEEN) != 0;

        // Attack units against our king, plus safe checks and weak zone squares.
        int units = attackUnits[them];
        const Bitboard safe = ~pos.pieces(them) & ~attackedBy[us][6];
        const Bitboard rChk = BB::rookAttacks(k, occ), bChk = BB::bishopAttacks(k, occ);
        if ((rChk | bChk) & attackedBy[them][QUEEN] & safe) {
            units += SafeCheck[QUEEN];
            TR(gTrace->danger[c].checks[QUEEN] = 1);
        }
        if (rChk & attackedBy[them][ROOK] & safe) {
            units += SafeCheck[ROOK];
            TR(gTrace->danger[c].checks[ROOK] = 1);
        }
        if (bChk & attackedBy[them][BISHOP] & safe) {
            units += SafeCheck[BISHOP];
            TR(gTrace->danger[c].checks[BISHOP] = 1);
        }
        if (BB::KnightAttacks[k] & attackedBy[them][KNIGHT] & safe) {
            units += SafeCheck[KNIGHT];
            TR(gTrace->danger[c].checks[KNIGHT] = 1);
        }
        const Bitboard defendedByPieces = attackedBy[us][6] & ~(attackedBy[us][KING] & ~attacked2[us]);
        const int weak = popcount(kingZone[us] & attackedBy[them][6] & ~defendedByPieces);
        units += WeakKingSquare * weak;
        TR(gTrace->danger[c].weak = float(weak); gTrace->danger[c].attackers = attackers[them];
           gTrace->danger[c].enemyQueen = enemyQueen);
        int danger = 0;
        if (attackers[them] >= 2 || (attackers[them] >= 1 && enemyQueen && units >= DangerGate)) {
            danger = std::min(DangerCap, units * units / DangerDiv);
            if (!enemyQueen) danger /= 2;
        }

        // Pawn shelter, open files and pawn storms around the king.
        int shelter = 0;
        [[maybe_unused]] int shN[6] = {};  // trace counts: none, near, mid, open file, storm near, storm mid
        const int kf = fileOf(k), kr = relRank(us, k);
        for (int f = std::max(0, kf - 1); f <= std::min(7, kf + 1); ++f) {
            const Bitboard fb = FILE_A_BB << f;
            const Bitboard ours = pos.pieces(us, PAWN) & fb, theirs = pos.pieces(them, PAWN) & fb;
            int best = 8;
            for (Bitboard b = ours; b;) {
                int rr = relRank(us, popLsb(b));
                if (rr >= kr && rr < best) best = rr;
            }
            if (best == 8) {
                shelter += ShelterNone;
                TR(shN[0]++);
            } else if (best - kr <= 1) {
                shelter += ShelterNear;
                TR(shN[1]++);
            } else if (best - kr == 2) {
                shelter += ShelterMid;
                TR(shN[2]++);
            }
            if (!ours && !theirs) {
                shelter += OpenFileNearKing;
                TR(shN[3]++);
            }
            int storm = 8;
            for (Bitboard b = theirs; b;) {
                int rr = relRank(us, popLsb(b));
                if (rr > kr && rr < storm) storm = rr;
            }
            if (storm < 8 && storm - kr <= 2) {
                shelter += StormNear;
                TR(shN[4]++);
            } else if (storm < 8 && storm - kr == 3) {
                shelter += StormMid;
                TR(shN[5]++);
            }
        }
        if (!enemyQueen) shelter /= 2;
        TR(const float m = sg * (enemyQueen ? 1.0f : 0.5f); gTrace->shelterNone += m * float(shN[0]);
           gTrace->shelterNear += m * float(shN[1]); gTrace->shelterMid += m * float(shN[2]);
           gTrace->openFileNearKing += m * float(shN[3]); gTrace->stormNear += m * float(shN[4]);
           gTrace->stormMid += m * float(shN[5]));
        kingS[c] = S(shelter - danger, -danger / 4);

        // Threats.
        const Bitboard enemyNP = pos.pieces(them) & ~pos.pieces(them, PAWN) & ~pos.pieces(them, KING);
        const Bitboard enemyMajors = pos.pieces(them, ROOK) | pos.pieces(them, QUEEN);
        const Bitboard targets = pos.pieces(them) & ~pos.pieces(them, KING) & attackedBy[c][6];
        const int tPawn = popcount(attackedBy[c][PAWN] & enemyNP);
        const int tMinor = popcount((attackedBy[c][KNIGHT] | attackedBy[c][BISHOP]) & enemyMajors);
        const int tRook = popcount(attackedBy[c][ROOK] & pos.pieces(them, QUEEN));
        const int tHang = popcount(targets & ~attackedBy[them][6]);
        thr[c] = ThreatByPawn * tPawn + ThreatMinorOnMajor * tMinor + ThreatRookOnQueen * tRook + ThreatHanging * tHang;
        TR(gTrace->threatByPawn += sg * float(tPawn); gTrace->threatMinorOnMajor += sg * float(tMinor);
           gTrace->threatRookOnQueen += sg * float(tRook); gTrace->threatHanging += sg * float(tHang));
        tension += popcount(targets);

        // Space and centre control.
        const Bitboard area = (us == WHITE ? (RANK_2_BB | RANK_3_BB | RANK_4_BB) : (RANK_5_BB | RANK_6_BB | RANK_7_BB)) &
                              (FILE_C_BB | FILE_D_BB | FILE_E_BB | FILE_F_BB);
        const Bitboard safeArea = area & ~pos.pieces(us, PAWN) & ~attackedBy[them][PAWN];
        Bitboard behind = pos.pieces(us, PAWN);
        behind |= us == WHITE ? (behind >> 8) | (behind >> 16) : (behind << 8) | (behind << 16);
        const int spaceN = (popcount(safeArea) + popcount(behind & safeArea)) * popcount(pos.pieces(us));
        const int center = popcount(attackedBy[c][6] & CENTER4);
        spc[c] = S(spaceN * SpaceWeight / 128, 0) + CenterControl * center;
        TR(gTrace->space += sg * float(spaceN) / 128.0f; gTrace->centerControl += sg * float(center));

        // Passed pawns.
        for (Bitboard b = pe.passed[c]; b;) {
            const int s = popLsb(b);
            const int r = relRank(us, s);
            const int block = s + pawnPush(us);
            Score v = Passed[r];
            [[maybe_unused]] float passedCoef = 1.0f;
            if (r >= 3) {
                const int w = r - 2;
                const int dThem = BB::Distance[ksq[them]][block], dUs = BB::Distance[k][block];
                v.eg += (dThem * PassedKingThem - dUs * PassedKingUs) * w;
                TR(gTrace->passedKingThem += sg * float(dThem * w); gTrace->passedKingUs -= sg * float(dUs * w));
                if (pos.pieceOn(block) == NO_PIECE) {
                    if (!(BB::ForwardFile[us][s] & (attackedBy[them][6] | pos.pieces(them)))) {
                        v += PassedFree * w;
                        TR(gTrace->passedFree += sg * float(w));
                    } else if (!(attackedBy[them][6] & sqBB(block))) {
                        v += PassedSafe * w;
                        TR(gTrace->passedSafe += sg * float(w));
                    }
                } else {
                    v -= Passed[r] / 3;  // blocked
                    passedCoef = 2.0f / 3.0f;
                }
            }
            TR(gTrace->passed[r] += sg * passedCoef);
            if (pos.nonPawnCount(them) == 0) {
                // Rule of the square: unstoppable pawn against a bare king (+ pawns).
                const int promo = makeSq(fileOf(s), us == WHITE ? 7 : 0);
                const int pawnMoves = std::min(5, 7 - r);
                const int kd = BB::Distance[ksq[them]][promo] - (stm == them ? 1 : 0);
                if (kd > pawnMoves && !(BB::ForwardFile[us][s] & occ)) {
                    v.eg += 350;
                    TR(gTrace->fixedEg += sg * 350.0f);
                }
            }
            passed[c] += v;
        }

        kEg[c] = S(0, (3 - BB::CenterDist[k]) * KingCenterEg);
        TR(gTrace->kingCenter += sg * float(3 - BB::CenterDist[k]));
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
    TR(gTrace->fixedEg += float(mop.eg));

    // ---- Assemble (white perspective) ----
    auto pctFor = [&](Color c, int engPct, int oppPct) { return c == eng ? engPct : oppPct; };
    Score material = mat[WHITE] - mat[BLACK];

    // Aggressive discount: while the engine's king attack is strong, material it has sacrificed counts less.
    if (attackers[eng] >= 2 && attackUnits[eng] >= 4 * 10) {
        const Color opp = ~eng;
        const int sgn = eng == WHITE ? 1 : -1;
        const int pawnDef = std::max(0, cnt[opp][PAWN] - cnt[eng][PAWN]);
        const int minorDef = std::max(0, cnt[opp][KNIGHT] + cnt[opp][BISHOP] - cnt[eng][KNIGHT] - cnt[eng][BISHOP]);
        const int refundMg = (pawnDef * Material[PAWN].mg * (100 - P.attackPawnDiscount) +
                              minorDef * Material[KNIGHT].mg * (100 - P.attackMinorDiscount)) / 100;
        const int refundEg = (pawnDef * Material[PAWN].eg * (100 - P.attackPawnDiscount) +
                              minorDef * Material[KNIGHT].eg * (100 - P.attackMinorDiscount)) / 100;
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

    // Drawishness scaling of the endgame component, judged for the side ahead in the endgame terms.
    auto scaleFor = [&](Color strong) {
        const Color weak = ~strong;
        if (cnt[strong][PAWN] == 0 && npmVal[strong] - npmVal[weak] < NpmValue[ROOK])
            return npmVal[strong] <= NpmValue[BISHOP] ? 0 : 16;
        if (pos.nonPawnCount(WHITE) == 1 && pos.nonPawnCount(BLACK) == 1 && cnt[WHITE][BISHOP] == 1 &&
            cnt[BLACK][BISHOP] == 1) {
            const bool wDark = (pos.pieces(WHITE, BISHOP) & DARK_SQUARES) != 0;
            const bool bDark = (pos.pieces(BLACK, BISHOP) & DARK_SQUARES) != 0;
            if (wDark != bDark) return 32;
        }
        return 64;
    };
    const int scale = scaleFor(material.eg + positional.eg >= 0 ? WHITE : BLACK);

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

    TR(gTrace->phase = phase; gTrace->scaleWhiteStrong = scaleFor(WHITE); gTrace->scaleBlackStrong = scaleFor(BLACK);
       gTrace->fade = pos.rule50() > 20 ? float(120 - std::min(pos.rule50(), 100)) / 100.0f : 1.0f;
       gTrace->stmSign = stm == WHITE ? 1 : -1);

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
    if (params.useNnue) {
        const int n = NNUE::evaluate(pos);
        std::snprintf(buf, sizeof buf, " NNUE (used by this mode, White's view): %+.2f\n",
                      (pos.sideToMove() == WHITE ? n : -n) / 100.0);
        os << buf;
    }
    return os.str();
}
