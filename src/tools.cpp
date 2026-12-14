#include "tools.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <ctime>
#include <fstream>
#include <iostream>
#include <sstream>
#include <stdexcept>

#include "search.h"

namespace {

std::string lower(std::string s) {
    for (char& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool isNumber(const std::string& s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return std::isdigit(static_cast<unsigned char>(c)); });
}

std::string pawnsStr(int cp) {
    char buf[32];
    std::snprintf(buf, sizeof buf, "%+.2f", cp / 100.0);
    return buf;
}

// Evaluation from White's point of view, PGN-comment style: "+0.35" or "#5" / "#-3".
std::string evalStr(int whiteScore) {
    if (std::abs(whiteScore) >= VALUE_MATE_IN_MAX) {
        int n = whiteScore > 0 ? (VALUE_MATE - whiteScore + 1) / 2 : -(VALUE_MATE + whiteScore + 1) / 2;
        return "#" + std::to_string(n);
    }
    return pawnsStr(whiteScore);
}

std::string today() {
    std::time_t t = std::time(nullptr);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char buf[16];
    std::strftime(buf, sizeof buf, "%Y.%m.%d", &tm);
    return buf;
}

const char* BenchFens[] = {
    "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
    "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
    "r1bqkb1r/pppp1ppp/2n2n2/4p3/2B1P3/5N2/PPPP1PPP/RNBQK2R w KQkq - 4 4",
    "rnbqkb1r/pp2pppp/3p1n2/8/3NP3/2N5/PPP2PPP/R1BQKB1R b KQkq - 2 5",
    "r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10",
    "r1bq1rk1/pp2bppp/2n1pn2/3p4/2PP4/2N1PN2/PP1BBPPP/R2QK2R w KQ - 4 9",
    "2r2rk1/pb1nqppp/1p2pn2/2pp4/2PP4/1PN1PN2/PB2QPPP/2RR2K1 w - - 0 14",
    "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1",
    "6k1/5ppp/8/8/8/8/5PPP/3R2K1 w - - 0 1",
    "8/8/4k3/3p4/3P4/4K3/8/8 w - - 0 1",
    "r1b1k2r/ppppnppp/2n2q2/2b5/3NP3/2P1B3/PP3PPP/RN1QKB1R w KQkq - 1 7",
    "3r1rk1/p4ppp/1pq1pn2/2p5/2P5/1P1Q1NP1/P3PPKP/3R1R2 w - - 0 18",
    "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1",  // in check, promotions
    "2rr3k/pp3pp1/1nnqbN1p/3pN3/2pP4/2P3Q1/PPB4P/R4RK1 w - - 0 1",        // mating attack
    "r1b2rk1/ppbn1ppp/4p3/1QP4q/3P4/N4N2/5PPP/R1B2RK1 w - - 0 1",         // loose pieces
    "8/5pk1/6p1/8/2Q5/6P1/5PK1/3q4 w - - 0 1",                            // queen ending
    "8/5k2/3b2p1/5p1p/5P1P/2N2KP1/8/8 w - - 0 40",                        // knight v bishop
    "8/8/1p1k4/p1r5/P1P5/1K2R3/8/8 w - - 0 50",                           // rook ending
};

// Replays the returned line on a copy of the position; false if any move is illegal.
bool legalLine(Position pos, Move best, const std::vector<Move>& pv) {
    auto play = [&](Move m) {
        MoveList ml;
        generateLegal(pos, ml);
        for (int i = 0; i < ml.size; ++i)
            if (ml.moves[i] == m) {
                pos.makeMove(m);
                return true;
            }
        return false;
    };
    if (pv.empty() || pv[0] != best) return play(best);
    for (Move m : pv)
        if (!play(m)) return false;
    return true;
}

struct BookLine {
    const char* name;
    const char* moves;
};

const BookLine Book[] = {
    {"Ruy Lopez", "e2e4 e7e5 g1f3 b8c6 f1b5"},
    {"Sicilian Defence", "e2e4 c7c5 g1f3 d7d6 d2d4 c5d4 f3d4 g8f6 b1c3"},
    {"Queen's Gambit Declined", "d2d4 d7d5 c2c4 e7e6"},
    {"King's Gambit", "e2e4 e7e5 f2f4"},
    {"French Defence", "e2e4 e7e6 d2d4 d7d5"},
    {"King's Indian Defence", "d2d4 g8f6 c2c4 g7g6 b1c3 f8g7"},
    {"Italian Game", "e2e4 e7e5 g1f3 b8c6 f1c4"},
    {"Caro-Kann Defence", "e2e4 c7c6 d2d4 d7d5"},
    {"English Opening", "c2c4 e7e5 b1c3 g8f6"},
    {"Queen's Gambit Accepted", "d2d4 d7d5 c2c4 d5c4"},
    {"Scandinavian Defence", "e2e4 d7d5 e4d5 d8d5"},
    {"London System", "d2d4 d7d5 c1f4 g8f6 e2e3"},
};

struct Player {
    Mode mode = Mode::Max;
    int elo = 1500;
    std::string label;
};

bool parsePlayer(const std::vector<std::string>& a, size_t& i, Player& p) {
    if (i >= a.size()) return false;
    std::string tok = a[i], modeStr = tok;
    int elo = 1500;
    const size_t colon = tok.find(':');
    if (colon != std::string::npos) {
        modeStr = tok.substr(0, colon);
        if (!isNumber(tok.substr(colon + 1))) return false;
        elo = std::stoi(tok.substr(colon + 1));
    }
    Mode m;
    if (!parseMode(modeStr, m)) return false;
    ++i;
    if (m == Mode::Human && colon == std::string::npos && i < a.size() && isNumber(a[i])) elo = std::stoi(a[i++]);
    p.mode = m;
    p.elo = std::clamp(elo, 400, 2500);
    p.label = modeName(m) + (m == Mode::Human ? " " + std::to_string(p.elo) : "");
    return true;
}

void matchUsage() {
    std::cout <<
        "Usage: match <playerA> [vs] <playerB> [options]\n"
        "  player : max | aggressive | solid | chaos | grinder | human <elo> | human:<elo>\n"
        "  options: games <n>          number of games (colours alternate, openings rotate)\n"
        "           movetime <ms>      fixed time per move (default 300)\n"
        "           depth <d>          fixed depth per move\n"
        "           nodes <n>          fixed nodes per move\n"
        "           tc <sec>+<inc>     clock per side, e.g. tc 60+0.5\n"
        "           hash <mb>          hash per engine (default 16)\n"
        "           mood | moodA | moodB   enable DynamicMood for both / A / B\n"
        "           fen \"<fen>\"        start position\n"
        "           book | nobook      force / disable the built-in opening lines\n"
        "           maxmoves <n>       adjudicate a draw after n full moves (default 200)\n"
        "           seed <n>           reproducible human/chaos randomness\n"
        "           pgn <file>         append games to a PGN file\n"
        "           explain            print the personality's reasoning for each move\n"
        "           quiet              only print the final PGN\n";
}

} // namespace

