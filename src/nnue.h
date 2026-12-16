// NNUE evaluation: a small neural network, (768 -> 256) x 2 -> 1 with SCReLU, used by `max` mode.
// The network's weights are compiled in (src/nnue_net.cpp, written by nnue/export.py).
#pragma once
#include <cstdint>

#include "types.h"

class Position;

namespace NNUE {

constexpr int Inputs = 768;   // 2 colours x 6 piece types x 64 squares, from each side's point of view
constexpr int Hidden = 256;
constexpr int QA = 255, QB = 64, Scale = 400;  // quantisation, must match nnue/train.py

struct alignas(64) Accumulator {
    int16_t v[2][Hidden];  // [perspective][neuron]
};

// Pieces a move changed: up to 4 (capture + promotion). from or to is -1 for a piece added or removed.
struct DirtyPiece {
    int n = 0;
    Piece pc[4];
    int from[4], to[4];
    void add(Piece p, int f, int t) {
        pc[n] = p;
        from[n] = f;
        to[n] = t;
        ++n;
    }
};

bool available();                     // a network is compiled in and has the expected size
int evaluate(const Position& pos);    // side to move, centipawns

} // namespace NNUE
