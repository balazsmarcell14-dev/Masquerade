// Evaluation weights for Masquerade's base (max) evaluation.
// Written by the Texel tuner (tuner/texel.cpp); the styles scale these by percentages (EvalParams),
// so they are not tuned separately. Values are centipawns; S(mg, eg) is a middlegame/endgame pair.
// Tuned on 1107691 quiet positions, K = 1.6802, validation MSE 0.062954 -> 0.058279, scale kept (raw fit x1.029).
#pragma once

struct Score {
    int mg = 0, eg = 0;
    constexpr Score() = default;
    constexpr Score(int m, int e) : mg(m), eg(e) {}
    constexpr Score operator+(Score o) const { return {mg + o.mg, eg + o.eg}; }
    constexpr Score operator-(Score o) const { return {mg - o.mg, eg - o.eg}; }
    constexpr Score operator*(int k) const { return {mg * k, eg * k}; }
    constexpr Score operator/(int k) const { return {mg / k, eg / k}; }
    Score& operator+=(Score o) { mg += o.mg; eg += o.eg; return *this; }
    Score& operator-=(Score o) { mg -= o.mg; eg -= o.eg; return *this; }
    Score scaled(int pct) const { return {mg * pct / 100, eg * pct / 100}; }
};
constexpr Score S(int m, int e) { return Score(m, e); }

