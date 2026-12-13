// Core types, bit helpers and move encoding.
#pragma once
#include <bit>
#include <cstdint>
#include <string>

using Bitboard = uint64_t;
using Key = uint64_t;
using Move = uint16_t;

enum Color : int { WHITE = 0, BLACK = 1 };
constexpr Color operator~(Color c) { return Color(c ^ 1); }

enum PieceType : int { PAWN, KNIGHT, BISHOP, ROOK, QUEEN, KING, NO_PIECE_TYPE };
enum Piece : int {
    W_PAWN, W_KNIGHT, W_BISHOP, W_ROOK, W_QUEEN, W_KING,
    B_PAWN, B_KNIGHT, B_BISHOP, B_ROOK, B_QUEEN, B_KING, NO_PIECE
};

constexpr Piece makePiece(Color c, PieceType pt) { return Piece(c * 6 + pt); }
constexpr PieceType typeOf(Piece p) { return PieceType(p % 6); }
constexpr Color colorOf(Piece p) { return Color(p / 6); }

enum Square : int {
    A1, B1, C1, D1, E1, F1, G1, H1,
    A2, B2, C2, D2, E2, F2, G2, H2,
    A3, B3, C3, D3, E3, F3, G3, H3,
    A4, B4, C4, D4, E4, F4, G4, H4,
    A5, B5, C5, D5, E5, F5, G5, H5,
    A6, B6, C6, D6, E6, F6, G6, H6,
    A7, B7, C7, D7, E7, F7, G7, H7,
    A8, B8, C8, D8, E8, F8, G8, H8,
    NO_SQ
};

constexpr int fileOf(int s) { return s & 7; }
constexpr int rankOf(int s) { return s >> 3; }
constexpr int makeSq(int f, int r) { return r * 8 + f; }
constexpr int relRank(Color c, int s) { return c == WHITE ? rankOf(s) : 7 - rankOf(s); }
constexpr int pawnPush(Color c) { return c == WHITE ? 8 : -8; }

constexpr Bitboard sqBB(int s) { return 1ULL << s; }
inline int popcount(Bitboard b) { return std::popcount(b); }
inline int lsb(Bitboard b) { return std::countr_zero(b); }
inline int msb(Bitboard b) { return 63 - std::countl_zero(b); }
inline int popLsb(Bitboard& b) { int s = lsb(b); b &= b - 1; return s; }
constexpr bool moreThanOne(Bitboard b) { return (b & (b - 1)) != 0; }

constexpr Bitboard FILE_A_BB = 0x0101010101010101ULL;
constexpr Bitboard FILE_B_BB = FILE_A_BB << 1;
constexpr Bitboard FILE_C_BB = FILE_A_BB << 2;
constexpr Bitboard FILE_D_BB = FILE_A_BB << 3;
constexpr Bitboard FILE_E_BB = FILE_A_BB << 4;
constexpr Bitboard FILE_F_BB = FILE_A_BB << 5;
constexpr Bitboard FILE_G_BB = FILE_A_BB << 6;
constexpr Bitboard FILE_H_BB = FILE_A_BB << 7;
constexpr Bitboard RANK_1_BB = 0xFFULL;
constexpr Bitboard RANK_2_BB = RANK_1_BB << 8;
constexpr Bitboard RANK_3_BB = RANK_1_BB << 16;
constexpr Bitboard RANK_4_BB = RANK_1_BB << 24;
constexpr Bitboard RANK_5_BB = RANK_1_BB << 32;
constexpr Bitboard RANK_6_BB = RANK_1_BB << 40;
constexpr Bitboard RANK_7_BB = RANK_1_BB << 48;
constexpr Bitboard RANK_8_BB = RANK_1_BB << 56;
constexpr Bitboard DARK_SQUARES = 0xAA55AA55AA55AA55ULL;
constexpr Bitboard CENTER4 = (FILE_D_BB | FILE_E_BB) & (RANK_4_BB | RANK_5_BB);

constexpr Bitboard fileBB(int s) { return FILE_A_BB << fileOf(s); }
constexpr Bitboard rankBB(int s) { return RANK_1_BB << (8 * rankOf(s)); }

// Move encoding: bits 0-5 from, 6-11 to, 12-15 flags.
enum MoveFlag : int {
    FLAG_QUIET = 0, FLAG_DOUBLE = 1, FLAG_KCASTLE = 2, FLAG_QCASTLE = 3,
    FLAG_CAPTURE = 4, FLAG_EP = 5,
    FLAG_PROMO_N = 8, FLAG_PROMO_B = 9, FLAG_PROMO_R = 10, FLAG_PROMO_Q = 11,
    FLAG_PROMOC_N = 12, FLAG_PROMOC_B = 13, FLAG_PROMOC_R = 14, FLAG_PROMOC_Q = 15
};

constexpr Move MOVE_NONE = 0;
constexpr Move MOVE_NULL = 65;

constexpr Move mkMove(int from, int to, int flag) { return Move(from | (to << 6) | (flag << 12)); }
constexpr int fromSq(Move m) { return m & 63; }
constexpr int toSq(Move m) { return (m >> 6) & 63; }
constexpr int moveFlag(Move m) { return m >> 12; }
constexpr bool isCapture(Move m) { return (moveFlag(m) & 4) != 0; }
constexpr bool isPromotion(Move m) { return (moveFlag(m) & 8) != 0; }
constexpr bool isCastle(Move m) { return moveFlag(m) == FLAG_KCASTLE || moveFlag(m) == FLAG_QCASTLE; }
constexpr PieceType promoType(Move m) { return PieceType(KNIGHT + (moveFlag(m) & 3)); }

constexpr int CASTLE_WK = 1, CASTLE_WQ = 2, CASTLE_BK = 4, CASTLE_BQ = 8;

constexpr int MAX_PLY = 128;
constexpr int VALUE_DRAW = 0;
constexpr int VALUE_MATE = 32000;
constexpr int VALUE_INF = 32001;
constexpr int VALUE_NONE = 32002;
constexpr int VALUE_MATE_IN_MAX = VALUE_MATE - MAX_PLY;

// Simple piece values used by SEE and move ordering.
constexpr int SeeValue[7] = {100, 320, 330, 500, 950, 20000, 0};

inline const char* const START_FEN = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
