#include "bitboard.h"

#include <algorithm>
#include <cstdlib>

namespace BB {

Bitboard PawnAttacks[2][64];
Bitboard KnightAttacks[64];
Bitboard KingAttacks[64];
Bitboard BetweenBB[64][64];
Bitboard LineBB[64][64];
Bitboard ForwardFile[2][64];
Bitboard PawnAttackSpan[2][64];
Bitboard PassedMask[2][64];
Bitboard AdjacentFiles[8];
int Distance[64][64];
int CenterDist[64];
int CenterManhattan[64];

Magic RookMagics[64];
Magic BishopMagics[64];

namespace {

Bitboard RookTable[0x19000];
Bitboard BishopTable[0x1480];

const int RookDirs[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
const int BishopDirs[4][2] = {{1, 1}, {1, -1}, {-1, 1}, {-1, -1}};

Bitboard slidingAttack(const int dirs[4][2], int sq, Bitboard occ) {
    Bitboard att = 0;
    for (int d = 0; d < 4; ++d) {
        int f = fileOf(sq) + dirs[d][0], r = rankOf(sq) + dirs[d][1];
        while (f >= 0 && f < 8 && r >= 0 && r < 8) {
            int s = makeSq(f, r);
            att |= sqBB(s);
            if (occ & sqBB(s)) break;
            f += dirs[d][0];
            r += dirs[d][1];
        }
    }
    return att;
}

uint64_t rngState = 0x2545F4914F6CDD1DULL;
uint64_t rand64() {
    rngState ^= rngState >> 12;
    rngState ^= rngState << 25;
    rngState ^= rngState >> 27;
    return rngState * 2685821657736338717ULL;
}
uint64_t sparseRand() { return rand64() & rand64() & rand64(); }

// Finds magic multipliers at startup (deterministic seed, takes a few milliseconds).
void initMagics(Bitboard* table, Magic* magics, const int dirs[4][2]) {
    static Bitboard occupancy[4096], reference[4096];
    static int epoch[4096];
    int cnt = 0, size = 0;
    std::fill(epoch, epoch + 4096, 0);

    for (int s = 0; s < 64; ++s) {
        Bitboard edges = ((RANK_1_BB | RANK_8_BB) & ~rankBB(s)) | ((FILE_A_BB | FILE_H_BB) & ~fileBB(s));
        Magic& m = magics[s];
        m.mask = slidingAttack(dirs, s, 0) & ~edges;
        m.shift = unsigned(64 - popcount(m.mask));
        m.attacks = (s == 0) ? table : magics[s - 1].attacks + size;

        size = 0;
        Bitboard b = 0;
        do {
            occupancy[size] = b;
            reference[size] = slidingAttack(dirs, s, b);
            ++size;
            b = (b - m.mask) & m.mask;
        } while (b);

        for (int i = 0; i < size;) {
            for (m.magic = 0; popcount((m.magic * m.mask) >> 56) < 6;) m.magic = sparseRand();
            for (++cnt, i = 0; i < size; ++i) {
                unsigned idx = m.index(occupancy[i]);
                if (epoch[idx] < cnt) {
                    epoch[idx] = cnt;
                    m.attacks[idx] = reference[i];
                } else if (m.attacks[idx] != reference[i]) {
                    break;
                }
            }
        }
    }
}

} // namespace

void init() {
    static bool done = false;
    if (done) return;
    done = true;

    for (int s = 0; s < 64; ++s) {
        int f = fileOf(s), r = rankOf(s);
        Bitboard b = sqBB(s);
        PawnAttacks[WHITE][s] = pawnAttacksBB(WHITE, b);
        PawnAttacks[BLACK][s] = pawnAttacksBB(BLACK, b);

        KnightAttacks[s] = 0;
        const int kd[8][2] = {{1, 2}, {2, 1}, {2, -1}, {1, -2}, {-1, -2}, {-2, -1}, {-2, 1}, {-1, 2}};
        for (auto& d : kd) {
            int ff = f + d[0], rr = r + d[1];
            if (ff >= 0 && ff < 8 && rr >= 0 && rr < 8) KnightAttacks[s] |= sqBB(makeSq(ff, rr));
        }
        KingAttacks[s] = 0;
        for (int df = -1; df <= 1; ++df)
            for (int dr = -1; dr <= 1; ++dr) {
                if (!df && !dr) continue;
                int ff = f + df, rr = r + dr;
                if (ff >= 0 && ff < 8 && rr >= 0 && rr < 8) KingAttacks[s] |= sqBB(makeSq(ff, rr));
            }

        CenterDist[s] = std::max(3 - std::min(f, 7 - f), 3 - std::min(r, 7 - r));
        CenterManhattan[s] = (3 - std::min(f, 7 - f)) + (3 - std::min(r, 7 - r));
    }

    for (int f = 0; f < 8; ++f)
        AdjacentFiles[f] = (f > 0 ? FILE_A_BB << (f - 1) : 0) | (f < 7 ? FILE_A_BB << (f + 1) : 0);

    initMagics(RookTable, RookMagics, RookDirs);
    initMagics(BishopTable, BishopMagics, BishopDirs);

    for (int s1 = 0; s1 < 64; ++s1) {
        for (int s2 = 0; s2 < 64; ++s2) {
            Distance[s1][s2] = std::max(std::abs(fileOf(s1) - fileOf(s2)), std::abs(rankOf(s1) - rankOf(s2)));
            BetweenBB[s1][s2] = LineBB[s1][s2] = 0;
            if (s1 == s2) continue;
            if (bishopAttacks(s1, 0) & sqBB(s2)) {
                LineBB[s1][s2] = (bishopAttacks(s1, 0) & bishopAttacks(s2, 0)) | sqBB(s1) | sqBB(s2);
                BetweenBB[s1][s2] = bishopAttacks(s1, sqBB(s2)) & bishopAttacks(s2, sqBB(s1));
            } else if (rookAttacks(s1, 0) & sqBB(s2)) {
                LineBB[s1][s2] = (rookAttacks(s1, 0) & rookAttacks(s2, 0)) | sqBB(s1) | sqBB(s2);
                BetweenBB[s1][s2] = rookAttacks(s1, sqBB(s2)) & rookAttacks(s2, sqBB(s1));
            }
        }
    }

    for (int c = 0; c < 2; ++c) {
        for (int s = 0; s < 64; ++s) {
            Bitboard fwdRanks = 0;
            for (int r = 0; r < 8; ++r)
                if ((c == WHITE && r > rankOf(s)) || (c == BLACK && r < rankOf(s))) fwdRanks |= RANK_1_BB << (8 * r);
            ForwardFile[c][s] = fwdRanks & fileBB(s);
            PawnAttackSpan[c][s] = fwdRanks & AdjacentFiles[fileOf(s)];
            PassedMask[c][s] = ForwardFile[c][s] | PawnAttackSpan[c][s];
        }
    }
}

} // namespace BB
