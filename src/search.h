// Iterative-deepening PVS search, quiescence, time management and personality move selection.
#pragma once
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "eval.h"
#include "history.h"
#include "movegen.h"
#include "position.h"
#include "tt.h"

enum class Mode { Max, Aggressive, Human, Solid, Chaos, Grinder };

bool parseMode(const std::string& s, Mode& out);
std::string modeName(Mode m);

struct SearchLimits {
    int depth = 0;
    uint64_t nodes = 0;
    int movetime = 0;
    int time[2] = {-1, -1};
    int inc[2] = {0, 0};
    int movestogo = 0;
    bool infinite = false;
    bool ponder = false;
    std::vector<Move> searchMoves;
};

struct EngineConfig {
    Mode mode = Mode::Max;
    int targetElo = 1500;
    bool dynamicMood = false;
    bool nnue = true;    // max mode scores with the neural network
    int multiPV = 1;
    int contempt = 10;
    int moveOverhead = 30;
    uint64_t seed = 0;   // 0 = random seed per search
};

struct RootLine {
    Move move = MOVE_NONE;
    int score = 0;
    int depth = 0;
    int selDepth = 0;
    std::vector<Move> pv;
};

struct SearchResult {
    Move best = MOVE_NONE;
    Move ponder = MOVE_NONE;
    std::vector<Move> pv;   // principal variation of the chosen move
    int score = 0;
    int depth = 0;
    uint64_t nodes = 0;
    int timeMs = 0;
    std::string note;   // personality explanation (also sent as "info string")
};

// Root-move preferences of a personality: among lines within `margin` cp of the best,
// pick the one maximising score + style bonus.
struct StyleProfile {
    bool active = false;
    int internalPV = 1;
    int margin = 0;
    int wCheck = 0, wCapture = 0, wKingZone = 0, wSacrifice = 0, wTrade = 0, wComplexity = 0;
    int wRetreat = 0, wForward = 0, wPawnBreak = 0, wPassedPush = 0, wKingActive = 0, wCastle = 0;
};

struct HumanProfile {
    int depth = 64;
    int candidates = 1;
    int qLimit = 1000;
    bool quietChecks = true;
    double temperature = 1.0;
    double biasWeight = 0.0;
    double blunderCheck = 1.0;  // chance per move of double-checking candidates for big blunders
};

class Search {
public:
    Search();

    EngineConfig cfg;
    bool printInfo = true;
    std::function<void(const std::string&)> output;  // receives UCI "info" lines

    void resizeHash(int mb);
    void clearHash();
    void newGame();
    // Lazy SMP: n-1 helper threads search the same position and share the hash table. Human mode uses one.
    void setThreads(int n);
    int threads() const { return 1 + int(helpers.size()); }
    SearchResult think(Position& pos, const SearchLimits& limits);

    void stop() { stopFlag = true; }
    void ponderhit();
    std::atomic<bool> stopFlag{false};

    std::string traceEval(const Position& pos, Color engineSide);

private:
    TranspositionTable ownTT;
    TranspositionTable* tt = &ownTT;  // helpers point this at the main thread's table
    TranspositionTable checkTT;  // small separate table for the human blunder check
    std::vector<std::unique_ptr<Search>> helpers;
    bool isHelper = false;
    int activeHelpers = 0;
    std::atomic<uint64_t> nodesShared{0};  // `nodes`, published every 1024 nodes for the main thread
    Evaluator ev;
    StyleProfile style;
    HumanProfile human;
    std::mt19937_64 rng;

    std::unique_ptr<History> hist = std::make_unique<History>();  // too large for the stack
    Move killers[MAX_PLY + 8][2];
    int16_t* contStack[MAX_PLY + 12];  // continuation tables of the moves on the current line
    Move excludedMove[MAX_PLY + 8];
    int doubleExt[MAX_PLY + 8];      // double extensions already spent on the current line
    bool useCorrection = true;
    int evalStack[MAX_PLY + 8];
    Move pvTable[MAX_PLY + 8][MAX_PLY + 8];
    int pvLen[MAX_PLY + 8];
    int lmrTable[64][64];

    uint64_t nodes = 0;
    int selDepth = 0;
    int rootDepth = 0;
    Color rootColor = WHITE;
    int contemptCp = 0;
    bool quietChecks = true;
    int qLimit = 1000;
    std::vector<Move> rootExcluded;
    std::vector<Move> rootAllowed;

    std::atomic<int64_t> startNs{0};
    int64_t optimumMs = 0, maximumMs = 0;
    bool timed = false;
    uint64_t nodeLimit = 0;
    std::atomic<bool> pondering{false};

    int lastScore = 0;
    bool haveLastScore = false;
    int lastRootColor = -1;
    int lastGamePly = -100;
    std::string moodNote;

    void configure(const Position& pos);
    void applyMood(const Position& pos);
    void setupTime(const Position& pos, const SearchLimits& lim, int legalCount);
    int64_t elapsed() const;
    void checkLimits();
    int drawScore(const Position& pos) const;

    void prepareHelper(const Search& main);
    void helperLoop(Position& pos, int maxDepth, int id);
    uint64_t totalNodes() const;
    int aspiration(Position& pos, int depth, int prev, bool usePrev);
    int search(Position& pos, int alpha, int beta, int depth, int ply, bool cutNode);
    int qsearch(Position& pos, int alpha, int beta, int ply, int qdepth);
    void scoreMoves(const Position& pos, MoveList& ml, Move ttMove, int ply, bool qs);
    void updateStats(const Position& pos, Move best, int ply, int depth, const Move* quiets, int nQuiets,
                     const Move* captures, int nCaptures);
    void resetStack(const Position& pos);
    void pushStack(const Position& pos, Move m, int ply);
    int quietStat(const Position& pos, Move m, int ply) const;
    void updateQuietHistory(const Position& pos, Move m, int ply, int bonus);
    int corrected(const Position& pos, int rawEval) const;

    const RootLine& pickStyle(Position& pos, const std::vector<RootLine>& lines, std::string& note);
    const RootLine& pickHuman(Position& pos, const std::vector<RootLine>& lines, std::string& note);
    std::vector<int> verifyCandidates(Position& pos, const std::vector<RootLine>& lines);
    void emitInfo(const std::vector<RootLine>& lines, int count);
    void send(const std::string& s);
};

// Score formatting helper shared by UCI and the arena: "cp 34" or "mate 3".
std::string uciScore(int score);
