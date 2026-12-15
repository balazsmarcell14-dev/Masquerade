// Texel tuner for Masquerade's base (max) evaluation weights.
//
// Reads quiet, result-labelled positions (EPD, e.g. Zurichess quiet-labeled.v7.epd), records for each one
// the coefficient of every tunable weight (eval.cpp built with MASQ_TRACE), finds the sigmoid constant K
// for the current weights, then fits the weights with Adam and writes src/eval_weights.h.
// Built separately from the engine by tuner/build.bat; see tuner/README.md.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <functional>
#include <iostream>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "bitboard.h"
#include "eval.h"
#include "eval_trace.h"
#include "movegen.h"
#include "position.h"

namespace {

// ------------------------------------------------------------------------------------------------
// A writable copy of every tunable weight, and one walk over all of them in a fixed order.
// ------------------------------------------------------------------------------------------------

struct Weights {
    Score material[6];
    int pstMg[6][64], pstEg[6][64];
    Score mobility[5][28];
    Score activity[5];
    Score doubled, isolatedOpposed, isolated, backward, connected[8], supported;
    Score passed[8];
    int passedKingThem, passedKingUs;
    Score passedFree, passedSafe;
    Score knightOutpost, bishopOutpost, badBishopPawn, bishopPair, rookOpen, rookSemiOpen, rookSeventh;
    Score threatByPawn, threatMinorOnMajor, threatRookOnQueen, threatHanging;
    int spaceWeight;
    Score centerControl;
    int kingCenterEg;
    int shelterNone, shelterNear, shelterMid, openFileNearKing, stormNear, stormMid;
    int kingAttackWeight[5], safeCheck[5], weakKingSquare;
    int tempo;
};

constexpr int MobCount[5] = {0, 9, 14, 15, 28};

Weights current() {
    using namespace EvalW;
    Weights w{};
    std::copy(std::begin(Material), std::end(Material), w.material);
    std::memcpy(w.pstMg, PstMg, sizeof w.pstMg);
    std::memcpy(w.pstEg, PstEg, sizeof w.pstEg);
    for (int p = 0; p < 5; ++p)
        for (int n = 0; n < 28; ++n) w.mobility[p][n] = Mobility[p][n];
    std::copy(std::begin(Activity), std::end(Activity), w.activity);
    w.doubled = Doubled; w.isolatedOpposed = IsolatedOpposed; w.isolated = Isolated; w.backward = Backward;
    std::copy(std::begin(Connected), std::end(Connected), w.connected);
    w.supported = Supported;
    std::copy(std::begin(Passed), std::end(Passed), w.passed);
    w.passedKingThem = PassedKingThem; w.passedKingUs = PassedKingUs;
    w.passedFree = PassedFree; w.passedSafe = PassedSafe;
    w.knightOutpost = KnightOutpost; w.bishopOutpost = BishopOutpost; w.badBishopPawn = BadBishopPawn;
    w.bishopPair = BishopPair; w.rookOpen = RookOpen; w.rookSemiOpen = RookSemiOpen; w.rookSeventh = RookSeventh;
    w.threatByPawn = ThreatByPawn; w.threatMinorOnMajor = ThreatMinorOnMajor;
    w.threatRookOnQueen = ThreatRookOnQueen; w.threatHanging = ThreatHanging;
    w.spaceWeight = SpaceWeight; w.centerControl = CenterControl; w.kingCenterEg = KingCenterEg;
    w.shelterNone = ShelterNone; w.shelterNear = ShelterNear; w.shelterMid = ShelterMid;
    w.openFileNearKing = OpenFileNearKing; w.stormNear = StormNear; w.stormMid = StormMid;
    std::copy(std::begin(KingAttackWeight), std::end(KingAttackWeight), w.kingAttackWeight);
    std::copy(std::begin(SafeCheck), std::end(SafeCheck), w.safeCheck);
    w.weakKingSquare = WeakKingSquare;
    w.tempo = Tempo;
    return w;
}

// Linear weights. The visitor gets each weight with its coefficient in trace t:
//   score(Score&, coef, range)   mg and eg share the coefficient
//   mg(int&, coef, range) / eg(int&, coef, range)
// range: an absolute bound in centipawns, or
//   DEFAULT   +-max(60, 50%), and the weight keeps its sign (styles scale these terms, so a flipped sign
//             would turn a style's preference around)
//   TABLE     like DEFAULT but may cross zero (piece-square and mobility tables)
//   RELATIVE  +-30% (material)
//   FIXED     not tuned (style levers that only duplicate the piece-square tables)
constexpr double DEFAULT = -1, RELATIVE = -2, TABLE = -3, FIXED = -4;

template <class V>
void walk(V& v, Weights& w, const EvalTrace& t) {
    for (int p = PAWN; p <= QUEEN; ++p) v.score(w.material[p], t.material[p], RELATIVE);
    for (int p = PAWN; p <= KING; ++p)
        for (int s = 0; s < 64; ++s) {
            if (p == PAWN && (s < 8 || s >= 56)) continue;
            v.mg(w.pstMg[p][s], t.pst[p][s], TABLE);
            v.eg(w.pstEg[p][s], t.pst[p][s], TABLE);
        }
    for (int p = KNIGHT; p <= QUEEN; ++p)
        for (int n = 0; n < MobCount[p]; ++n) v.score(w.mobility[p][n], t.mobility[p][n], TABLE);
    for (int p = KNIGHT; p <= QUEEN; ++p) v.score(w.activity[p], t.activity[p], FIXED);
    v.score(w.doubled, t.doubled, DEFAULT);
    v.score(w.isolatedOpposed, t.isolatedOpposed, DEFAULT);
    v.score(w.isolated, t.isolated, DEFAULT);
    v.score(w.backward, t.backward, DEFAULT);
    for (int r = 1; r <= 6; ++r) v.score(w.connected[r], t.connected[r], DEFAULT);
    v.score(w.supported, t.supported, DEFAULT);
    for (int r = 1; r <= 6; ++r) v.score(w.passed[r], t.passed[r], DEFAULT);
    v.eg(w.passedKingThem, t.passedKingThem, 10);
    v.eg(w.passedKingUs, t.passedKingUs, 10);
    v.score(w.passedFree, t.passedFree, 20);
    v.score(w.passedSafe, t.passedSafe, 20);
    v.score(w.knightOutpost, t.knightOutpost, DEFAULT);
    v.score(w.bishopOutpost, t.bishopOutpost, DEFAULT);
    v.score(w.badBishopPawn, t.badBishopPawn, 15);
    v.score(w.bishopPair, t.bishopPair, DEFAULT);
    v.score(w.rookOpen, t.rookOpen, DEFAULT);
    v.score(w.rookSemiOpen, t.rookSemiOpen, DEFAULT);
    v.score(w.rookSeventh, t.rookSeventh, DEFAULT);
    v.score(w.threatByPawn, t.threatByPawn, DEFAULT);
    v.score(w.threatMinorOnMajor, t.threatMinorOnMajor, DEFAULT);
    v.score(w.threatRookOnQueen, t.threatRookOnQueen, DEFAULT);
    v.score(w.threatHanging, t.threatHanging, DEFAULT);
    v.mg(w.spaceWeight, t.space, 16);
    v.score(w.centerControl, t.centerControl, 15);
    v.eg(w.kingCenterEg, t.kingCenter, FIXED);
    v.mg(w.shelterNone, t.shelterNone, DEFAULT);
    v.mg(w.shelterNear, t.shelterNear, DEFAULT);
    v.mg(w.shelterMid, t.shelterMid, DEFAULT);
    v.mg(w.openFileNearKing, t.openFileNearKing, DEFAULT);
    v.mg(w.stormNear, t.stormNear, DEFAULT);
    v.mg(w.stormMid, t.stormMid, DEFAULT);
}

// ------------------------------------------------------------------------------------------------
// Parameters and features
// ------------------------------------------------------------------------------------------------

struct Param {
    double init, value, lo, hi;
};
std::vector<Param> params;

struct Feature {
    int mg = -1, eg = -1;
};
std::vector<Feature> features;

// Non-linear and global parameters (indices into params).
int pAttack[5], pCheck[5], pWeak, pTempo;

int addParam(double init, double range) {
    double r = range >= 0 ? std::max(range, 1.0) : std::max(60.0, 0.5 * std::abs(init));
    if (range == RELATIVE) r = std::max(5.0, 0.3 * std::abs(init));
    if (range == FIXED) r = 0;
    double lo = init - r, hi = init + r;
    if (range != TABLE) {
        if (init > 0) lo = std::max(lo, 0.0);
        if (init < 0) hi = std::min(hi, 0.0);
    }
    params.push_back({init, init, lo, hi});
    return int(params.size()) - 1;
}

struct Registrar {
    void score(Score& s, float, double range) {
        Feature f;
        f.mg = addParam(s.mg, range);
        f.eg = addParam(s.eg, range);
        features.push_back(f);
    }
    void mg(int& x, float, double range) {
        Feature f;
        f.mg = addParam(x, range);
        features.push_back(f);
    }
    void eg(int& x, float, double range) {
        Feature f;
        f.eg = addParam(x, range);
        features.push_back(f);
    }
};

struct Collector {
    std::vector<float> coef;
    void score(Score&, float c, double) { coef.push_back(c); }
    void mg(int&, float c, double) { coef.push_back(c); }
    void eg(int&, float c, double) { coef.push_back(c); }
};

struct Writer {
    size_t i = 0;
    int get(size_t idx) const { return int(std::lround(params[idx].value)); }
    void score(Score& s, float, double) {
        s.mg = get(features[i].mg);
        s.eg = get(features[i].eg);
        ++i;
    }
    void mg(int& x, float, double) { x = get(features[i++].mg); }
    void eg(int& x, float, double) { x = get(features[i++].eg); }
};

void registerAll(Weights& w) {
    EvalTrace dummy{};
    Registrar r;
    walk(r, w, dummy);
    for (int p = KNIGHT; p <= QUEEN; ++p) pAttack[p] = addParam(w.kingAttackWeight[p], 12);
    for (int p = KNIGHT; p <= QUEEN; ++p) pCheck[p] = addParam(w.safeCheck[p], 16);
    pWeak = addParam(w.weakKingSquare, 4);
    pTempo = addParam(w.tempo, 15);
}

void writeBack(Weights& w) {
    EvalTrace dummy{};
    Writer wr;
    walk(wr, w, dummy);
    for (int p = KNIGHT; p <= QUEEN; ++p) w.kingAttackWeight[p] = wr.get(pAttack[p]);
    for (int p = KNIGHT; p <= QUEEN; ++p) w.safeCheck[p] = wr.get(pCheck[p]);
    w.weakKingSquare = wr.get(pWeak);
    w.tempo = wr.get(pTempo);
}

// ------------------------------------------------------------------------------------------------
// Training positions
// ------------------------------------------------------------------------------------------------

struct Entry {
    uint16_t feature;
    float coef;
};

struct Danger {
    float hits[5], checks[5], weak;
    uint8_t attackers;
    bool queen;
};

struct Sample {
    uint32_t first;
    uint16_t count;
    float result;           // 1 white win, 0.5 draw, 0 black win
    float engineEval;       // evaluate() from White's view, current weights
    float fm, feW, feB;     // mg factor; eg factor when White / Black leads in eg
    float fixedMg, fixedEg;
    float tempoCoef;
    Danger d[2];
};

struct Dataset {
    std::vector<Sample> samples;
    std::vector<Entry> entries;
};

constexpr int INF = 32000;

int qsearch(Position& pos, Evaluator& ev, int alpha, int beta, int ply) {
    const int stand = ev.evaluate(pos);
    if (stand >= beta || ply >= 16) return stand;
    alpha = std::max(alpha, stand);
    MoveList ml;
    generate<GEN_CAPTURES>(pos, ml);
    for (int i = 0; i < ml.size; ++i) {
        const Move m = ml.moves[i];
        if (!pos.legal(m) || pos.see(m) < 0) continue;
        pos.makeMove(m);
        const int s = -qsearch(pos, ev, -beta, -alpha, ply + 1);
        pos.unmakeMove(m);
        if (s >= beta) return s;
        alpha = std::max(alpha, s);
    }
    return alpha;
}

struct Counts {
    long long read = 0, bad = 0, check = 0, noMoves = 0, notQuiet = 0, decided = 0, kept = 0;
    void add(const Counts& o) {
        read += o.read; bad += o.bad; check += o.check; noMoves += o.noMoves;
        notQuiet += o.notQuiet; decided += o.decided; kept += o.kept;
    }
};

bool parseLine(const std::string& line, std::string& fen, float& result) {
    std::istringstream ss(line);
    std::string f[4];
    for (auto& x : f)
        if (!(ss >> x)) return false;
    fen = f[0] + " " + f[1] + " " + f[2] + " " + f[3] + " 0 1";
    if (line.find("\"1-0\"") != std::string::npos) result = 1.0f;
    else if (line.find("\"0-1\"") != std::string::npos) result = 0.0f;
    else if (line.find("\"1/2-1/2\"") != std::string::npos) result = 0.5f;
    else return false;
    return true;
}

void traceRange(const std::vector<std::string>& lines, size_t from, size_t to, Weights& w, Dataset& out,
                Counts& cnt) {
    Position pos;
    Evaluator ev;
    std::string fen;
    for (size_t i = from; i < to; ++i) {
        float result;
        cnt.read++;
        if (!parseLine(lines[i], fen, result) || !pos.setFEN(fen)) { cnt.bad++; continue; }
        if (pos.inCheck()) { cnt.check++; continue; }
        if (!pos.hasLegalMove()) { cnt.noMoves++; continue; }
        const int stat = ev.evaluate(pos);
        if (qsearch(pos, ev, -INF, INF, 0) != stat) { cnt.notQuiet++; continue; }
        if (std::abs(stat) > 2000) { cnt.decided++; continue; }

        EvalTrace t{};
        gTrace = &t;
        const int v = ev.evaluate(pos);
        gTrace = nullptr;

        Collector col;
        walk(col, w, t);
        Sample s{};
        s.first = uint32_t(out.entries.size());
        for (size_t k = 0; k < col.coef.size(); ++k)
            if (col.coef[k] != 0.0f) out.entries.push_back({uint16_t(k), col.coef[k]});
        s.count = uint16_t(out.entries.size() - s.first);
        s.result = result;
        s.engineEval = float(pos.sideToMove() == WHITE ? v : -v);
        s.fm = t.fade * t.phase / 24.0f;
        s.feW = t.fade * (24 - t.phase) / 24.0f * t.scaleWhiteStrong / 64.0f;
        s.feB = t.fade * (24 - t.phase) / 24.0f * t.scaleBlackStrong / 64.0f;
        s.fixedMg = t.fixedMg;
        s.fixedEg = t.fixedEg;
        s.tempoCoef = t.fade * t.stmSign;
        for (int c = 0; c < 2; ++c) {
            for (int p = 0; p < 5; ++p) {
                s.d[c].hits[p] = t.danger[c].hits[p];
                s.d[c].checks[p] = t.danger[c].checks[p];
            }
            s.d[c].weak = t.danger[c].weak;
            s.d[c].attackers = uint8_t(std::min(t.danger[c].attackers, 255));
            s.d[c].queen = t.danger[c].enemyQueen;
        }
        out.samples.push_back(s);
        cnt.kept++;
    }
}

// Shifts a dataset's entry offsets when concatenating per-thread parts.
void append(Dataset& dst, Dataset& src) {
    const uint32_t base = uint32_t(dst.entries.size());
    for (auto& s : src.samples) s.first += base;
    dst.entries.insert(dst.entries.end(), src.entries.begin(), src.entries.end());
    dst.samples.insert(dst.samples.end(), src.samples.begin(), src.samples.end());
    src = Dataset{};
}

// ------------------------------------------------------------------------------------------------
// Model: evaluation from the parameters, its gradient, and the loss
// ------------------------------------------------------------------------------------------------

double K = 1.0;
const double LN10 = std::log(10.0);

double sigmoid(double e) { return 1.0 / (1.0 + std::pow(10.0, -K * e / 400.0)); }

struct DangerEval {
    double units;
    bool active;  // gated in and below the cap, so it has a gradient
    double d;
};

inline DangerEval danger(const Danger& d, const double* w) {
    double units = d.weak * w[pWeak];
    for (int p = KNIGHT; p <= QUEEN; ++p) units += d.hits[p] * w[pAttack[p]] + d.checks[p] * w[pCheck[p]];
    DangerEval r{units, false, 0.0};
    if (d.attackers >= 2 || (d.attackers >= 1 && d.queen && units >= 32)) {
        const double raw = units * units / 96.0;
        r.d = std::min(500.0, raw);
        r.active = raw < 500.0;
        if (!d.queen) r.d *= 0.5;
    }
    return r;
}

// White-view score. Fills the pieces needed for the gradient.
inline double model(const Sample& s, const Entry* e, const double* w, double& fe, DangerEval de[2]) {
    double mg = s.fixedMg, eg = s.fixedEg;
    for (int i = 0; i < s.count; ++i) {
        const Feature& f = features[e[i].feature];
        if (f.mg >= 0) mg += e[i].coef * w[f.mg];
        if (f.eg >= 0) eg += e[i].coef * w[f.eg];
    }
    for (int c = 0; c < 2; ++c) {
        de[c] = danger(s.d[c], w);
        const double sg = c == WHITE ? 1.0 : -1.0;  // a white king in danger is bad for White
        mg -= sg * de[c].d;
        eg -= sg * de[c].d / 4.0;
    }
    fe = eg >= 0 ? s.feW : s.feB;
    return s.fm * mg + fe * eg + s.tempoCoef * w[pTempo];
}

struct Range {
    size_t from, to;
};

// Mean squared error over the samples, optionally adding the gradient (already divided by n) to grad.
double lossAndGrad(const Dataset& ds, Range r, const std::vector<double>& wv, std::vector<double>* grad,
                   int threads) {
    const double* w = wv.data();
    const size_t n = r.to - r.from;
    std::vector<double> part(threads, 0.0);
    std::vector<std::vector<double>> g(grad ? threads : 0, std::vector<double>(params.size(), 0.0));
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; ++t)
        pool.emplace_back([&, t] {
            const size_t a = r.from + n * t / threads, b = r.from + n * (t + 1) / threads;
            double sum = 0;
            double* gt = grad ? g[t].data() : nullptr;
            for (size_t i = a; i < b; ++i) {
                const Sample& s = ds.samples[i];
                const Entry* e = ds.entries.data() + s.first;
                double fe;
                DangerEval de[2];
                const double E = model(s, e, w, fe, de);
                const double p = sigmoid(E);
                const double err = s.result - p;
                sum += err * err;
                if (!gt) continue;
                const double dE = -2.0 * err * p * (1.0 - p) * K * LN10 / 400.0;
                for (int k = 0; k < s.count; ++k) {
                    const Feature& f = features[e[k].feature];
                    if (f.mg >= 0) gt[f.mg] += dE * e[k].coef * s.fm;
                    if (f.eg >= 0) gt[f.eg] += dE * e[k].coef * fe;
                }
                for (int c = 0; c < 2; ++c) {
                    if (!de[c].active) continue;
                    const Danger& d = s.d[c];
                    const double sg = c == WHITE ? 1.0 : -1.0;
                    const double dd = 2.0 * de[c].units / 96.0 * (d.queen ? 1.0 : 0.5);
                    const double du = dE * -sg * (s.fm + fe / 4.0) * dd;
                    gt[pWeak] += du * d.weak;
                    for (int p = KNIGHT; p <= QUEEN; ++p) {
                        gt[pAttack[p]] += du * d.hits[p];
                        gt[pCheck[p]] += du * d.checks[p];
                    }
                }
                gt[pTempo] += dE * s.tempoCoef;
            }
            part[t] = sum;
        });
    for (auto& th : pool) th.join();
    double sum = 0;
    for (double x : part) sum += x;
    if (grad) {
        grad->assign(params.size(), 0.0);
        for (auto& gt : g)
            for (size_t k = 0; k < params.size(); ++k) (*grad)[k] += gt[k] / double(n);
    }
    return sum / double(n);
}

