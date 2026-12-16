#include "uci.h"

#include <algorithm>
#include <cctype>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>

#include "search.h"
#include "tools.h"

namespace {

std::mutex outMutex;

void out(const std::string& s) {
    std::lock_guard<std::mutex> lock(outMutex);
    std::cout << s << std::endl;
}

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

int toInt(const std::string& s, int def) {
    try {
        return std::stoi(s);
    } catch (...) {
        return def;
    }
}

struct Engine {
    Position pos;
    Search search;
    std::thread worker;
    bool infiniteSearch = false;
    Mode userMode = Mode::Max;
    int targetElo = 1500;
    bool limitStrength = false;
    int uciElo = 1500;

    void waitSearch() {
        if (worker.joinable()) worker.join();
    }
    void stopSearch() {
        search.stop();
        waitSearch();
    }
    // Before changing state: let a finite search finish (scripts may pipe commands ahead),
    // but end an infinite/ponder search, which would otherwise never return.
    void finishSearch() {
        if (infiniteSearch) stopSearch();
        else waitSearch();
    }
    void applyMode() {
        Mode before = search.cfg.mode;
        search.cfg.mode = limitStrength ? Mode::Human : userMode;
        search.cfg.targetElo = limitStrength ? uciElo : targetElo;
        if (search.cfg.mode != before) search.clearHash();  // evaluations differ between personalities
    }
};

void printOptions() {
    out(std::string("id name ") + ENGINE_NAME);
    out(std::string("id author ") + ENGINE_AUTHOR);
    out("option name Hash type spin default 64 min 1 max 4096");
    out("option name Clear Hash type button");
    out("option name Threads type spin default 1 min 1 max 64");
    out("option name Ponder type check default false");
    out("option name MultiPV type spin default 1 min 1 max 10");
    out("option name Mode type combo default max var max var aggressive var human var solid var chaos var grinder");
    out("option name TargetElo type spin default 1500 min 400 max 2500");
    out("option name DynamicMood type check default false");
    out("option name NNUE type check default true");
    out("option name Contempt type spin default 10 min -200 max 200");
    out("option name Move Overhead type spin default 30 min 0 max 5000");
    out("option name Seed type spin default 0 min 0 max 2147483647");
    out("option name UCI_LimitStrength type check default false");
    out("option name UCI_Elo type spin default 1500 min 400 max 2500");
    out("uciok");
}

void setOption(Engine& e, std::istringstream& is) {
    std::string tok, name, value;
    int mode = 0;  // 1 = reading name, 2 = reading value
    while (is >> tok) {
        if (tok == "name") { mode = 1; continue; }
        if (tok == "value") { mode = 2; continue; }
        std::string& dst = mode == 1 ? name : value;
        if (mode) dst += (dst.empty() ? "" : " ") + tok;
    }
    const std::string n = lower(name);
    const std::string v = lower(value);
    EngineConfig& cfg = e.search.cfg;

    if (n == "hash") e.search.resizeHash(std::clamp(toInt(value, 64), 1, 4096));
    else if (n == "clear hash") e.search.newGame();
    else if (n == "multipv") cfg.multiPV = std::clamp(toInt(value, 1), 1, 10);
    else if (n == "mode") {
        Mode m;
        if (parseMode(value, m)) {
            e.userMode = m;
            e.applyMode();
        } else {
            out("info string unknown mode '" + value + "' (use max, aggressive, human, solid, chaos, grinder)");
        }
    } else if (n == "targetelo") {
        e.targetElo = std::clamp(toInt(value, 1500), 400, 2500);
        e.applyMode();
    } else if (n == "dynamicmood") cfg.dynamicMood = (v == "true");
    else if (n == "nnue") cfg.nnue = (v == "true");
    else if (n == "contempt") cfg.contempt = std::clamp(toInt(value, 10), -200, 200);
    else if (n == "move overhead") cfg.moveOverhead = std::clamp(toInt(value, 30), 0, 5000);
    else if (n == "seed") cfg.seed = uint64_t(std::max(0, toInt(value, 0)));
    else if (n == "uci_limitstrength") {
        e.limitStrength = (v == "true");
        e.applyMode();
    } else if (n == "uci_elo") {
        e.uciElo = std::clamp(toInt(value, 1500), 400, 2500);
        e.applyMode();
    } else if (n == "threads") {
        e.search.setThreads(std::clamp(toInt(value, 1), 1, 64));
    } else if (n == "ponder") {
        // Accepted for GUI compatibility (pondering is driven by "go ponder").
    } else {
        out("info string unknown option '" + name + "'");
    }
}

void setPosition(Engine& e, std::istringstream& is) {
    std::string token, fen;
    is >> token;
    if (token == "startpos") {
        fen = START_FEN;
        is >> token;
    } else if (token == "fen") {
        while (is >> token && token != "moves") fen += token + " ";
    } else {
        out("info string malformed position command");
        return;
    }
    Position p;
    if (!p.setFEN(fen)) {
        out("info string invalid FEN: " + fen);
        return;
    }
    if (token == "moves") {
        while (is >> token) {
            Move m = p.parseMove(token);
            if (m == MOVE_NONE) {
                out("info string illegal move ignored: " + token);
                break;
            }
            p.makeMove(m);
        }
    }
    e.pos = p;
}

void go(Engine& e, std::istringstream& is) {
    SearchLimits lim;
    std::string t;
    while (is >> t) {
        if (t == "wtime") is >> lim.time[WHITE];
        else if (t == "btime") is >> lim.time[BLACK];
        else if (t == "winc") is >> lim.inc[WHITE];
        else if (t == "binc") is >> lim.inc[BLACK];
        else if (t == "movestogo") is >> lim.movestogo;
        else if (t == "depth") is >> lim.depth;
        else if (t == "nodes") is >> lim.nodes;
        else if (t == "movetime") is >> lim.movetime;
        else if (t == "infinite") lim.infinite = true;
        else if (t == "ponder") lim.ponder = true;
        else if (t == "perft") {
            int d = 1;
            is >> d;
            perftDivide(e.pos, std::max(1, d));
            return;
        } else if (t == "searchmoves") {
            while (is >> t) {
                Move m = e.pos.parseMove(t);
                if (m != MOVE_NONE) lim.searchMoves.push_back(m);
            }
        }
    }
    e.finishSearch();
    e.search.stopFlag = false;
    e.infiniteSearch = lim.infinite || lim.ponder;
    Position copy = e.pos;
    e.worker = std::thread([&e, lim, copy]() mutable {
        SearchResult r = e.search.think(copy, lim);
        std::string s = "bestmove " + Position::uci(r.best);
        if (r.ponder != MOVE_NONE) s += " ponder " + Position::uci(r.ponder);
        out(s);
    });
}

} // namespace