bool runBench(int depth, int hashMb) {
    Search s;
    s.resizeHash(hashMb);
    s.printInfo = false;
    uint64_t total = 0;
    int failures = 0, idx = 0;
    const int n = int(sizeof(BenchFens) / sizeof(BenchFens[0]));
    const auto t0 = std::chrono::steady_clock::now();
    for (const char* fen : BenchFens) {
        ++idx;
        Position p;
        if (!p.setFEN(fen) || p.attacked(p.kingSq(~p.sideToMove()), p.sideToMove())) {
            std::printf("Position %2d/%d: INVALID FEN %s\n", idx, n, fen);
            ++failures;
            continue;
        }
        const std::string before = p.fen();
        const Key keyBefore = p.key();
        s.newGame();  // no state carries over, so every position is reproducible on its own
        SearchLimits lim;
        lim.depth = depth;
        s.stopFlag = false;
        const SearchResult r = s.think(p, lim);
        total += r.nodes;
        const bool restored = p.fen() == before && p.key() == keyBefore;
        const bool ok = restored && legalLine(p, r.best, r.pv);
        failures += !ok;
        std::printf("Position %2d/%d: bestmove %-6s score %-10s nodes %10llu  (%d ms)%s\n", idx, n,
                    Position::uci(r.best).c_str(), uciScore(r.score).c_str(), (unsigned long long)r.nodes, r.timeMs,
                    ok ? "" : restored ? "  ILLEGAL MOVE" : "  BOARD CORRUPTED");
    }
    const double ms = std::max(1.0, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    std::printf("\n===========================\nDepth          : %d\nTotal nodes    : %llu\nTime (ms)      : %.0f\nNodes/second   : %llu\n",
                depth, (unsigned long long)total, ms, (unsigned long long)(total * 1000.0 / ms));
    if (failures) std::printf("BENCH FAILED   : %d position(s)\n", failures);
    else std::printf("Bench result   : OK\n");
    std::fflush(stdout);
    return failures == 0;
}

int runMatch(const std::vector<std::string>& args) {
    size_t i = 0;
    Player A, B;
    if (!parsePlayer(args, i, A)) {
        matchUsage();
        return 1;
    }
    if (i < args.size() && lower(args[i]) == "vs") ++i;
    if (!parsePlayer(args, i, B)) {
        matchUsage();
        return 1;
    }

    int games = 1, movetime = 0, depth = 0, hash = 16, maxMoves = 200;
    uint64_t nodes = 0, seed = 0;
    int tcBase = -1, tcInc = 0;
    bool moodA = false, moodB = false, quiet = false, explain = false;
    int bookMode = 0;  // 0 auto, 1 force, -1 off
    std::string fen, pgnPath;
    try {
        for (; i < args.size(); ++i) {
            const std::string o = lower(args[i]);
            auto next = [&]() -> std::string {
                if (i + 1 >= args.size()) throw std::runtime_error("missing value for " + o);
                return args[++i];
            };
            if (o == "games") games = std::max(1, std::stoi(next()));
            else if (o == "movetime") movetime = std::max(1, std::stoi(next()));
            else if (o == "depth") depth = std::max(1, std::stoi(next()));
            else if (o == "nodes") nodes = std::stoull(next());
            else if (o == "hash") hash = std::max(1, std::stoi(next()));
            else if (o == "maxmoves") maxMoves = std::max(10, std::stoi(next()));
            else if (o == "seed") seed = std::stoull(next());
            else if (o == "pgn") pgnPath = next();
            else if (o == "mood") moodA = moodB = true;
            else if (o == "mooda") moodA = true;
            else if (o == "moodb") moodB = true;
            else if (o == "quiet") quiet = true;
            else if (o == "explain") explain = true;
            else if (o == "book") bookMode = 1;
            else if (o == "nobook") bookMode = -1;
            else if (o == "tc") {
                const std::string v = next();
                const size_t plus = v.find('+');
                tcBase = int(std::stod(v.substr(0, plus)) * 1000);
                tcInc = plus == std::string::npos ? 0 : int(std::stod(v.substr(plus + 1)) * 1000);
            } else if (o == "fen") {
                std::string f = next();
                if (f.find(' ') == std::string::npos)
                    for (int k = 0; k < 5 && i + 1 < args.size(); ++k) f += " " + args[++i];
                fen = f;
            } else {
                throw std::runtime_error("unknown option '" + args[i] + "'");
            }
        }
    } catch (const std::exception& ex) {
        std::cout << "Error: " << ex.what() << "\n";
        matchUsage();
        return 1;
    }
    if (!movetime && !depth && !nodes && tcBase < 0) movetime = 300;
    if (!fen.empty()) {
        Position test;
        if (!test.setFEN(fen)) {
            std::cout << "Error: invalid FEN\n";
            return 1;
        }
    }
    const bool useBook = fen.empty() && (bookMode == 1 || (bookMode == 0 && games > 1));

    Search engines[2];
    const Player* players[2] = {&A, &B};
    const bool moods[2] = {moodA, moodB};
    for (int k = 0; k < 2; ++k) {
        engines[k].resizeHash(hash);
        engines[k].printInfo = false;
        engines[k].cfg.mode = players[k]->mode;
        engines[k].cfg.targetElo = players[k]->elo;
        engines[k].cfg.dynamicMood = moods[k];
        engines[k].cfg.seed = seed ? seed * 2 + uint64_t(k) : 0;
        engines[k].cfg.moveOverhead = tcBase >= 0 ? 10 : 0;
    }
    auto labelOf = [&](int k) { return players[k]->label + (moods[k] ? " +mood" : ""); };

    int wins = 0, draws = 0, losses = 0;
    for (int g = 0; g < games; ++g) {
        const int whiteIdx = (g % 2 == 0) ? 0 : 1;
        const int idxOf[2] = {whiteIdx, 1 - whiteIdx};  // engine index per colour
        Position pos;
        pos.setFEN(fen.empty() ? START_FEN : fen);
        const std::string startFen = pos.fen();
        std::vector<std::string> sans, comments;
        std::string openingName;
        if (useBook) {
            const BookLine& bl = Book[(g / 2) % (sizeof(Book) / sizeof(Book[0]))];
            openingName = bl.name;
            std::istringstream ms(bl.moves);
            std::string mv;
            while (ms >> mv) {
                Move m = pos.parseMove(mv);
                if (m == MOVE_NONE) break;
                sans.push_back(pos.san(m));
                comments.push_back("");
                pos.makeMove(m);
            }
        }
        engines[0].newGame();
        engines[1].newGame();
        int clock[2] = {tcBase, tcBase};
        std::string result, termination;
        const int startPly = pos.gamePly();

        if (!quiet) {
            std::cout << "\n=== Game " << (g + 1) << "/" << games << ": " << labelOf(idxOf[WHITE]) << " (White) vs "
                      << labelOf(idxOf[BLACK]) << " (Black)";
            if (!openingName.empty()) std::cout << " - " << openingName;
            std::cout << " ===\n";
            if (!sans.empty()) {
                std::cout << "Book:";
                for (const auto& s : sans) std::cout << ' ' << s;
                std::cout << "\n";
            }
        }

        while (true) {
            MoveList legal;
            generateLegal(pos, legal);
            const Color stm = pos.sideToMove();
            if (legal.size == 0) {
                if (pos.inCheck()) {
                    result = stm == WHITE ? "0-1" : "1-0";
                    termination = std::string(stm == WHITE ? "Black" : "White") + " mates";
                } else {
                    result = "1/2-1/2";
                    termination = "stalemate";
                }
                break;
            }
            if (pos.rule50() >= 100) { result = "1/2-1/2"; termination = "50-move rule"; break; }
            if (pos.isThreefold()) { result = "1/2-1/2"; termination = "threefold repetition"; break; }
            if (pos.insufficientMaterial()) { result = "1/2-1/2"; termination = "insufficient material"; break; }
            if (pos.gamePly() - startPly >= 2 * maxMoves) { result = "1/2-1/2"; termination = "move limit (adjudicated)"; break; }

            Search& s = engines[idxOf[stm]];
            SearchLimits lim;
            lim.depth = depth;
            lim.nodes = nodes;
            lim.movetime = movetime;
            if (tcBase >= 0) {
                lim.time[WHITE] = clock[WHITE];
                lim.time[BLACK] = clock[BLACK];
                lim.inc[WHITE] = lim.inc[BLACK] = tcInc;
            }
            s.stopFlag = false;
            const SearchResult r = s.think(pos, lim);
            if (tcBase >= 0) {
                clock[stm] -= r.timeMs;
                if (clock[stm] < 0) {
                    result = stm == WHITE ? "0-1" : "1-0";
                    termination = std::string(stm == WHITE ? "White" : "Black") + " lost on time";
                    break;
                }
                clock[stm] += tcInc;
            }
            const int whiteScore = stm == WHITE ? r.score : -r.score;
            const std::string san = pos.san(r.best);
            sans.push_back(san);
            comments.push_back(evalStr(whiteScore) + "/" + std::to_string(r.depth));
            if (!quiet) {
                const int moveNo = pos.gamePly() / 2 + 1;
                char buf[96];
                std::snprintf(buf, sizeof buf, "%3d.%s %-8s {%s/%d, %dms}", moveNo, stm == WHITE ? " " : "..",
                              san.c_str(), evalStr(whiteScore).c_str(), r.depth, r.timeMs);
                std::cout << buf << "   [" << labelOf(idxOf[stm]) << "]\n";
                if (explain && !r.note.empty()) std::cout << "        -> " << r.note << "\n";
                std::cout.flush();
            }
            pos.makeMove(r.best);
        }

        // Score from player A's perspective.
        const bool aWhite = whiteIdx == 0;
        if (result == "1/2-1/2") ++draws;
        else if ((result == "1-0") == aWhite) ++wins;
        else ++losses;

        std::ostringstream pgn;
        pgn << "[Event \"Masquerade personality match\"]\n[Site \"local\"]\n[Date \"" << today() << "\"]\n[Round \""
            << (g + 1) << "\"]\n[White \"Masquerade (" << labelOf(idxOf[WHITE]) << ")\"]\n[Black \"Masquerade ("
            << labelOf(idxOf[BLACK]) << ")\"]\n[Result \"" << result << "\"]\n";
        if (!fen.empty()) pgn << "[SetUp \"1\"]\n[FEN \"" << startFen << "\"]\n";
        if (!openingName.empty()) pgn << "[Opening \"" << openingName << "\"]\n";
        if (tcBase >= 0) pgn << "[TimeControl \"" << tcBase / 1000 << "+" << tcInc / 1000.0 << "\"]\n";
        pgn << "[Termination \"" << termination << "\"]\n\n";

        Position replay;
        replay.setFEN(startFen);
        std::string lineBuf;
        int ply = replay.gamePly();
        std::string text;
        for (size_t k = 0; k < sans.size(); ++k, ++ply) {
            std::string tokn;
            if (ply % 2 == 0) tokn = std::to_string(ply / 2 + 1) + ". ";
            else if (k == 0) tokn = std::to_string(ply / 2 + 1) + "... ";
            tokn += sans[k];
            if (!comments[k].empty()) tokn += " {" + comments[k] + "}";
            if (lineBuf.size() + tokn.size() + 1 > 79) {
                text += lineBuf + "\n";
                lineBuf.clear();
            }
            lineBuf += (lineBuf.empty() ? "" : " ") + tokn;
        }
        if (lineBuf.size() + result.size() + 1 > 79) {
            text += lineBuf + "\n";
            lineBuf.clear();
        }
        lineBuf += (lineBuf.empty() ? "" : " ") + result;
        text += lineBuf + "\n";
        pgn << text;

        std::cout << "\nResult: " << result << " (" << termination << ")\n\n" << pgn.str() << std::endl;
        if (!pgnPath.empty()) {
            std::ofstream f(pgnPath, std::ios::app);
            f << pgn.str() << "\n";
        }
    }

    std::cout << "=== Match summary: " << labelOf(0) << " vs " << labelOf(1) << " ===\n"
              << labelOf(0) << ": +" << wins << " =" << draws << " -" << losses << "  ("
              << (wins + 0.5 * draws) << "/" << games << ")\n";
    return 0;
}
