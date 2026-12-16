// Tapered (middlegame/endgame) evaluation with personality-dependent weights.
#pragma once
#include <string>
#include <vector>

#include "eval_weights.h"
#include "position.h"

// Percent scales: 100 = neutral weighting (Maximum mode uses all-neutral values).
// "Engine side" terms are applied asymmetrically: only to the side the engine plays.
struct EvalParams {
    int material = 100;
    int psqt = 100;
    int pawnStructure = 100;
    int passedPawns = 100;
    int mobility = 100;
    int kingAttack = 100;        // weight of the engine's attack on the enemy king
    int kingSafety = 100;        // weight of danger to the engine's own king
    int pieces = 100;            // outposts, bishop pair, rook files
    int space = 100;             // space and centre control
    int threats = 100;
    int activity = 100;          // engine-side forward piece activity
    int kingEndgame = 100;       // king centralisation in the endgame
    int sacrificeComp = 100;     // how much positional compensation counts when the engine is down material
    int attackPawnDiscount = 100;   // value of engine's pawns (%) while a strong king attack is underway
    int attackMinorDiscount = 100;  // value of engine's minors (%) while a strong king attack is underway

    // Absolute centipawn style terms, from the engine's point of view.
    int tension = 0;             // per attacked piece on the board (both sides)
    int imbalance = 0;           // per unit of material/pawn-structure imbalance
    int tradeBias = 0;           // >0: likes trades when ahead, avoids them when behind
    int keepPieces = 0;          // >0: prefers keeping pieces on the board
    int oppositeCastling = 0;    // bonus for kings on opposite wings in the middlegame
    int noise = 0;               // +- random cp (deterministic per position and seed)
    uint64_t noiseSeed = 0;
    int tempo = EvalW::Tempo;
    bool useNnue = false;        // score with the neural network instead (max mode only)
};

struct EvalTerms;

class Evaluator {
public:
    Evaluator();
    EvalParams params;
    Color engineColor = WHITE;

    int evaluate(const Position& pos);         // side-to-move perspective, centipawns
    std::string trace(const Position& pos);    // human-readable breakdown (white perspective)
    void clearCache();

private:
    struct PawnEntry {
        Key key = 0;
        int mg[2] = {0, 0}, eg[2] = {0, 0};
        Bitboard passed[2] = {0, 0};
        Bitboard attacks[2] = {0, 0};
        Bitboard attackSpan[2] = {0, 0};
    };
    std::vector<PawnEntry> pawnTable;
    const PawnEntry& probePawns(const Position& pos);
    int evalImpl(const Position& pos, EvalTerms* terms);
};