void uciLoop() {
    Engine e;
    e.search.resizeHash(64);
    e.search.output = out;
    std::string line;
    while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        std::istringstream is(line);
        std::string cmd;
        is >> cmd;
        if (cmd == "uci") printOptions();
        else if (cmd == "isready") out("readyok");
        else if (cmd == "ucinewgame") {
            e.finishSearch();
            e.search.newGame();
            e.pos.setFEN(START_FEN);
        } else if (cmd == "position") {
            e.finishSearch();
            setPosition(e, is);
        } else if (cmd == "go") go(e, is);
        else if (cmd == "stop") e.stopSearch();
        else if (cmd == "ponderhit") {
            e.infiniteSearch = false;
            e.search.ponderhit();
        } else if (cmd == "setoption") {
            e.finishSearch();
            setOption(e, is);
        } else if (cmd == "quit") {
            e.stopSearch();
            return;
        } else if (cmd == "d") out(e.pos.pretty());
        else if (cmd == "eval") out(e.search.traceEval(e.pos, e.pos.sideToMove()));
        else if (cmd == "bench") {
            e.finishSearch();
            int d = 0;
            is >> d;
            runBench(d > 0 ? d : BENCH_DEPTH, BENCH_HASH_MB);
        } else if (cmd == "perft") {
            int d = 5;
            is >> d;
            e.finishSearch();
            perftDivide(e.pos, std::max(1, d));
        } else if (cmd == "help") {
            out("Commands: uci isready ucinewgame position go stop ponderhit setoption quit | extras: d eval bench [depth] perft <depth>");
        } else if (!cmd.empty()) {
            out("info string unknown command: " + cmd);
        }
    }
    // End of input: finish a finite search (useful for piped scripts), abort an infinite one.
    if (e.infiniteSearch) e.stopSearch();
    else e.waitSearch();
}