double engineMse(const Dataset& ds, Range r, double k) {
    double sum = 0;
    for (size_t i = r.from; i < r.to; ++i) {
        const Sample& s = ds.samples[i];
        const double p = 1.0 / (1.0 + std::pow(10.0, -k * s.engineEval / 400.0));
        sum += (s.result - p) * (s.result - p);
    }
    return sum / double(r.to - r.from);
}

// ------------------------------------------------------------------------------------------------
// Output
// ------------------------------------------------------------------------------------------------

std::string sc(Score s) { return "S(" + std::to_string(s.mg) + ", " + std::to_string(s.eg) + ")"; }

template <class T>
std::string list(const T* a, int n, std::string (*f)(T)) {
    std::string out;
    for (int i = 0; i < n; ++i) out += (i ? ", " : "") + f(a[i]);
    return out;
}
std::string num(int x) { return std::to_string(x); }

void writeHeader(const Weights& w, const std::string& path, const std::string& note) {
    static const char* names[6] = {"Pawn", "Knight", "Bishop", "Rook", "Queen", "King"};
    std::ostringstream o;
    auto pst = [&](const char* nm, const int t[6][64]) {
        o << "constexpr int " << nm << "[6][64] = {\n";
        for (int p = 0; p < 6; ++p) {
            o << "    { // " << names[p] << "\n";
            for (int r = 0; r < 8; ++r) {
                o << "     ";
                for (int f = 0; f < 8; ++f) {
                    char buf[16];
                    std::snprintf(buf, sizeof buf, "%4d", t[p][r * 8 + f]);
                    o << buf << (r * 8 + f < 63 ? "," : "") << (f < 7 ? " " : "");
                }
                o << "\n";
            }
            o << "    }" << (p < 5 ? "," : "") << "\n";
        }
        o << "};\n";
    };
    o << "// Evaluation weights for Masquerade's base (max) evaluation.\n"
         "// Written by the Texel tuner (tuner/texel.cpp); the styles scale these by percentages (EvalParams),\n"
         "// so they are not tuned separately. Values are centipawns; S(mg, eg) is a middlegame/endgame pair.\n";
    if (!note.empty()) o << "// " << note << "\n";
    o << "#pragma once\n\n"
         "struct Score {\n"
         "    int mg = 0, eg = 0;\n"
         "    constexpr Score() = default;\n"
         "    constexpr Score(int m, int e) : mg(m), eg(e) {}\n"
         "    constexpr Score operator+(Score o) const { return {mg + o.mg, eg + o.eg}; }\n"
         "    constexpr Score operator-(Score o) const { return {mg - o.mg, eg - o.eg}; }\n"
         "    constexpr Score operator*(int k) const { return {mg * k, eg * k}; }\n"
         "    constexpr Score operator/(int k) const { return {mg / k, eg / k}; }\n"
         "    Score& operator+=(Score o) { mg += o.mg; eg += o.eg; return *this; }\n"
         "    Score& operator-=(Score o) { mg -= o.mg; eg -= o.eg; return *this; }\n"
         "    Score scaled(int pct) const { return {mg * pct / 100, eg * pct / 100}; }\n"
         "};\n"
         "constexpr Score S(int m, int e) { return Score(m, e); }\n\n"
         "namespace EvalW {\n\n";
    o << "constexpr Score Material[6] = {" << list(w.material, 6, sc) << "};\n\n";
    o << "// Piece-square tables, index 0 = a8 (White's view; flipped for White at lookup).\n";
    pst("PstMg", w.pstMg);
    o << "\n";
    pst("PstEg", w.pstEg);
    o << "\n// Indexed by the number of safe squares a piece attacks.\n"
         "constexpr Score Mobility[5][28] = {\n    {},\n";
    for (int p = 1; p <= 4; ++p) {
        o << "    { // " << names[p] << ": 0.." << MobCount[p] - 1 << " safe squares\n";
        for (int i = 0; i < MobCount[p]; i += 7) {
            o << "        ";
            for (int n = i; n < std::min(i + 7, MobCount[p]); ++n)
                o << sc(w.mobility[p][n]) << (n + 1 < MobCount[p] ? "," : "") << (n + 1 < std::min(i + 7, MobCount[p]) ? " " : "");
            o << "\n";
        }
        o << "    }" << (p < 4 ? "," : "") << "\n";
    }
    o << "};\n\n";
    o << "// Pieces on the opponent's half of the board.\n"
      << "constexpr Score Activity[5] = {" << list(w.activity, 5, sc) << "};\n\n";
    o << "// Pawn structure.\n"
      << "constexpr Score Doubled = " << sc(w.doubled) << ";\n"
      << "constexpr Score IsolatedOpposed = " << sc(w.isolatedOpposed) << ";\n"
      << "constexpr Score Isolated = " << sc(w.isolated) << ";\n"
      << "constexpr Score Backward = " << sc(w.backward) << ";\n"
      << "constexpr Score Connected[8] = {" << list(w.connected, 8, sc) << "};  // x1.5 for a phalanx\n"
      << "constexpr Score Supported = " << sc(w.supported) << ";  // per defending pawn\n\n";
    o << "// Passed pawns, by relative rank.\n"
      << "constexpr Score Passed[8] = {" << list(w.passed, 8, sc) << "};\n"
      << "constexpr int PassedKingThem = " << w.passedKingThem
      << ";  // eg, per square of enemy king distance to the stop square, x(rank - 2)\n"
      << "constexpr int PassedKingUs = " << w.passedKingUs << ";    // eg, per square of own king distance, x(rank - 2)\n"
      << "constexpr Score PassedFree = " << sc(w.passedFree)
      << ";  // path to promotion not attacked or blocked, x(rank - 2)\n"
      << "constexpr Score PassedSafe = " << sc(w.passedSafe) << ";   // stop square not attacked, x(rank - 2)\n\n";
    o << "// Pieces.\n"
      << "constexpr Score KnightOutpost = " << sc(w.knightOutpost) << ";\n"
      << "constexpr Score BishopOutpost = " << sc(w.bishopOutpost) << ";\n"
      << "constexpr Score BadBishopPawn = " << sc(w.badBishopPawn) << ";  // per own pawn on the bishop's colour\n"
      << "constexpr Score BishopPair = " << sc(w.bishopPair) << ";\n"
      << "constexpr Score RookOpen = " << sc(w.rookOpen) << ";\n"
      << "constexpr Score RookSemiOpen = " << sc(w.rookSemiOpen) << ";\n"
      << "constexpr Score RookSeventh = " << sc(w.rookSeventh) << ";\n\n";
    o << "// Threats.\n"
      << "constexpr Score ThreatByPawn = " << sc(w.threatByPawn) << ";\n"
      << "constexpr Score ThreatMinorOnMajor = " << sc(w.threatMinorOnMajor) << ";\n"
      << "constexpr Score ThreatRookOnQueen = " << sc(w.threatRookOnQueen) << ";\n"
      << "constexpr Score ThreatHanging = " << sc(w.threatHanging) << ";\n\n";
    o << "// Space (mg, x bonus x pieces / 128) and centre control.\n"
      << "constexpr int SpaceWeight = " << w.spaceWeight << ";\n"
      << "constexpr Score CenterControl = " << sc(w.centerControl) << ";\n\n";
    o << "// King.\n"
      << "constexpr int KingCenterEg = " << w.kingCenterEg << ";  // per step towards the centre in the endgame\n"
      << "constexpr int ShelterNone = " << w.shelterNone << ", ShelterNear = " << w.shelterNear
      << ", ShelterMid = " << w.shelterMid << ", OpenFileNearKing = " << w.openFileNearKing << ";\n"
      << "constexpr int StormNear = " << w.stormNear << ", StormMid = " << w.stormMid << ";\n"
      << "// King danger in quarter units: danger = min(500, units^2 / 96), halved without an enemy queen.\n"
      << "constexpr int KingAttackWeight[5] = {" << list(w.kingAttackWeight, 5, num)
      << "};  // per attacked king-zone square\n"
      << "constexpr int SafeCheck[5] = {" << list(w.safeCheck, 5, num) << "};\n"
      << "constexpr int WeakKingSquare = " << w.weakKingSquare << ";\n\n";
    o << "constexpr int Tempo = " << w.tempo << ";\n\n} // namespace EvalW\n";
    std::ofstream f(path, std::ios::binary);
    f << o.str();
}

