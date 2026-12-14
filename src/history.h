// Move-ordering and evaluation-correction statistics. Each search thread owns one set.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>

#include "position.h"

struct History {
    static constexpr int LIMIT = 16384;
    static constexpr int CORR_SIZE = 16384;

    int quiet[2][64][64];             // [side to move][from][to]
    int capture[12][64][7];           // [piece][to][captured type]
    int16_t cont[12 * 64][12 * 64];   // [earlier piece, to][piece, to]
    int corrPawn[2][CORR_SIZE];       // [side to move][pawn structure]
    int corrPieces[2][2][CORR_SIZE];  // [side to move][colour of the pieces][their squares]
    Move counter[12][64];             // quiet reply that last refuted [piece][to]

    void clear() { std::memset(this, 0, sizeof(*this)); }

    void clearCorrection() {
        std::memset(corrPawn, 0, sizeof(corrPawn));
        std::memset(corrPieces, 0, sizeof(corrPieces));
    }

    // Moves the entry towards +/-LIMIT; the closer it already is, the smaller the step.
    template <class T>
    static void gravity(T& h, int bonus) {
        h = T(h + bonus - h * std::abs(bonus) / LIMIT);
    }

    // Centipawns to add to the static evaluation, learned from how searches disagreed with it.
    int correction(const Position& pos) const {
        const Color us = pos.sideToMove();
        return (2 * corrPawn[us][pawnIndex(pos)] + corrPieces[us][WHITE][piecesIndex(pos, WHITE)] +
                corrPieces[us][BLACK][piecesIndex(pos, BLACK)]) /
               64;
    }

    // `diff` is search score minus static evaluation. Entries are running averages in 1/16 cp.
    void updateCorrection(const Position& pos, int diff, int depth) {
        const Color us = pos.sideToMove();
        const int target = std::clamp(diff, -128, 128) * 16;
        const int w = std::min(depth + 1, 16);
        auto mix = [&](int& e) { e = (e * (256 - w) + target * w) / 256; };
        mix(corrPawn[us][pawnIndex(pos)]);
        mix(corrPieces[us][WHITE][piecesIndex(pos, WHITE)]);
        mix(corrPieces[us][BLACK][piecesIndex(pos, BLACK)]);
    }

private:
    static int pawnIndex(const Position& pos) { return int(pos.pawnKey() & (CORR_SIZE - 1)); }
    static int piecesIndex(const Position& pos, Color c) {
        uint64_t h = 0;
        for (int pt = KNIGHT; pt <= KING; ++pt) h = (h ^ pos.pieces(c, PieceType(pt))) * 0x9E3779B97F4A7C15ULL;
        return int(h >> 50);  // top 14 bits
    }
};
