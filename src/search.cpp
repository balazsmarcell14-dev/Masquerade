#include "search.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <sstream>
#include <thread>

namespace {

int64_t nowNs() {
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

inline int scoreToTT(int s, int ply) {
    if (s >= VALUE_MATE_IN_MAX) return s + ply;
    if (s <= -VALUE_MATE_IN_MAX) return s - ply;
    return s;
}

inline int scoreFromTT(int s, int ply) {
    if (s == VALUE_NONE) return VALUE_NONE;
    if (s >= VALUE_MATE_IN_MAX) return s - ply;
    if (s <= -VALUE_MATE_IN_MAX) return s + ply;
    return s;
}

inline void pickNext(MoveList& ml, int i) {
    int best = i;
    for (int j = i + 1; j < ml.size; ++j)
        if (ml.scores[j] > ml.scores[best]) best = j;
    if (best != i) {
        std::swap(ml.moves[i], ml.moves[best]);
        std::swap(ml.scores[i], ml.scores[best]);
    }
}

} // namespace

bool parseMode(const std::string& s0, Mode& out) {
    std::string s;
    for (char c : s0) s += char(std::tolower(static_cast<unsigned char>(c)));
    if (s == "max" || s == "maximum" || s == "strength") out = Mode::Max;
    else if (s == "aggressive" || s == "aggro" || s == "attack" || s == "hyper") out = Mode::Aggressive;
    else if (s == "human") out = Mode::Human;
    else if (s == "solid" || s == "positional") out = Mode::Solid;
    else if (s == "chaos" || s == "gambit") out = Mode::Chaos;
    else if (s == "grinder" || s == "endgame") out = Mode::Grinder;
    else return false;
    return true;
}

std::string modeName(Mode m) {
    switch (m) {
    case Mode::Max: return "max";
    case Mode::Aggressive: return "aggressive";
    case Mode::Human: return "human";
    case Mode::Solid: return "solid";
    case Mode::Chaos: return "chaos";
    case Mode::Grinder: return "grinder";
    }
    return "max";
}

std::string uciScore(int s) {
    if (std::abs(s) >= VALUE_MATE_IN_MAX) {
        int n = s > 0 ? (VALUE_MATE - s + 1) / 2 : -(VALUE_MATE + s) / 2;
        return "mate " + std::to_string(n);
    }
    return "cp " + std::to_string(s);
}

Search::Search() {
    checkTT.resize(1);
    for (int d = 0; d < 64; ++d)
        for (int m = 0; m < 64; ++m)
            lmrTable[d][m] = (d && m) ? int(0.75 + std::log(double(d)) * std::log(double(m)) / 2.25) : 0;
    rng.seed(std::random_device{}() ^ uint64_t(nowNs()));
    newGame();
}

void Search::resizeHash(int mb) { tt->resize(size_t(std::max(1, mb))); }
void Search::clearHash() { tt->clear(); }

void Search::newGame() {
    if (!isHelper) tt->clear();  // helpers share the main thread's table
    ev.clearCache();
    hist->clear();
    std::memset(killers, 0, sizeof(killers));
    haveLastScore = false;
    lastRootColor = -1;
    lastGamePly = -100;
    for (auto& h : helpers) h->newGame();
}

void Search::setThreads(int n) {
    helpers.clear();
    for (int i = 1; i < n; ++i) {
        auto h = std::make_unique<Search>();
        h->isHelper = true;
        h->printInfo = false;
        h->tt = &ownTT;
        helpers.push_back(std::move(h));
    }
}

// Copies everything the search itself reads, so helpers score positions exactly like the main thread
// (personality weights, engine side, contempt) and their hash entries are interchangeable.
void Search::prepareHelper(const Search& m) {
    cfg = m.cfg;
    ev.params = m.ev.params;
    ev.engineColor = m.ev.engineColor;
    contemptCp = m.contemptCp;
    quietChecks = m.quietChecks;
    qLimit = m.qLimit;
    rootColor = m.rootColor;
    rootAllowed = m.rootAllowed;
    rootExcluded.clear();
    timed = false;
    nodeLimit = 0;
    pondering = false;
    stopFlag = false;
    nodes = 0;
    nodesShared = 0;
}

// A helper deepens on its own (odd helpers start one ply deeper, so the threads spread over different
// depths) until the main thread stops it. Its results reach the main thread only through the hash table.
void Search::helperLoop(Position& pos, int maxDepth, int id) {
    std::memset(killers, 0, sizeof(killers));
    for (auto& a : hist->quiet)
        for (auto& b : a)
            for (int& h : b) h /= 2;
    resetStack(pos);
    int prev = 0;
    bool havePrev = false;
    for (int depth = 1 + id % 2; depth <= maxDepth && !stopFlag; ++depth) {
        rootDepth = depth;
        selDepth = 0;
        const int score = aspiration(pos, depth, prev, havePrev && depth >= 5 && std::abs(prev) < VALUE_MATE_IN_MAX);
        if (stopFlag) break;
        prev = score;
        havePrev = true;
    }
    nodesShared.store(nodes, std::memory_order_relaxed);
}

uint64_t Search::totalNodes() const {
    uint64_t n = nodes;
    for (int i = 0; i < activeHelpers; ++i) n += helpers[i]->nodesShared.load(std::memory_order_relaxed);
    return n;
}

void Search::ponderhit() {
    startNs = nowNs();
    pondering = false;
}

int64_t Search::elapsed() const { return (nowNs() - startNs.load()) / 1000000; }

void Search::send(const std::string& s) {
    if (printInfo && output) output(s);
}

int Search::drawScore(const Position& pos) const {
    return pos.sideToMove() == rootColor ? -contemptCp : contemptCp;
}

void Search::checkLimits() {
    if (nodeLimit && nodes >= nodeLimit) {
        stopFlag = true;
        return;
    }
    if ((nodes & 1023) == 0) {
        nodesShared.store(nodes, std::memory_order_relaxed);
        if (timed && !pondering && elapsed() >= maximumMs) stopFlag = true;
    }
}

// ---------------------------------------------------------------------------------------------
// Personality configuration
// ---------------------------------------------------------------------------------------------

void Search::configure(const Position& pos) {
    ev.params = EvalParams{};
    style = StyleProfile{};
    human = HumanProfile{};
    contemptCp = cfg.contempt;
    quietChecks = true;
    qLimit = 1000;
    moodNote.clear();
    if (cfg.seed) rng.seed(cfg.seed * 0x9E3779B97F4A7C15ULL ^ pos.key());
    ev.params.noiseSeed = rng();
    EvalParams& P = ev.params;

    switch (cfg.mode) {
    case Mode::Max:
        break;
    case Mode::Aggressive:
        P.kingAttack = 210; P.kingSafety = 85; P.activity = 220; P.mobility = 125; P.threats = 130;
        P.sacrificeComp = 145; P.attackPawnDiscount = 75; P.attackMinorDiscount = 88; P.keepPieces = 35;
        P.oppositeCastling = 25; P.pawnStructure = 85; P.tension = 2;
        contemptCp += 45;
        style.active = true; style.internalPV = 3; style.margin = 30;
        style.wCheck = 14; style.wCapture = 2; style.wKingZone = 6; style.wSacrifice = 10; style.wTrade = -8;
        style.wComplexity = 1; style.wRetreat = -10; style.wForward = 5; style.wPawnBreak = 3;
        break;
    case Mode::Solid:
        P.kingSafety = 150; P.kingAttack = 85; P.pawnStructure = 150; P.pieces = 125; P.passedPawns = 110;
        P.mobility = 90; P.threats = 90; P.activity = 70; P.sacrificeComp = 55; P.tension = -3; P.tradeBias = 30;
        P.space = 115;
        style.active = true; style.internalPV = 3; style.margin = 15;
        style.wComplexity = -3; style.wSacrifice = -30; style.wRetreat = 2; style.wCastle = 15; style.wTrade = 4;
        style.wCheck = -2; style.wPawnBreak = -2;
        break;
    case Mode::Chaos:
        P.kingAttack = 160; P.kingSafety = 90; P.sacrificeComp = 150; P.tension = 6; P.imbalance = 8;
        P.pawnStructure = 60; P.keepPieces = 60; P.oppositeCastling = 40; P.mobility = 115; P.activity = 150;
        P.noise = 8;
        contemptCp += 60;
        style.active = true; style.internalPV = 4; style.margin = 45;
        style.wComplexity = 4; style.wSacrifice = 16; style.wCheck = 8; style.wTrade = -14; style.wPawnBreak = 10;
        style.wRetreat = -6; style.wForward = 3;
        break;
    case Mode::Grinder:
        P.passedPawns = 175; P.kingEndgame = 220; P.pawnStructure = 140; P.tradeBias = 110; P.keepPieces = -20;
        P.mobility = 95; P.kingAttack = 90; P.kingSafety = 110; P.sacrificeComp = 70; P.tension = -2; P.pieces = 110;
        contemptCp += 25;
        style.active = true; style.internalPV = 3; style.margin = 18;
        style.wTrade = 12; style.wPassedPush = 10; style.wKingActive = 8; style.wComplexity = -1;
        style.wSacrifice = -15; style.wCapture = 2;
        break;
    case Mode::Human: {
        const int elo = std::clamp(cfg.targetElo, 400, 2500);
        const double x = (2500 - elo) / 2100.0;  // 0 at 2500, 1 at 400
        human.depth = std::clamp(1 + (elo - 400) / 230, 1, 12);
        human.candidates = std::clamp(int(std::lround(10 - 6 * (elo - 400) / 2100.0)), 4, 10);
        human.qLimit = elo >= 2200 ? 1000 : 1 + (elo - 400) / 300;
        human.quietChecks = elo >= 1800;
        {   // How random the move choice is, interpolated (in log) between measured anchors. Measured against
            // Stockfish's UCI_Elo scale (see the vault): a lower value means fewer mistakes.
            static constexpr double anchors[][2] = {{400, 400}, {800, 300}, {1133, 200}, {1600, 30}, {2000, 24}, {2500, 12}};
            int k = 0;
            while (k + 2 < int(std::size(anchors)) && elo > anchors[k + 1][0]) ++k;
            const double f = std::clamp((elo - anchors[k][0]) / (anchors[k + 1][0] - anchors[k][0]), 0.0, 1.0);
            human.temperature = std::exp(std::log(anchors[k][1]) * (1 - f) + std::log(anchors[k + 1][1]) * f);
        }
        human.biasWeight = (2600 - elo) / 2200.0;
        human.blunderCheck = 1.0 - 0.70 * std::pow(x, 1.8);  // 400: 30%, 800: 52%, 1133: 68%, 1600: 85%, 2000: 95%
        P.noise = (2500 - elo) / 30;
        qLimit = human.qLimit;
        quietChecks = human.quietChecks;
        break;
    }
    }
    P.useNnue = cfg.nnue && cfg.mode == Mode::Max && !cfg.dynamicMood && NNUE::available();
    ev.engineColor = pos.sideToMove();
    if (cfg.dynamicMood) applyMood(pos);
}

void Search::applyMood(const Position& pos) {
    // Reuse the score of our own previous move in this game; otherwise judge the position afresh.
    const int plyGap = pos.gamePly() - lastGamePly;
    const bool recent = haveLastScore && (plyGap == 0 || plyGap == 2);
    const int mood = recent ? lastScore : ev.evaluate(pos);
    const double lose = std::clamp((-mood - 40) / 160.0, 0.0, 1.0);
    const double win = std::clamp((mood - 60) / 240.0, 0.0, 1.0);
    EvalParams& P = ev.params;
    const bool shapeRoot = cfg.mode != Mode::Human;
    if (lose > 0) {
        P.kingAttack += int(40 * lose);
        P.sacrificeComp += int(40 * lose);
        P.tension += int(3 * lose + 0.5);
        P.keepPieces += int(40 * lose);
        contemptCp += int(40 * lose);
        if (shapeRoot) {
            style.active = true;
            style.internalPV = std::max(style.internalPV, 3);
            style.margin += int(15 * lose);
            style.wComplexity += int(3 * lose + 0.5);
            style.wSacrifice += int(8 * lose);
            style.wTrade -= int(8 * lose);
        }
        moodNote = "mood: behind (" + std::to_string(mood) + "cp), taking practical chances";
    } else if (win > 0) {
        P.kingSafety += int(30 * win);
        P.tension -= int(3 * win + 0.5);
        P.tradeBias += int(80 * win);
        P.sacrificeComp = std::max(40, P.sacrificeComp - int(30 * win));
        if (shapeRoot) {
            if (style.active) {
                style.margin = std::max(5, style.margin - int(style.margin * 0.5 * win));
            } else {
                style.active = true;
                style.internalPV = 2;
                style.margin = int(8 * win);
            }
            style.wComplexity -= int(2 * win + 0.5);
            style.wSacrifice -= int(15 * win);
            style.wTrade += int(6 * win);
        }
        moodNote = "mood: ahead (+" + std::to_string(mood) + "cp), simplifying and tightening up";
    } else {
        moodNote = "mood: balanced";
    }
}

std::string Search::traceEval(const Position& pos, Color engineSide) {
    configure(pos);
    ev.engineColor = engineSide;
    return "Mode: " + modeName(cfg.mode) + "\n" + ev.trace(pos);
}

// ---------------------------------------------------------------------------------------------
// Time management
// ---------------------------------------------------------------------------------------------

void Search::setupTime(const Position& pos, const SearchLimits& lim, int legalCount) {
    timed = false;
    optimumMs = maximumMs = 0;
    nodeLimit = lim.nodes;
    const Color us = pos.sideToMove();
    if (lim.infinite) return;
    if (lim.movetime > 0) {
        timed = true;
        optimumMs = maximumMs = std::max<int64_t>(1, lim.movetime - cfg.moveOverhead);
        return;
    }
    if (lim.time[us] < 0) return;

    timed = true;
    const int64_t t = lim.time[us], inc = lim.inc[us];
    const int mtg = lim.movestogo > 0 ? std::min(lim.movestogo, 50) : std::max(18, 40 - pos.gamePly() / 6);
    const int64_t avail = std::max<int64_t>(1, t - cfg.moveOverhead);
    optimumMs = avail / mtg + inc * 3 / 4;
    maximumMs = std::min<int64_t>(optimumMs * 5, avail * (mtg == 1 ? 90 : 40) / 100);
    maximumMs = std::max<int64_t>(1, maximumMs);

    // Sharp positions (many captures available, checks) get more time; forced ones less.
    MoveList caps;
    generate<GEN_CAPTURES>(pos, caps);
    double sharp = 1.0 + 0.04 * std::min(caps.size, 8);
    if (pos.inCheck()) sharp *= 1.1;
    if (legalCount <= 3) sharp *= 0.6;
    optimumMs = int64_t(double(optimumMs) * sharp);
    if (legalCount == 1) optimumMs = std::min<int64_t>(optimumMs, 30);
    optimumMs = std::clamp<int64_t>(optimumMs, 1, maximumMs);
}

// ---------------------------------------------------------------------------------------------
// Search stack and move ordering
// ---------------------------------------------------------------------------------------------

namespace {

inline int capturedType(const Position& pos, Move m) {
    if (moveFlag(m) == FLAG_EP) return PAWN;
    return isCapture(m) ? int(typeOf(pos.pieceOn(toSq(m)))) : int(NO_PIECE_TYPE);
}

constexpr int ContPlies[] = {1, 2, 4};  // how far back continuation history looks

} // namespace

// contStack[ply + 4] holds the continuation table of the move being searched at `ply`,
// so the move made `n` plies before a node is at contStack[ply + 4 - n].
void Search::resetStack(const Position& pos) {
    std::fill(std::begin(contStack), std::end(contStack), nullptr);
    std::fill(std::begin(excludedMove), std::end(excludedMove), MOVE_NONE);
    std::fill(std::begin(doubleExt), std::end(doubleExt), 0);
    const Move last = pos.lastMove();
    if (last != MOVE_NONE && last != MOVE_NULL)
        contStack[3] = hist->cont[pos.pieceOn(toSq(last)) * 64 + toSq(last)];
}

// Call before making `m` at `ply`.
void Search::pushStack(const Position& pos, Move m, int ply) {
    contStack[ply + 4] = hist->cont[pos.pieceOn(fromSq(m)) * 64 + toSq(m)];
}

int Search::quietStat(const Position& pos, Move m, int ply) const {
    const int idx = pos.pieceOn(fromSq(m)) * 64 + toSq(m);
    int s = 2 * hist->quiet[pos.sideToMove()][fromSq(m)][toSq(m)];
    for (int back : ContPlies)
        if (const int16_t* t = contStack[ply + 4 - back]) s += t[idx];
    return s;
}

void Search::updateQuietHistory(const Position& pos, Move m, int ply, int bonus) {
    const int idx = pos.pieceOn(fromSq(m)) * 64 + toSq(m);
    History::gravity(hist->quiet[pos.sideToMove()][fromSq(m)][toSq(m)], bonus);
    for (int back : ContPlies)
        if (int16_t* t = contStack[ply + 4 - back]) History::gravity(t[idx], bonus);
}

int Search::corrected(const Position& pos, int rawEval) const {
    if (!useCorrection) return rawEval;
    return std::clamp(rawEval + hist->correction(pos), -VALUE_MATE_IN_MAX + 1, VALUE_MATE_IN_MAX - 1);
}

void Search::scoreMoves(const Position& pos, MoveList& ml, Move ttMove, int ply, bool qs) {
    const Move k1 = killers[ply][0], k2 = killers[ply][1];
    Move cm = MOVE_NONE;
    const Move last = pos.lastMove();
    if (last != MOVE_NONE && last != MOVE_NULL) cm = hist->counter[pos.pieceOn(toSq(last))][toSq(last)];

    for (int i = 0; i < ml.size; ++i) {
        const Move m = ml.moves[i];
        int s;
        if (m == ttMove) {
            s = 30000000;
        } else if (isCapture(m) || isPromotion(m)) {
            const int ct = capturedType(pos, m);
            const int victim = isCapture(m) ? SeeValue[ct] : 0;
            const int attacker = typeOf(pos.pieceOn(fromSq(m)));
            const int mvv = victim * 10 - attacker + (isPromotion(m) ? SeeValue[promoType(m)] : 0) +
                            hist->capture[pos.pieceOn(fromSq(m))][toSq(m)][ct] / 8;
            if (isPromotion(m) && promoType(m) != QUEEN) s = -20000000 + mvv;
            else if (qs) s = 20000000 + mvv;
            else s = (pos.see(m) >= 0 ? 20000000 : -10000000) + mvv;
        } else if (m == k1) {
            s = 19000000;
        } else if (m == k2) {
            s = 18900000;
        } else if (m == cm) {
            s = 18800000;
        } else {
            s = quietStat(pos, m, ply);
        }
        ml.scores[i] = s;
    }
}

// After a beta cutoff: reward the move that caused it, penalise the ones tried before it.
void Search::updateStats(const Position& pos, Move best, int ply, int depth, const Move* quiets, int nQuiets,
                         const Move* captures, int nCaptures) {
    const int bonus = std::min(2000, 16 * depth * depth + 32 * depth);
    auto updateCapture = [&](Move m, int b) {
        History::gravity(hist->capture[pos.pieceOn(fromSq(m))][toSq(m)][capturedType(pos, m)], b);
    };
    if (!isCapture(best) && !isPromotion(best)) {
        updateQuietHistory(pos, best, ply, bonus);
        for (int i = 0; i < nQuiets; ++i) updateQuietHistory(pos, quiets[i], ply, -bonus);
        if (killers[ply][0] != best) {
            killers[ply][1] = killers[ply][0];
            killers[ply][0] = best;
        }
        const Move last = pos.lastMove();
        if (last != MOVE_NONE && last != MOVE_NULL) hist->counter[pos.pieceOn(toSq(last))][toSq(last)] = best;
    } else {
        updateCapture(best, bonus);
    }
    for (int i = 0; i < nCaptures; ++i) updateCapture(captures[i], -bonus);
}

// ---------------------------------------------------------------------------------------------
// Alpha-beta (PVS)
// ---------------------------------------------------------------------------------------------

int Search::search(Position& pos, int alpha, int beta, int depth, int ply, bool cutNode) {
    const bool pvNode = beta - alpha > 1;
    const bool root = ply == 0;
    pvLen[ply] = ply;
    if (depth <= 0) return qsearch(pos, alpha, beta, ply, 0);

    ++nodes;
    checkLimits();
    if (stopFlag) return 0;
    if (ply > selDepth) selDepth = ply;

    if (!root) {
        if (pos.isDraw(ply)) return drawScore(pos);
        if (ply >= MAX_PLY - 4) return pos.inCheck() ? 0 : ev.evaluate(pos);
        alpha = std::max(alpha, -VALUE_MATE + ply);
        beta = std::min(beta, VALUE_MATE - ply - 1);
        if (alpha >= beta) return alpha;
    }

    const bool inCheck = pos.inCheck();
    const Key key = pos.key();
    const Color us = pos.sideToMove();
    const Move excluded = excludedMove[ply];  // set while testing whether the hash move is singular

    bool ttHit;
    TTEntry tte;
    TTSlot* slot = tt->probe(key, ttHit, tte);
    Move ttMove = MOVE_NONE;
    int ttScore = VALUE_NONE;
    if (ttHit) {
        ttScore = scoreFromTT(tte.score, ply);
        ttMove = tte.move;
        if (ttMove && !pos.pseudoLegal(ttMove)) ttMove = MOVE_NONE;
        if (!pvNode && !excluded && tte.depth >= depth && ttScore != VALUE_NONE) {
            const Bound b = tte.bound();
            if (b == BOUND_EXACT || (b == BOUND_LOWER && ttScore >= beta) || (b == BOUND_UPPER && ttScore <= alpha))
                return ttScore;
        }
    }

    // The table keeps the raw evaluation; the correction is applied on the way out.
    int rawEval = VALUE_NONE, staticEval = VALUE_NONE, evalAdj = VALUE_NONE;
    if (!inCheck) {
        rawEval = (ttHit && tte.eval != VALUE_NONE) ? int(tte.eval) : ev.evaluate(pos);
        staticEval = corrected(pos, rawEval);
        evalAdj = staticEval;
        if (ttHit && ttScore != VALUE_NONE &&
            ((tte.bound() == BOUND_LOWER && ttScore > staticEval) || (tte.bound() == BOUND_UPPER && ttScore < staticEval)))
            evalAdj = ttScore;
    }
    evalStack[ply] = staticEval;
    const bool improving = !inCheck && ply >= 2 && evalStack[ply - 2] != VALUE_NONE && staticEval > evalStack[ply - 2];

    if (!pvNode && !inCheck && !root && !excluded) {
        // Reverse futility pruning.
        if (depth <= 8 && std::abs(beta) < VALUE_MATE_IN_MAX && evalAdj - 80 * (depth - (improving ? 1 : 0)) >= beta)
            return evalAdj;
        // Razoring.
        if (depth <= 3 && evalAdj + 250 * depth < alpha) {
            int v = qsearch(pos, alpha, alpha + 1, ply, 0);
            if (v <= alpha) return v;
        }
        // Null-move pruning.
        if (depth >= 3 && evalAdj >= beta && pos.lastMove() != MOVE_NULL && pos.nonPawnCount(us) > 0 &&
            beta > -VALUE_MATE_IN_MAX) {
            const int R = 3 + depth / 4 + std::min(3, (evalAdj - beta) / 200);
            contStack[ply + 4] = nullptr;
            doubleExt[ply + 1] = doubleExt[ply];
            pos.makeNull();
            int v = -search(pos, -beta, -beta + 1, depth - 1 - R, ply + 1, !cutNode);
            pos.unmakeNull();
            if (stopFlag) return 0;
            if (v >= beta) return v >= VALUE_MATE_IN_MAX ? beta : v;
        }
        // ProbCut: a good capture that still beats beta by a margin at reduced depth almost always holds.
        const int probBeta = beta + 190 - (improving ? 50 : 0);
        if (depth >= 5 && std::abs(beta) < VALUE_MATE_IN_MAX &&
            !(ttHit && tte.depth >= depth - 3 && ttScore != VALUE_NONE && ttScore < probBeta)) {
            MoveList caps;
            generate<GEN_CAPTURES>(pos, caps);
            scoreMoves(pos, caps, ttMove, ply, false);
            for (int i = 0; i < caps.size; ++i) {
                pickNext(caps, i);
                const Move m = caps.moves[i];
                if (isPromotion(m) && promoType(m) != QUEEN) continue;
                if (!pos.legal(m) || pos.see(m) < probBeta - staticEval) continue;
                pushStack(pos, m, ply);
                doubleExt[ply + 1] = doubleExt[ply];
                pos.makeMove(m);
                int v = -qsearch(pos, -probBeta, -probBeta + 1, ply + 1, 0);
                if (v >= probBeta) v = -search(pos, -probBeta, -probBeta + 1, depth - 4, ply + 1, !cutNode);
                pos.unmakeMove(m);
                if (stopFlag) return 0;
                if (v >= probBeta) {
                    slot = tt->probe(key, ttHit, tte);
                    tt->store(slot, key, m, scoreToTT(v, ply), rawEval, depth - 3, BOUND_LOWER);
                    return std::abs(v) < VALUE_MATE_IN_MAX ? v - (probBeta - beta) : v;
                }
            }
        }
    }

    // Internal iterative reduction.
    if (depth >= 4 && !ttMove && !excluded && (pvNode || cutNode)) --depth;

    MoveList ml;
    generate<GEN_ALL>(pos, ml);
    scoreMoves(pos, ml, ttMove, ply, false);
    const bool ttCapture = ttMove && (isCapture(ttMove) || isPromotion(ttMove));

    Move quiets[64], captures[32];
    int nQuiets = 0, nCaptures = 0;
    int bestScore = -VALUE_INF, legalCount = 0;
    Move bestMove = MOVE_NONE;
    const int origAlpha = alpha;

    for (int i = 0; i < ml.size; ++i) {
        pickNext(ml, i);
        const Move m = ml.moves[i];
        if (m == excluded || !pos.legal(m)) continue;
        if (root) {
            if (std::find(rootExcluded.begin(), rootExcluded.end(), m) != rootExcluded.end()) continue;
            if (!rootAllowed.empty() && std::find(rootAllowed.begin(), rootAllowed.end(), m) == rootAllowed.end())
                continue;
        }
        ++legalCount;
        const bool quiet = !isCapture(m) && !isPromotion(m);
        const bool givesCheck = pos.givesCheck(m);
        const int moveScore = ml.scores[i];
        const int stat = quiet ? quietStat(pos, m, ply)
                               : hist->capture[pos.pieceOn(fromSq(m))][toSq(m)][capturedType(pos, m)];

        if (!root && bestScore > -VALUE_MATE_IN_MAX && pos.nonPawnCount(us) > 0) {
            if (quiet && !givesCheck) {
                if (depth <= 7 && legalCount > (5 + depth * depth) / (improving ? 1 : 2)) continue;
                if (depth <= 4 && moveScore < 18800000 && stat < -6000 * depth) continue;
                if (!inCheck && depth <= 6 && staticEval + 100 + 90 * depth + stat / 256 <= alpha) continue;
                if (depth <= 7 && pos.see(m) < -40 * depth) continue;
            } else if (!quiet && !givesCheck && depth <= 6 && moveScore < 0 && pos.see(m) < -90 * depth) {
                continue;
            }
        }

        // Singular extension: if every other move is clearly worse than the hash move, search it deeper.
        int extension = 0;
        if (!root && !excluded && m == ttMove && depth >= 7 && ply < 2 * rootDepth && ttScore != VALUE_NONE &&
            std::abs(ttScore) < VALUE_MATE_IN_MAX && tte.depth >= depth - 3 && (tte.bound() & BOUND_LOWER)) {
            const int singularBeta = ttScore - 2 * depth;
            excludedMove[ply] = m;
            const int v = search(pos, singularBeta - 1, singularBeta, (depth - 1) / 2, ply, cutNode);
            excludedMove[ply] = MOVE_NONE;
            pvLen[ply] = ply;
            if (stopFlag) return 0;
            if (v < singularBeta) extension = (!pvNode && v < singularBeta - 20 && doubleExt[ply] < 6) ? 2 : 1;
            else if (singularBeta >= beta) return singularBeta;  // a second move also beats beta
            else if (ttScore >= beta) extension = -1;
        }
        if (givesCheck && extension < 1 && ply < 2 * rootDepth && pos.see(m) >= 0) extension = 1;

        int newDepth = depth - 1 + extension;
        doubleExt[ply + 1] = doubleExt[ply] + (extension == 2 ? 1 : 0);

        pushStack(pos, m, ply);
        pos.makeMove(m);
        int score;
        if (legalCount == 1) {
            score = -search(pos, -beta, -alpha, newDepth, ply + 1, false);
        } else {
            int R = 0;
            if (depth >= 3 && legalCount > 2 + (pvNode ? 1 : 0) && (quiet || moveScore < 0)) {
                R = lmrTable[std::min(depth, 63)][std::min(legalCount, 63)];
                if (pvNode) --R;
                if (cutNode) ++R;
                if (!improving) ++R;
                if (givesCheck) --R;
                if (quiet && ttCapture) ++R;
                R -= std::clamp(stat / (quiet ? 16000 : 6000), -2, 2);
                if (moveScore >= 18800000) --R;
                R = std::max(0, std::min(R, newDepth - 1));
            }
            score = -search(pos, -alpha - 1, -alpha, newDepth - R, ply + 1, true);
            if (score > alpha && R > 0) {
                // Search a little deeper after a surprisingly good result, shallower after a marginal one.
                const int reduced = newDepth - R;
                if (score > bestScore + 60 + 2 * newDepth && ply < 2 * rootDepth) ++newDepth;
                else if (score < bestScore + newDepth) --newDepth;
                if (newDepth > reduced) score = -search(pos, -alpha - 1, -alpha, newDepth, ply + 1, !cutNode);
            }
            if (score > alpha && score < beta) score = -search(pos, -beta, -alpha, newDepth, ply + 1, false);
        }
        pos.unmakeMove(m);
        if (stopFlag) return 0;

        if (score > bestScore) {
            bestScore = score;
            if (score > alpha) {
                bestMove = m;
                pvTable[ply][ply] = m;
                for (int j = ply + 1; j < pvLen[ply + 1]; ++j) pvTable[ply][j] = pvTable[ply + 1][j];
                pvLen[ply] = std::max(pvLen[ply + 1], ply + 1);
                if (score >= beta) {
                    updateStats(pos, m, ply, depth, quiets, nQuiets, captures, nCaptures);
                    break;
                }
                alpha = score;
            }
        }
        if (m != bestMove) {
            if (quiet && nQuiets < 64) quiets[nQuiets++] = m;
            else if (!quiet && nCaptures < 32) captures[nCaptures++] = m;
        }
    }

    if (legalCount == 0) {
        if (excluded || root) return alpha;
        return inCheck ? -VALUE_MATE + ply : drawScore(pos);
    }

    if (!excluded && !(root && !rootExcluded.empty())) {
        const Bound b = bestScore >= beta ? BOUND_LOWER : (bestScore > origAlpha ? BOUND_EXACT : BOUND_UPPER);
        // Learn from the gap between evaluation and search, when the bound says which way it points
        // and the best move is not a capture (which the evaluation cannot be expected to foresee).
        if (useCorrection && !inCheck && std::abs(bestScore) < VALUE_MATE_IN_MAX &&
            (bestMove == MOVE_NONE || (!isCapture(bestMove) && !isPromotion(bestMove))) &&
            !(b == BOUND_LOWER && bestScore <= staticEval) && !(b == BOUND_UPPER && bestScore >= staticEval))
            hist->updateCorrection(pos, bestScore - staticEval, depth);
        slot = tt->probe(key, ttHit, tte);
        tt->store(slot, key, bestMove, scoreToTT(bestScore, ply), rawEval, depth, b);
    }
    return bestScore;
}

// ---------------------------------------------------------------------------------------------
// Quiescence search: captures, queen promotions, check evasions and (first ply) quiet checks.
// ---------------------------------------------------------------------------------------------

int Search::qsearch(Position& pos, int alpha, int beta, int ply, int qdepth) {
    pvLen[ply] = ply;
    ++nodes;
    checkLimits();
    if (stopFlag) return 0;
    if (ply > selDepth) selDepth = ply;
    if (pos.isDraw(ply)) return drawScore(pos);
    const bool inCheck = pos.inCheck();
    if (ply >= MAX_PLY - 4) return inCheck ? 0 : ev.evaluate(pos);

    const bool pvNode = beta - alpha > 1;
    const Key key = pos.key();
    bool ttHit;
    TTEntry tte;
    TTSlot* slot = tt->probe(key, ttHit, tte);
    Move ttMove = MOVE_NONE;
    int ttScore = VALUE_NONE;
    if (ttHit) {
        ttScore = scoreFromTT(tte.score, ply);
        ttMove = tte.move;
        if (ttMove && !pos.pseudoLegal(ttMove)) ttMove = MOVE_NONE;
        if (!pvNode && ttScore != VALUE_NONE) {
            const Bound b = tte.bound();
            if (b == BOUND_EXACT || (b == BOUND_LOWER && ttScore >= beta) || (b == BOUND_UPPER && ttScore <= alpha))
                return ttScore;
        }
    }

    int bestScore, staticEval = VALUE_NONE, rawEval = VALUE_NONE;
    if (inCheck) {
        if (qdepth >= qLimit + 3) return ev.evaluate(pos);
        bestScore = -VALUE_INF;
    } else {
        rawEval = (ttHit && tte.eval != VALUE_NONE) ? int(tte.eval) : ev.evaluate(pos);
        staticEval = corrected(pos, rawEval);
        bestScore = staticEval;
        if (ttHit && ttScore != VALUE_NONE &&
            ((tte.bound() == BOUND_LOWER && ttScore > bestScore) || (tte.bound() == BOUND_UPPER && ttScore < bestScore)))
            bestScore = ttScore;
        if (bestScore >= beta) {
            if (!ttHit) tt->store(slot, key, MOVE_NONE, scoreToTT(bestScore, ply), rawEval, 0, BOUND_LOWER);
            return bestScore;
        }
        if (bestScore > alpha) alpha = bestScore;
        if (qdepth >= qLimit) return bestScore;
    }

    const int origAlpha = alpha;
    Move bestMove = MOVE_NONE;
    int legalCount = 0;

    auto tryMove = [&](Move m) -> bool {  // returns true on beta cutoff
        pushStack(pos, m, ply);
        pos.makeMove(m);
        int score = -qsearch(pos, -beta, -alpha, ply + 1, qdepth + 1);
        pos.unmakeMove(m);
        if (stopFlag) return true;
        if (score > bestScore) {
            bestScore = score;
            if (score > alpha) {
                bestMove = m;
                pvTable[ply][ply] = m;
                for (int j = ply + 1; j < pvLen[ply + 1]; ++j) pvTable[ply][j] = pvTable[ply + 1][j];
                pvLen[ply] = std::max(pvLen[ply + 1], ply + 1);
                if (score >= beta) return true;
                alpha = score;
            }
        }
        return false;
    };

    MoveList ml;
    if (inCheck) generate<GEN_ALL>(pos, ml);
    else generate<GEN_CAPTURES>(pos, ml);
    scoreMoves(pos, ml, ttMove, ply, true);

    bool cutoff = false;
    for (int i = 0; i < ml.size && !cutoff; ++i) {
        pickNext(ml, i);
        const Move m = ml.moves[i];
        if (!pos.legal(m)) continue;
        ++legalCount;
        if (!inCheck) {
            if (isPromotion(m) && promoType(m) != QUEEN) continue;
            if (!isPromotion(m)) {
                const int capVal = moveFlag(m) == FLAG_EP ? SeeValue[PAWN] : SeeValue[typeOf(pos.pieceOn(toSq(m)))];
                if (staticEval + capVal + 200 <= alpha && !pos.givesCheck(m)) continue;
            }
            if (pos.see(m) < 0) continue;
        }
        cutoff = tryMove(m);
    }
    if (stopFlag) return 0;
    if (inCheck && legalCount == 0) return -VALUE_MATE + ply;

    if (!cutoff && !inCheck && qdepth == 0 && quietChecks) {
        MoveList qm;
        generate<GEN_QUIETS>(pos, qm);
        for (int i = 0; i < qm.size && !cutoff; ++i) {
            const Move m = qm.moves[i];
            if (isCastle(m) || !pos.givesCheck(m) || !pos.legal(m) || pos.see(m) < 0) continue;
            cutoff = tryMove(m);
        }
        if (stopFlag) return 0;
    }

    const Bound b = bestScore >= beta ? BOUND_LOWER : (bestScore > origAlpha ? BOUND_EXACT : BOUND_UPPER);
    slot = tt->probe(key, ttHit, tte);
    tt->store(slot, key, bestMove, scoreToTT(bestScore, ply), rawEval, 0, b);
    return bestScore;
}

// ---------------------------------------------------------------------------------------------
// Root: iterative deepening, aspiration windows, MultiPV, personality pick
// ---------------------------------------------------------------------------------------------

// One root search at `depth` with an aspiration window around `prev`, widened until the score fits.
int Search::aspiration(Position& pos, int depth, int prev, bool usePrev) {
    int alpha = -VALUE_INF, beta = VALUE_INF, delta = 18;
    if (usePrev) {
        alpha = std::max(prev - delta, -VALUE_INF);
        beta = std::min(prev + delta, VALUE_INF);
    }
    int score = 0;
    while (true) {
        score = search(pos, alpha, beta, depth, 0, false);
        if (stopFlag) break;
        if (score <= alpha) {
            beta = (alpha + beta) / 2;
            alpha = std::max(score - delta, -VALUE_INF);
        } else if (score >= beta) {
            beta = std::min(score + delta, VALUE_INF);
        } else {
            break;
        }
        delta += delta;
        if (delta > 1000) {
            alpha = -VALUE_INF;
            beta = VALUE_INF;
        }
    }
    return score;
}

void Search::emitInfo(const std::vector<RootLine>& lines, int count) {
    if (!printInfo || !output) return;
    const int64_t ms = std::max<int64_t>(1, elapsed());
    const uint64_t nodes = totalNodes();
    for (int i = 0; i < count && i < int(lines.size()); ++i) {
        const RootLine& L = lines[i];
        std::ostringstream os;
        os << "info depth " << L.depth << " seldepth " << std::max(L.selDepth, L.depth) << " multipv " << (i + 1)
           << " score " << uciScore(L.score) << " nodes " << nodes << " nps " << (nodes * 1000 / uint64_t(ms))
           << " hashfull " << tt->hashfull() << " time " << ms << " pv";
        for (Move m : L.pv) os << ' ' << Position::uci(m);
        output(os.str());
    }
}

SearchResult Search::think(Position& pos, const SearchLimits& lim) {
    startNs = nowNs();
    pondering = lim.ponder;
    nodes = 0;
    SearchResult res;
    rootColor = pos.sideToMove();

    // Asymmetric personality evaluations are not valid for the other colour: drop stale entries.
    const bool asymmetric = cfg.mode != Mode::Max || cfg.dynamicMood;
    if (asymmetric && lastRootColor >= 0 && lastRootColor != int(rootColor)) {
        tt->clear();
        hist->clearCorrection();
    }

    configure(pos);
    tt->newSearch();
    activeHelpers = 0;
    std::memset(killers, 0, sizeof(killers));
    for (auto& a : hist->quiet)
        for (auto& b : a)
            for (int& h : b) h /= 2;
    resetStack(pos);

    MoveList legal;
    generateLegal(pos, legal);
    rootExcluded.clear();
    rootAllowed.clear();
    for (Move m : lim.searchMoves)
        for (int i = 0; i < legal.size; ++i)
            if (legal.moves[i] == m) rootAllowed.push_back(m);
    const int nRoot = rootAllowed.empty() ? legal.size : int(rootAllowed.size());

    if (nRoot == 0) {
        res.score = pos.inCheck() ? -VALUE_MATE : 0;
        send(pos.inCheck() ? "info depth 0 score mate 0" : "info depth 0 score cp 0");
        while ((lim.infinite || pondering) && !stopFlag) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return res;
    }

    setupTime(pos, lim, nRoot);
    int K = std::max(cfg.multiPV, style.active ? style.internalPV : 1);
    if (cfg.mode == Mode::Human) K = std::max(K, human.candidates);
    K = std::min(K, nRoot);
    const int displayK = std::min(cfg.multiPV, K);
    int maxDepth = lim.depth > 0 ? std::min(lim.depth, MAX_PLY - 8) : MAX_PLY - 8;
    if (cfg.mode == Mode::Human) maxDepth = std::min(maxDepth, human.depth);

    // Human mode stays on one thread: its weakness is deliberate and tuned for a single search.
    std::vector<std::thread> workers;
    if (cfg.mode != Mode::Human) {
        for (size_t i = 0; i < helpers.size(); ++i) {
            Search& h = *helpers[i];
            h.prepareHelper(*this);
            workers.emplace_back([&h, pos, maxDepth, i]() mutable { h.helperLoop(pos, maxDepth, int(i) + 1); });
        }
        activeHelpers = int(workers.size());
    }

    std::vector<RootLine> completed;
    double instability = 0.0;
    Move prevBest = MOVE_NONE;
    int prevScore = 0;

    for (int depth = 1; depth <= maxDepth; ++depth) {
        rootDepth = depth;
        rootExcluded.clear();
        std::vector<RootLine> cur;
        for (int pvIdx = 0; pvIdx < K; ++pvIdx) {
            selDepth = 0;
            const bool usePrev = depth >= 5 && pvIdx < int(completed.size()) &&
                                 std::abs(completed[pvIdx].score) < VALUE_MATE_IN_MAX;
            const int score = aspiration(pos, depth, usePrev ? completed[pvIdx].score : 0, usePrev);
            if (stopFlag) break;
            RootLine L;
            L.move = pvTable[0][0];
            L.score = score;
            L.depth = depth;
            L.selDepth = selDepth;
            L.pv.assign(&pvTable[0][0], &pvTable[0][0] + std::max(1, pvLen[0]));
            if (L.move == MOVE_NONE) break;
            cur.push_back(L);
            rootExcluded.push_back(L.move);
        }

        if (stopFlag) {
            // Keep finished lines of the interrupted iteration (MultiPV), fill up with older ones.
            if (!cur.empty() && K > 1) {
                for (const RootLine& l : completed) {
                    if (int(cur.size()) >= K) break;
                    bool dup = false;
                    for (const RootLine& c : cur) dup |= c.move == l.move;
                    if (!dup) cur.push_back(l);
                }
                completed = cur;
                std::stable_sort(completed.begin(), completed.end(),
                                 [](const RootLine& a, const RootLine& b) { return a.score > b.score; });
            }
            break;
        }

        completed = cur;
        std::stable_sort(completed.begin(), completed.end(),
                         [](const RootLine& a, const RootLine& b) { return a.score > b.score; });
        emitInfo(completed, displayK);

        const Move best = completed[0].move;
        const int bs = completed[0].score;
        instability = instability * 0.6 + ((depth > 1 && best != prevBest) ? 1.0 : 0.0);
        prevBest = best;

        if (timed && !pondering && lim.movetime <= 0) {
            double factor = 1.0 + instability * 0.8;
            if (depth > 4 && bs < prevScore - 25) factor *= 1.0 + std::min(0.6, (prevScore - bs) / 100.0);
            if (nRoot == 1 && depth >= 4) break;
            if (double(elapsed()) > double(optimumMs) * factor * 0.55) break;
        }
        prevScore = bs;
        if ((timed || nodeLimit) && K == 1 && std::abs(bs) >= VALUE_MATE_IN_MAX && depth > (VALUE_MATE - std::abs(bs)) + 4)
            break;
    }

    while ((lim.infinite || pondering) && !stopFlag) std::this_thread::sleep_for(std::chrono::milliseconds(1));

    for (auto& h : helpers) h->stopFlag = true;
    for (auto& w : workers) w.join();
    uint64_t helperNodes = 0;
    for (int i = 0; i < activeHelpers; ++i) helperNodes += helpers[i]->nodes;

    if (completed.empty()) {
        // Stopped before depth 1 finished: run an unlimited 1-ply search (sub-millisecond) for a sane move.
        const bool wasStopped = stopFlag;
        const bool wasTimed = timed;
        const uint64_t savedNodeLimit = nodeLimit;
        stopFlag = false;
        timed = false;
        nodeLimit = 0;
        rootExcluded.clear();
        rootDepth = 1;
        RootLine L;
        L.score = search(pos, -VALUE_INF, VALUE_INF, 1, 0, false);
        L.move = pvTable[0][0];
        if (L.move == MOVE_NONE) L.move = rootAllowed.empty() ? legal.moves[0] : rootAllowed[0];
        L.depth = 1;
        L.pv = {L.move};
        completed.push_back(L);
        stopFlag = wasStopped;
        timed = wasTimed;
        nodeLimit = savedNodeLimit;
    }

    std::string note;
    const RootLine* chosen = &completed[0];
    if (cfg.mode == Mode::Human) chosen = &pickHuman(pos, completed, note);
    else if (style.active && completed.size() > 1) chosen = &pickStyle(pos, completed, note);
    if (cfg.dynamicMood && !moodNote.empty()) note = moodNote + (note.empty() ? "" : "; " + note);

    res.best = chosen->move;
    res.ponder = chosen->pv.size() > 1 ? chosen->pv[1] : MOVE_NONE;
    res.pv = chosen->pv;
    res.score = chosen->score;
    res.depth = completed[0].depth;
    res.nodes = nodes + helperNodes;
    res.timeMs = int(elapsed());
    res.note = note;
    if (!note.empty()) send("info string " + note);

    lastScore = chosen->score;
    haveLastScore = true;
    lastGamePly = pos.gamePly();
    lastRootColor = int(rootColor);
    return res;
}

// ---------------------------------------------------------------------------------------------
// Personality root choice
// ---------------------------------------------------------------------------------------------

const RootLine& Search::pickStyle(Position& pos, const std::vector<RootLine>& lines, std::string& note) {
    const int best = lines[0].score;
    if (std::abs(best) >= VALUE_MATE_IN_MAX) return lines[0];  // forced lines: play objectively
    const Color us = pos.sideToMove(), them = ~us;
    const bool endgame = pos.nonPawnCount(WHITE) + pos.nonPawnCount(BLACK) <= 4;
    size_t bestIdx = 0;
    int bestVal = -VALUE_INF, bestBonus = 0;

    for (size_t i = 0; i < lines.size(); ++i) {
        const RootLine& L = lines[i];
        if (best - L.score > style.margin || std::abs(L.score) >= VALUE_MATE_IN_MAX) continue;
        const Move m = L.move;
        const int from = fromSq(m), to = toSq(m);
        const PieceType pt = typeOf(pos.pieceOn(from));
        const bool cap = isCapture(m);
        const int see = pos.see(m);
        const int capVal = !cap ? 0 : moveFlag(m) == FLAG_EP ? SeeValue[PAWN] : SeeValue[typeOf(pos.pieceOn(to))];
        const bool trade = cap && pt != KING && std::abs(capVal - SeeValue[pt]) <= 60;
        const bool sacrifice = see <= -100;
        const int dr = relRank(us, to) - relRank(us, from);
        const bool pawnBreak = pt == PAWN && (BB::PawnAttacks[us][to] & pos.pieces(them, PAWN));
        const bool passedPush = pt == PAWN && !(BB::PassedMask[us][from] & pos.pieces(them, PAWN));

        pos.makeMove(m);
        const bool check = pos.inCheck();
        const int eksq = pos.kingSq(them);
        const Bitboard zone = BB::KingAttacks[eksq] | sqBB(eksq);
        const PieceType npt = isPromotion(m) ? promoType(m) : pt;
        const Bitboard att = npt == PAWN ? BB::PawnAttacks[us][to] : BB::attacks(npt, to, pos.occupied());
        const int kz = popcount(att & zone);
        int complexity = 0;
        for (int c = 0; c < 2; ++c) {
            Bitboard b = pos.pieces(Color(c)) & ~pos.pieces(Color(c), KING);
            while (b) {
                int s = popLsb(b);
                if (pos.attackersTo(s, pos.occupied()) & pos.pieces(~Color(c))) ++complexity;
            }
        }
        pos.unmakeMove(m);

        int tradeW = style.wTrade;
        if (cfg.mode == Mode::Grinder) {
            if (best >= 25) tradeW *= 2;
            else if (best <= -25) tradeW = -std::abs(tradeW);
        }
        int bonus = 0;
        if (check) bonus += style.wCheck;
        if (cap) bonus += style.wCapture;
        bonus += style.wKingZone * kz;
        if (sacrifice) bonus += style.wSacrifice;
        if (trade) bonus += tradeW;
        bonus += style.wComplexity * std::min(complexity, 12);
        if (pt != PAWN && pt != KING && !cap) bonus += dr < 0 ? style.wRetreat : dr > 0 ? style.wForward : 0;
        if (pawnBreak) bonus += style.wPawnBreak;
        if (passedPush) bonus += style.wPassedPush;
        if (pt == KING && endgame && !isCastle(m)) bonus += style.wKingActive;
        if (isCastle(m)) bonus += style.wCastle;

        const int val = L.score + bonus;
        if (val > bestVal) {
            bestVal = val;
            bestIdx = i;
            bestBonus = bonus;
        }
    }
    if (bestIdx != 0) {
        std::ostringstream os;
        os << modeName(cfg.mode) << " style: plays " << Position::uci(lines[bestIdx].move) << " ("
           << lines[bestIdx].score << "cp, style " << (bestBonus >= 0 ? "+" : "") << bestBonus << ") over "
           << Position::uci(lines[0].move) << " (" << lines[0].score << "cp)";
        note = os.str();
    }
    return lines[bestIdx];
}

// Scores each candidate with a short tactical search that ignores the human-mode handicaps (no noise,
// full capture sequences). It sees hanging pieces, missed free material and mate in one, not deep tactics.
std::vector<int> Search::verifyCandidates(Position& pos, const std::vector<RootLine>& lines) {
    const bool wasStopped = stopFlag;
    const bool wasTimed = timed;
    const uint64_t savedNodeLimit = nodeLimit;
    stopFlag = false;
    timed = false;
    nodeLimit = 0;
    qLimit = 1000;
    quietChecks = true;
    ev.params = EvalParams{};
    TranspositionTable* const mainTT = tt;
    tt = &checkTT;  // keep scores from the handicapped search out of the check
    tt->clear();
    useCorrection = false;

    std::vector<int> scores;
    for (const RootLine& L : lines) {
        pushStack(pos, L.move, 0);
        pos.makeMove(L.move);
        scores.push_back(-search(pos, -VALUE_INF, VALUE_INF, 2, 1, false));
        pos.unmakeMove(L.move);
    }

    tt = mainTT;
    useCorrection = true;
    stopFlag = wasStopped;
    timed = wasTimed;
    nodeLimit = savedNodeLimit;
    return scores;
}

const RootLine& Search::pickHuman(Position& pos, const std::vector<RootLine>& lines, std::string& note) {
    const Color us = pos.sideToMove(), them = ~us;
    const double T = human.temperature, w = human.biasWeight;
    const bool opening = pos.gamePly() < 24;
    const bool middlegame = pos.nonPawnCount(WHITE) + pos.nonPawnCount(BLACK) > 6;
    const Move last = pos.lastMove();
    const int lastTo = (last != MOVE_NONE && last != MOVE_NULL) ? toSq(last) : -1;
    const int elo = std::clamp(cfg.targetElo, 400, 2500);

    std::vector<double> util(lines.size());
    for (size_t i = 0; i < lines.size(); ++i) {
        const RootLine& L = lines[i];
        const Move m = L.move;
        const int from = fromSq(m), to = toSq(m);
        const PieceType pt = typeOf(pos.pieceOn(from));
        double s = std::clamp(L.score, -1500, 1500);
        if (L.score >= VALUE_MATE_IN_MAX) s = 1500 + (elo >= 900 ? 600 : 0);

        double b = 0;
        if (isCapture(m)) {
            b += 40;  // captures are natural and attractive
            const int cv = moveFlag(m) == FLAG_EP ? SeeValue[PAWN] : SeeValue[typeOf(pos.pieceOn(to))];
            if (cv > SeeValue[pt]) b += 20;
            if (to == lastTo) b += 50;  // recapture
        }
        pos.makeMove(m);
        const bool check = pos.inCheck();
        const PieceType npt = isPromotion(m) ? promoType(m) : pt;
        Bitboard tg = (npt == PAWN ? BB::PawnAttacks[us][to] : BB::attacks(npt, to, pos.occupied())) &
                      pos.pieces(them) & ~pos.pieces(them, KING);
        bool threat = false;
        while (tg) {
            int s2 = popLsb(tg);
            if (SeeValue[typeOf(pos.pieceOn(s2))] > SeeValue[npt]) threat = true;
        }
        pos.unmakeMove(m);
        if (check) b += 35;                      // checks are seen first
        if (threat) b += 20;                     // obvious attacks on bigger pieces
        if (opening && (pt == KNIGHT || pt == BISHOP) && relRank(us, from) == 0 && relRank(us, to) > 0) b += 30;
        if (isCastle(m) && middlegame) b += 40;
        if (opening && pt == PAWN && !isCapture(m) && (fileOf(to) == 3 || fileOf(to) == 4)) b += 15;
        if (pt != PAWN && !isCapture(m) && relRank(us, to) < relRank(us, from)) b -= 30;  // quiet retreats get missed
        if (pt == KING && !isCastle(m) && middlegame) b -= 40;
        util[i] = (s + w * b) / T;
    }
    // Most turns the player double-checks the move and rejects anything that drops two pawns or more;
    // the stronger the player, the more often. Smaller inaccuracies are left to chance.
    size_t rejected = 0;
    std::uniform_real_distribution<double> coin(0.0, 1.0);
    if (lines.size() > 1 && coin(rng) < human.blunderCheck) {
        const std::vector<int> safety = verifyCandidates(pos, lines);
        const int safest = *std::max_element(safety.begin(), safety.end());
        for (size_t i = 0; i < lines.size(); ++i)
            if (safest - safety[i] >= 200) {
                util[i] = -1e9;
                ++rejected;
            }
    }
    const double mx = *std::max_element(util.begin(), util.end());
    double sum = 0;
    for (double& u : util) sum += (u = std::exp(u - mx));
    std::uniform_real_distribution<double> dist(0.0, sum);
    double r = dist(rng);
    size_t idx = 0;
    for (; idx + 1 < util.size(); ++idx) {
        if (r < util[idx]) break;
        r -= util[idx];
    }
    std::ostringstream os;
    os.setf(std::ios::fixed);
    os.precision(1);
    os << "human " << elo << ": plays " << Position::uci(lines[idx].move) << " (candidate " << (idx + 1) << "/"
       << lines.size() << ", p=" << 100.0 * util[idx] / sum << "%, " << lines[idx].score << "cp; engine best "
       << Position::uci(lines[0].move) << " " << lines[0].score << "cp, depth " << lines[0].depth << ")";
    if (rejected) os << ", rejected " << rejected << " as blunders";
    note = os.str();
    return lines[idx];
}
