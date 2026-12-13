// Attack tables (magic bitboards) and geometric masks.
#pragma once
#include "types.h"

namespace BB {

void init();

extern Bitboard PawnAttacks[2][64];
extern Bitboard KnightAttacks[64];
extern Bitboard KingAttacks[64];
extern Bitboard BetweenBB[64][64];   // squares strictly between two aligned squares
extern Bitboard LineBB[64][64];      // full line through two aligned squares
extern Bitboard ForwardFile[2][64];  // squares in front of s on the same file
extern Bitboard PawnAttackSpan[2][64];
extern Bitboard PassedMask[2][64];
extern Bitboard AdjacentFiles[8];
extern int Distance[64][64];
extern int CenterDist[64];           // 0 (centre) .. 3 (edge), Chebyshev style
extern int CenterManhattan[64];      // 0 .. 6

struct Magic {
    Bitboard mask;
    Bitboard magic;
    Bitboard* attacks;
    unsigned shift;
    unsigned index(Bitboard occ) const { return unsigned(((occ & mask) * magic) >> shift); }
};

extern Magic RookMagics[64];
extern Magic BishopMagics[64];

inline Bitboard rookAttacks(int s, Bitboard occ) { return RookMagics[s].attacks[RookMagics[s].index(occ)]; }
inline Bitboard bishopAttacks(int s, Bitboard occ) { return BishopMagics[s].attacks[BishopMagics[s].index(occ)]; }
inline Bitboard queenAttacks(int s, Bitboard occ) { return rookAttacks(s, occ) | bishopAttacks(s, occ); }

inline Bitboard attacks(PieceType pt, int s, Bitboard occ) {
    switch (pt) {
    case KNIGHT: return KnightAttacks[s];
    case BISHOP: return bishopAttacks(s, occ);
    case ROOK:   return rookAttacks(s, occ);
    case QUEEN:  return queenAttacks(s, occ);
    case KING:   return KingAttacks[s];
    default:     return 0;
    }
}

inline Bitboard pawnAttacksBB(Color c, Bitboard b) {
    return c == WHITE ? ((b & ~FILE_A_BB) << 7) | ((b & ~FILE_H_BB) << 9)
                      : ((b & ~FILE_A_BB) >> 9) | ((b & ~FILE_H_BB) >> 7);
}

inline bool aligned(int a, int b, int c) { return (LineBB[a][b] & sqBB(c)) != 0; }

} // namespace BB