// ------------------------------------------------------------------------------------------------

double secondsSince(std::chrono::steady_clock::time_point t0) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
}

void usage() {
    std::cout << "texel <positions.epd> [options]\n"
                 "  --threads N    worker threads (default: all)\n"
                 "  --limit N      use only the first N positions of the file\n"
                 "  --epochs N     Adam epochs (default 3000)\n"
                 "  --lr X         starting learning rate in centipawns (default 2.0)\n"
                 "  --lambda X     L2 pull towards the starting weights (default 1e-7)\n"
                 "  --holdout X    fraction kept for validation (default 0.1)\n"
                 "  --k X          use this sigmoid constant instead of fitting it\n"
                 "  --out FILE     header to write (default: no file, report only)\n"
                 "  --check        report K and the loss of the current weights, do not tune\n"
                 "  --free-scale   do not rescale the result back to the old eval scale\n";
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        usage();
        return 1;
    }
    BB::init();
    Zobrist::init();

    std::string epd = argv[1], out;
    int threads = std::max(1u, std::thread::hardware_concurrency()), epochs = 3000;
    long long limit = 0;
    double lr = 2.0, lambda = 1e-7, holdout = 0.1, fixedK = 0;
    bool check = false, keepScale = true;
    for (int i = 2; i < argc; ++i) {
        std::string a = argv[i];
        auto next = [&]() -> std::string {
            if (i + 1 >= argc) { std::cerr << "missing value for " << a << "\n"; std::exit(1); }
            return argv[++i];
        };
        if (a == "--threads") threads = std::stoi(next());
        else if (a == "--limit") limit = std::stoll(next());
        else if (a == "--epochs") epochs = std::stoi(next());
        else if (a == "--lr") lr = std::stod(next());
        else if (a == "--lambda") lambda = std::stod(next());
        else if (a == "--holdout") holdout = std::stod(next());
        else if (a == "--k") fixedK = std::stod(next());
        else if (a == "--out") out = next();
        else if (a == "--check") check = true;
        else if (a == "--free-scale") keepScale = false;
        else { usage(); return 1; }
    }

    // ---- Load ----
    const auto t0 = std::chrono::steady_clock::now();
    std::vector<std::string> lines;
    {
        std::ifstream f(epd);
        if (!f) { std::cerr << "cannot open " << epd << "\n"; return 1; }
        for (std::string l; std::getline(f, l);) {
            if (!l.empty()) lines.push_back(l);
            if (limit && (long long)lines.size() >= limit) break;
        }
    }
    // Shuffle with a fixed seed so the validation split is the same on every run.
    std::mt19937_64 rng(12345);
    std::shuffle(lines.begin(), lines.end(), rng);

    Weights w = current();
    registerAll(w);
    std::printf("Parameters: %zu (%zu features)\n", params.size(), features.size());

    Dataset ds;
    Counts total;
    {
        std::vector<Dataset> parts(threads);
        std::vector<Counts> counts(threads);
        std::vector<std::thread> pool;
        for (int t = 0; t < threads; ++t)
            pool.emplace_back([&, t] {
                traceRange(lines, lines.size() * t / threads, lines.size() * (t + 1) / threads, w, parts[t], counts[t]);
            });
        for (auto& th : pool) th.join();
        for (int t = 0; t < threads; ++t) {
            append(ds, parts[t]);
            total.add(counts[t]);
        }
    }
    lines.clear();
    lines.shrink_to_fit();
    std::printf("Positions: %lld read, %lld kept. Dropped: %lld unreadable, %lld in check, %lld no legal move, "
                "%lld not quiet (a capture changes the score), %lld |eval| > 2000.  (%.1f s)\n",
                total.read, total.kept, total.bad, total.check, total.noMoves, total.notQuiet, total.decided,
                secondsSince(t0));
    std::printf("Trace entries: %zu (%.1f per position, %.0f MB)\n", ds.entries.size(),
                double(ds.entries.size()) / ds.samples.size(),
                (ds.entries.size() * sizeof(Entry) + ds.samples.size() * sizeof(Sample)) / 1048576.0);

    const size_t nVal = size_t(ds.samples.size() * holdout);
    const Range train{0, ds.samples.size() - nVal}, val{ds.samples.size() - nVal, ds.samples.size()};

    // ---- Check that the traced model reproduces evaluate() ----
    std::vector<double> wv(params.size());
    for (size_t i = 0; i < params.size(); ++i) wv[i] = params[i].value;
    {
        double sumAbs = 0, maxAbs = 0;
        size_t over5 = 0;
        for (const Sample& s : ds.samples) {
            double fe;
            DangerEval de[2];
            const double m = model(s, ds.entries.data() + s.first, wv.data(), fe, de);
            const double d = std::abs(m - s.engineEval);
            sumAbs += d;
            maxAbs = std::max(maxAbs, d);
            over5 += d > 5;
        }
        std::printf("Model vs evaluate(): mean |diff| %.2f cp, max %.1f cp, %zu positions over 5 cp\n",
                    sumAbs / ds.samples.size(), maxAbs, over5);
    }

    // ---- K ----
    if (fixedK > 0) {
        K = fixedK;
    } else {
        double lo = 0.2, hi = 3.0;
        for (int it = 0; it < 60; ++it) {
            const double a = lo + (hi - lo) / 3, b = hi - (hi - lo) / 3;
            if (engineMse(ds, train, a) < engineMse(ds, train, b)) hi = b;
            else lo = a;
        }
        K = (lo + hi) / 2;
    }
    std::printf("K = %.5f   current weights: train MSE %.6f, validation MSE %.6f (evaluate())\n", K,
                engineMse(ds, train, K), engineMse(ds, val, K));
    const double startTrain = lossAndGrad(ds, train, wv, nullptr, threads);
    const double startVal = lossAndGrad(ds, val, wv, nullptr, threads);
    std::printf("Model at start: train %.6f, validation %.6f\n", startTrain, startVal);
    if (check) return 0;

    // ---- Adam ----
    std::vector<double> m(params.size(), 0.0), v(params.size(), 0.0), g, best = wv;
    double bestVal = startVal;
    int bestEpoch = 0;
    const double b1 = 0.9, b2 = 0.999, eps = 1e-8;
    const auto tTune = std::chrono::steady_clock::now();
    for (int ep = 1; ep <= epochs; ++ep) {
        const double rate = lr * (0.05 + 0.95 * 0.5 * (1 + std::cos(3.141592653589793 * (ep - 1) / epochs)));
        const double trainLoss = lossAndGrad(ds, train, wv, &g, threads);
        for (size_t i = 0; i < params.size(); ++i) {
            const double gi = g[i] + 2.0 * lambda * (wv[i] - params[i].init);
            m[i] = b1 * m[i] + (1 - b1) * gi;
            v[i] = b2 * v[i] + (1 - b2) * gi * gi;
            const double mh = m[i] / (1 - std::pow(b1, ep)), vh = v[i] / (1 - std::pow(b2, ep));
            wv[i] = std::clamp(wv[i] - rate * mh / (std::sqrt(vh) + eps), params[i].lo, params[i].hi);
        }
        if (ep % 100 == 0 || ep == epochs) {
            const double valLoss = lossAndGrad(ds, val, wv, nullptr, threads);
            if (valLoss < bestVal) {
                bestVal = valLoss;
                best = wv;
                bestEpoch = ep;
            }
            std::printf("epoch %5d  lr %.3f  train %.6f  validation %.6f  (%.0f s)\n", ep, rate, trainLoss, valLoss,
                        secondsSince(tTune));
            std::fflush(stdout);
        }
    }

    // ---- Keep the evaluation's scale ----
    // A better fit tends to grow every weight together (the same as a larger K). The search's margins are in
    // centipawns, so divide that growth back out: afterwards new evals regress on old ones with slope 1.
    auto slopeOf = [&](const std::vector<double>& x) {
        double sxx = 0, sxy = 0;
        for (size_t i = train.from; i < train.to; ++i) {
            const Sample& s = ds.samples[i];
            double fe;
            DangerEval de[2];
            const double b = model(s, ds.entries.data() + s.first, x.data(), fe, de);
            sxx += double(s.engineEval) * s.engineEval;
            sxy += double(s.engineEval) * b;
        }
        return sxy / sxx;
    };
    const double rawSlope = slopeOf(best);
    if (keepScale) {
        for (int it = 0; it < 4; ++it) {
            const double s = slopeOf(best);
            for (size_t i = 0; i < params.size(); ++i) {
                const bool unitWeight = int(i) == pWeak || std::find(std::begin(pAttack) + 1, std::end(pAttack), int(i)) !=
                                        std::end(pAttack) || std::find(std::begin(pCheck) + 1, std::end(pCheck), int(i)) !=
                                        std::end(pCheck);
                best[i] /= unitWeight ? std::sqrt(s) : s;  // danger grows with units squared
            }
        }
        const double startK = K;
        double lo = 0.2, hi = 4.0;
        for (int it = 0; it < 40; ++it) {
            const double a = lo + (hi - lo) / 3, b = hi - (hi - lo) / 3;
            K = a;
            const double la = lossAndGrad(ds, train, best, nullptr, threads);
            K = b;
            const double lb = lossAndGrad(ds, train, best, nullptr, threads);
            if (la < lb) hi = b;
            else lo = a;
        }
        K = (lo + hi) / 2;
        std::printf("Rescaled by 1/%.4f to keep the eval scale; best K for the rescaled weights %.5f (was %.5f)\n",
                    rawSlope, K, startK);
    }

    // ---- Round, report, write ----
    for (size_t i = 0; i < params.size(); ++i) params[i].value = best[i];
    std::vector<double> rounded(params.size());
    for (size_t i = 0; i < params.size(); ++i) rounded[i] = std::round(best[i]);
    const double endTrain = lossAndGrad(ds, train, rounded, nullptr, threads);
    const double endVal = lossAndGrad(ds, val, rounded, nullptr, threads);
    std::printf("Best epoch %d. Rounded weights: train %.6f (was %.6f), validation %.6f (was %.6f)\n", bestEpoch,
                endTrain, startTrain, endVal, startVal);

    // Did the overall scale of the evaluation move? (Search margins are in centipawns.)
    {
        double sxx = 0, sxy = 0, sumOld = 0, sumNew = 0;
        size_t atBound = 0;
        for (size_t i = val.from; i < val.to; ++i) {
            const Sample& s = ds.samples[i];
            double fe;
            DangerEval de[2];
            const double b = model(s, ds.entries.data() + s.first, rounded.data(), fe, de);
            const double o = s.engineEval;
            sxx += o * o;
            sxy += o * b;
            sumOld += std::abs(o);
            sumNew += std::abs(b);
        }
        for (size_t i = 0; i < params.size(); ++i)
            if (params[i].lo < params[i].hi && (best[i] <= params[i].lo + 1e-9 || best[i] >= params[i].hi - 1e-9)) atBound++;
        std::printf("Eval scale: mean |eval| %.1f -> %.1f cp, slope new-on-old %.3f. Parameters at a bound: %zu\n",
                    sumOld / nVal, sumNew / nVal, sxy / sxx, atBound);
    }

    writeBack(w);
    std::printf("Material mg: P %d N %d B %d R %d Q %d   eg: P %d N %d B %d R %d Q %d   tempo %d\n", w.material[0].mg,
                w.material[1].mg, w.material[2].mg, w.material[3].mg, w.material[4].mg, w.material[0].eg,
                w.material[1].eg, w.material[2].eg, w.material[3].eg, w.material[4].eg, w.tempo);
    if (!out.empty()) {
        char note[256];
        std::snprintf(note, sizeof note,
                      "Tuned on %zu quiet positions, K = %.4f, validation MSE %.6f -> %.6f, scale kept (raw fit x%.3f).",
                      train.to, K, startVal, endVal, rawSlope);
        writeHeader(w, out, note);
        std::printf("Wrote %s\n", out.c_str());
    }
    return 0;
}