namespace EvalW {

constexpr Score Material[6] = {S(75, 77), S(362, 283), S(386, 305), S(498, 533), S(1034, 954), S(0, 0)};

// Piece-square tables, index 0 = a8 (White's view; flipped for White at lookup).
constexpr int PstMg[6][64] = {
    { // Pawn
        0,    0,    0,    0,    0,    0,    0,    0,
       91,  119,   57,   91,   67,  121,   33,  -12,
       -6,    3,   21,   18,   57,   55,   23,  -20,
        2,    8,    4,    5,   16,   13,    7,  -19,
      -11,   -7,    0,   11,   12,   11,    2,  -17,
      -16,  -16,   -3,  -10,    4,   -8,   14,  -15,
      -17,    3,   -3,   -2,    1,   23,   34,  -13,
        0,    0,    0,    0,    0,    0,    0,    0
    },
    { // Knight
     -164,  -86,  -34,  -48,   59,  -96,  -15, -103,
      -69,  -38,   59,   33,   21,   59,    7,  -16,
      -43,   49,   32,   58,   80,  122,   68,   41,
       -3,   15,   11,   44,   17,   54,    5,   23,
       -2,    5,   16,   16,   26,   23,   18,   -6,
      -17,   -6,   10,   13,   20,   14,   25,  -10,
      -24,  -45,   -7,    5,    9,   17,   -7,   -8,
     -100,  -10,  -50,  -20,   -9,  -20,  -15,  -22
    },
    { // Bishop
      -26,    1,  -79,  -36,  -25,  -41,    6,   -8,
      -25,    7,  -17,  -11,   23,   51,    8,  -46,
      -14,   31,   35,   32,   33,   50,   35,    9,
       -8,    3,   14,   36,   29,   25,    9,   -3,
       -3,   10,    8,   25,   35,    9,   10,    3,
       11,   22,   18,    9,   17,   24,   19,   14,
        3,   25,   14,    4,    9,   24,   42,    7,
      -23,   -2,    5,  -11,   -6,   -9,  -36,  -10
    },
    { // Rook
       30,   40,   29,   46,   59,    8,   30,   41,
       20,   18,   47,   57,   71,   63,   25,   41,
       -2,   18,   21,   33,   17,   43,   59,   16,
      -23,   -9,    7,   26,   19,   31,   -6,  -14,
      -30,  -25,  -13,   -1,    7,   -5,    6,  -20,
      -36,  -21,  -12,  -12,    3,    2,   -4,  -29,
      -34,  -14,  -15,   -8,    0,    7,   -4,  -65,
       -7,   -5,    2,    6,   13,    7,  -28,   -6
    },
    { // Queen
      -26,   -1,   27,   13,   55,   41,   40,   43,
      -16,  -36,   -9,   -3,  -19,   52,   18,   48,
      -11,  -14,    2,   10,   27,   50,   44,   44,
      -22,  -19,  -13,  -18,   -9,    9,  -10,   -3,
       -7,  -19,   -8,  -14,    2,   -5,    5,   -3,
      -13,    5,   -7,    0,   -3,    3,   14,    2,
      -19,    1,   12,    8,   13,   13,    4,    1,
        1,   -9,   -1,   10,   -7,  -20,  -30,  -44
    },
    { // King
      -63,   22,   16,  -14,  -54,  -33,    2,   12,
       27,   -1,  -20,   -7,   -8,   -4,  -37,  -29,
      -10,   23,    1,  -16,  -20,    5,   21,  -21,
      -17,  -20,  -13,  -28,  -31,  -25,  -13,  -35,
      -48,    0,  -27,  -40,  -46,  -44,  -31,  -49,
      -14,  -11,  -22,  -45,  -43,  -27,  -12,  -27,
        2,    6,   -7,  -53,  -40,  -17,    9,    6,
      -15,   30,   13,  -49,    9,  -26,   23,   14
    }
};

constexpr int PstEg[6][64] = {
    { // Pawn
        0,    0,    0,    0,    0,    0,    0,    0,
      162,  159,  152,  128,  139,  124,  159,  173,
       81,   82,   74,   58,   47,   41,   69,   72,
       27,   16,    8,    0,   -3,    1,   10,   13,
       19,   11,    0,   -3,   -3,   -3,    4,    5,
       12,    6,    3,   10,    9,    7,   -4,    1,
       23,   13,   16,   15,   19,   11,    3,    2,
        0,    0,    0,    0,    0,    0,    0,    0
    },
    { // Knight
      -55,  -37,  -14,  -26,  -30,  -27,  -61,  -95,
      -22,   -5,  -26,   -3,  -12,  -26,  -24,  -49,
      -21,  -22,    9,    6,   -4,  -11,  -21,  -38,
      -12,    3,   16,   20,   18,    6,    5,  -18,
      -16,   -4,   15,   19,   16,   11,    2,  -15,
      -21,   -2,   -5,   14,   10,   -5,  -20,  -21,
      -39,  -16,   -9,   -5,   -5,  -17,  -20,  -40,
      -28,  -42,  -19,   -7,  -18,  -13,  -42,  -61
    },
    { // Bishop
      -12,  -21,   -8,   -7,   -7,   -7,  -15,  -21,
       -6,   -4,    7,   -9,   -6,  -15,   -5,  -14,
        2,   -8,   -1,   -2,   -3,    6,    0,    4,
       -1,    6,    8,    3,    8,    3,    1,    0,
       -5,    1,   11,   12,    3,    9,   -3,  -10,
      -10,   -1,    8,    8,   12,    1,   -7,  -13,
      -13,  -17,   -8,    1,    5,   -7,  -12,  -23,
      -18,   -7,  -12,    0,   -4,   -3,   -4,  -12
    },
    { // Rook
       13,    8,   14,    7,    8,   12,   10,    5,
        5,   10,    4,    7,   -7,    1,    8,    2,
       12,    6,    4,    5,    5,   -5,   -2,    0,
       11,    8,   12,    2,    2,    1,    3,    8,
        9,    7,   10,    8,   -2,   -3,   -7,   -7,
        1,    2,   -3,    1,   -5,  -12,   -9,  -13,
       -3,   -4,    4,    2,   -7,  -11,   -9,   -1,
        0,    0,   -3,   -4,  -10,   -9,    3,  -18
    },
    { // Queen
       -6,   22,   21,   27,   24,   17,    8,   19,
      -11,   22,   30,   40,   55,   24,   27,   -3,
      -17,    8,   11,   46,   46,   30,   16,    3,
        6,   25,   24,   45,   53,   37,   52,   32,
      -12,   30,   20,   47,   31,   32,   37,   21,
      -15,  -24,   18,    8,   11,   17,   11,    4,
      -17,  -18,  -27,  -11,  -12,  -23,  -33,  -31,
      -29,  -24,  -20,  -43,   -3,  -29,  -19,  -38
    },
    { // King
      -72,  -34,  -17,  -16,  -10,   14,    3,  -18,
      -13,   15,   11,   15,   16,   35,   25,   11,
        7,   14,   17,   13,   21,   41,   41,   16,
      -10,   15,   17,   19,   20,   32,   26,   10,
      -17,   -5,   15,   16,   21,   23,   15,   -1,
      -19,   -5,    7,   18,   19,   15,    7,   -2,
      -26,  -12,    3,   17,   16,    9,   -1,  -14,
      -49,  -31,  -13,   -5,  -19,   -4,  -24,  -46
    }
};

// Indexed by the number of safe squares a piece attacks.
constexpr Score Mobility[5][28] = {
    {},
    { // Knight: 0..8 safe squares
        S(-29, -18), S(-16, -13), S(-5, 4), S(3, 6), S(6, 5), S(13, 7), S(19, 7),
        S(23, 8), S(20, 5)
    },
    { // Bishop: 0..13 safe squares
        S(-36, -31), S(-25, -21), S(-10, -20), S(-8, -8), S(0, -2), S(5, 5), S(9, 9),
        S(10, 13), S(11, 14), S(17, 11), S(16, 15), S(19, 13), S(27, 27), S(30, 26)
    },
    { // Rook: 0..14 safe squares
        S(-26, -32), S(-9, -26), S(1, -18), S(-1, -11), S(1, -9), S(-1, -2), S(-2, 2),
        S(3, 4), S(6, 6), S(6, 12), S(9, 15), S(9, 21), S(14, 24), S(11, 27),
        S(14, 23)
    },
    { // Queen: 0..27 safe squares
        S(-13, -25), S(-13, -24), S(-14, -22), S(-11, -20), S(-9, -19), S(-9, -19), S(-6, -15),
        S(-3, -13), S(-3, -11), S(-1, -5), S(1, -2), S(2, 0), S(5, 1), S(5, 2),
        S(5, 7), S(6, 10), S(4, 12), S(6, 14), S(5, 15), S(8, 17), S(8, 17),
        S(11, 20), S(9, 17), S(11, 19), S(11, 21), S(11, 23), S(12, 25), S(13, 27)
    }
};

// Pieces on the opponent's half of the board.
constexpr Score Activity[5] = {S(0, 0), S(6, 2), S(4, 2), S(3, 2), S(2, 2)};

// Pawn structure.
constexpr Score Doubled = S(0, -12);
constexpr Score IsolatedOpposed = S(-4, 0);
constexpr Score Isolated = S(-13, -11);
constexpr Score Backward = S(-10, -10);
constexpr Score Connected[8] = {S(0, 0), S(4, 0), S(8, 4), S(8, 6), S(9, 15), S(26, 23), S(54, 41), S(0, 0)};  // x1.5 for a phalanx
constexpr Score Supported = S(10, 9);  // per defending pawn

// Passed pawns, by relative rank.
constexpr Score Passed[8] = {S(0, 0), S(1, 10), S(2, 17), S(0, 24), S(24, 46), S(35, 66), S(50, 70), S(0, 0)};
constexpr int PassedKingThem = 10;  // eg, per square of enemy king distance to the stop square, x(rank - 2)
constexpr int PassedKingUs = 9;    // eg, per square of own king distance, x(rank - 2)
constexpr Score PassedFree = S(0, 24);  // path to promotion not attacked or blocked, x(rank - 2)
constexpr Score PassedSafe = S(10, 1);   // stop square not attacked, x(rank - 2)

// Pieces.
constexpr Score KnightOutpost = S(28, 13);
constexpr Score BishopOutpost = S(23, 4);
constexpr Score BadBishopPawn = S(-2, -5);  // per own pawn on the bishop's colour
constexpr Score BishopPair = S(34, 50);
constexpr Score RookOpen = S(33, 0);
constexpr Score RookSemiOpen = S(14, 7);
constexpr Score RookSeventh = S(0, 4);

// Threats.
constexpr Score ThreatByPawn = S(51, 17);
constexpr Score ThreatMinorOnMajor = S(30, 9);
constexpr Score ThreatRookOnQueen = S(29, 13);
constexpr Score ThreatHanging = S(10, 25);

// Space (mg, x bonus x pieces / 128) and centre control.
constexpr int SpaceWeight = 24;
constexpr Score CenterControl = S(0, -2);

// King.
constexpr int KingCenterEg = 7;  // per step towards the centre in the endgame
constexpr int ShelterNone = -9, ShelterNear = 13, ShelterMid = 7, OpenFileNearKing = -25;
constexpr int StormNear = -17, StormMid = -7;
// King danger in quarter units: danger = min(500, units^2 / 96), halved without an enemy queen.
constexpr int KingAttackWeight[5] = {0, 9, 9, 8, 8};  // per attacked king-zone square
constexpr int SafeCheck[5] = {0, 28, 19, 35, 39};
constexpr int WeakKingSquare = 7;

constexpr int Tempo = 29;

} // namespace EvalW
