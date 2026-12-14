// Masquerade: a from-scratch UCI chess engine with selectable playing personalities.
#include <cctype>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "bitboard.h"
#include "position.h"
#include "tools.h"
#include "uci.h"

namespace {

void usage() {
    std::cout << ENGINE_NAME << "\n\n"
              << "Usage:\n"
                 "  masquerade                      start in UCI mode (what chess GUIs and bots use)\n"
                 "  masquerade perft [quick|full]   run the move-generation verification suite\n"
                 "  masquerade perft <depth> [fen]  perft divide for one position\n"
                 "  masquerade bench [depth] [hash] search benchmark (default depth 13, 16 MB)\n"
                 "  masquerade match <A> [vs] <B> [options]   personality self-play (try: match help)\n\n"
                 "Examples:\n"
                 "  masquerade match aggressive solid games 2 movetime 500\n"
                 "  masquerade match human 1200 chaos tc 60+1\n"
                 "  masquerade match grinder max games 4 depth 8 pgn games.pgn\n";
}

} // namespace

int main(int argc, char** argv) {
    BB::init();
    Zobrist::init();

    if (argc < 2) {
        uciLoop();
        return 0;
    }
    std::string cmd = argv[1];
    for (char& c : cmd) c = char(std::tolower(static_cast<unsigned char>(c)));
    std::vector<std::string> args(argv + 2, argv + argc);

    try {
        if (cmd == "uci") {
            uciLoop();
        } else if (cmd == "perft") {
            if (args.empty() || args[0] == "quick") return runPerftSuite(false) ? 0 : 1;
            if (args[0] == "full") return runPerftSuite(true) ? 0 : 1;
            const int d = std::stoi(args[0]);
            std::string fen;
            for (size_t i = 1; i < args.size(); ++i) fen += args[i] + " ";
            Position p;
            if (!fen.empty() && !p.setFEN(fen)) {
                std::cout << "Invalid FEN\n";
                return 1;
            }
            perftDivide(p, d);
        } else if (cmd == "bench") {
            const int depth = args.size() > 0 ? std::stoi(args[0]) : BENCH_DEPTH;
            const int hash = args.size() > 1 ? std::stoi(args[1]) : BENCH_HASH_MB;
            return runBench(depth, hash) ? 0 : 1;
        } else if (cmd == "match" || cmd == "arena") {
            return runMatch(args);
        } else {
            usage();
            return (cmd == "help" || cmd == "-h" || cmd == "--help") ? 0 : 1;
        }
    } catch (const std::exception& e) {
        std::cout << "Error: " << e.what() << "\n";
        usage();
        return 1;
    }
    return 0;
}
