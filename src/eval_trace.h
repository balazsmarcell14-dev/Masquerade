// Coefficients of the evaluation's tunable weights for one position, used only by the Texel tuner
// (tuner/texel.cpp). The engine itself never includes this: eval.cpp records a trace only when
// compiled with MASQ_TRACE, so the engine build pays nothing for it.
#pragma once

// Each field mirrors a weight in eval_weights.h and holds White's count minus Black's, so the linear
// part of the score is sum(weight * coefficient). Score weights use the same coefficient for mg and eg.
struct EvalTrace {
    float material[6];
    float pst[6][64];        // same indexing as PstMg / PstEg
    float mobility[5][28];
    float activity[5];
    float doubled, isolatedOpposed, isolated, backward, connected[8], supported;
    float passed[8], passedKingThem, passedKingUs, passedFree, passedSafe;
    float knightOutpost, bishopOutpost, badBishopPawn, bishopPair, rookOpen, rookSemiOpen, rookSeventh;
    float threatByPawn, threatMinorOnMajor, threatRookOnQueen, threatHanging;
    float space, centerControl, kingCenter;
    float shelterNone, shelterNear, shelterMid, openFileNearKing, stormNear, stormMid;

    // King danger is not linear in its weights, so its inputs are kept per defending side.
    struct Danger {
        float hits[5];    // attacked king-zone squares, per attacking piece type
        float checks[5];  // 1 if a safe check by this piece type exists
        float weak;       // undefended attacked king-zone squares
        int attackers = 0;
        bool enemyQueen = false;
    } danger[2];

    float fixedMg, fixedEg;  // untuned terms (mop-up, unstoppable passer), White's view
    int phase = 0;
    int scaleWhiteStrong = 64, scaleBlackStrong = 64;  // drawishness scale, by which side leads in eg
    float fade = 1;          // 50-move-rule fade factor
    int stmSign = 1;         // +1 White to move, -1 Black
};

// Set by the tuner to receive the trace of the next evaluate() call on this thread; null otherwise.
extern thread_local EvalTrace* gTrace;
