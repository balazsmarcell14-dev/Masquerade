// Pseudo-legal and legal move generation.
#pragma once
#include "position.h"

struct MoveList {
    Move moves[256];
    int scores[256];
    int size = 0;
    void add(Move m) { moves[size++] = m; }
};

enum GenType { GEN_ALL, GEN_CAPTURES, GEN_QUIETS };

// GEN_CAPTURES: captures, en passant and all promotions. GEN_QUIETS: the rest (incl. castling).
template <GenType T>
void generate(const Position& pos, MoveList& ml);

void generateLegal(const Position& pos, MoveList& ml);
