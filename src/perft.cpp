#include <chrono>
#include <cstdio>
#include <iostream>

#include "movegen.h"
#include "tools.h"

uint64_t perft(Position& pos, int depth) {
    if (depth <= 0) return 1;
    MoveList ml;
    generate<GEN_ALL>(pos, ml);
    uint64_t nodes = 0;
    if (depth == 1) {
        for (int i = 0; i < ml.size; ++i)
            if (pos.legal(ml.moves[i])) ++nodes;
        return nodes;
    }
    for (int i = 0; i < ml.size; ++i) {
        Move m = ml.moves[i];
        if (!pos.legal(m)) continue;
        pos.makeMove(m);
        nodes += perft(pos, depth - 1);
        pos.unmakeMove(m);
    }
    return nodes;
}

void perftDivide(Position& pos, int depth) {
    auto t0 = std::chrono::steady_clock::now();
    MoveList ml;
    generateLegal(pos, ml);
    uint64_t total = 0;
    for (int i = 0; i < ml.size; ++i) {
        Move m = ml.moves[i];
        pos.makeMove(m);
        uint64_t n = perft(pos, depth - 1);
        pos.unmakeMove(m);
        total += n;
        std::cout << Position::uci(m) << ": " << n << "\n";
    }
    double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    std::cout << "\nNodes searched: " << total << "\nTime: " << sec << " s\nNPS: "
              << uint64_t(total / (sec > 0 ? sec : 1e-9)) << std::endl;
}

namespace {
struct PerftCase {
    const char* name;
    const char* fen;
    int depth;
    uint64_t expected;
    int fullDepth;
    uint64_t fullExpected;
};

const PerftCase Cases[] = {
    {"Initial position", "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1", 5, 4865609ULL, 6, 119060324ULL},
    {"Kiwipete", "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1", 4, 4085603ULL, 5, 193690690ULL},
    {"Position 3 (e.p. / pins)", "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1", 6, 11030083ULL, 7, 178633661ULL},
    {"Position 4 (promotions)", "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1", 5, 15833292ULL, 5, 15833292ULL},
    {"Position 4 mirrored", "r2q1rk1/pP1p2pp/Q4n2/bbp1p3/Np6/1B3NBn/pPPP1PPP/R3K2R b KQ - 0 1", 5, 15833292ULL, 5, 15833292ULL},
    {"Position 5", "rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8", 4, 2103487ULL, 5, 89941194ULL},
    {"Position 6", "r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10", 4, 3894594ULL, 5, 164075551ULL},
    {"Illegal e.p. (discovered check)", "3k4/3p4/8/K1P4r/8/8/8/8 b - - 0 1", 6, 1134888ULL, 6, 1134888ULL},
    {"Illegal e.p. (pinned)", "8/8/4k3/8/2p5/8/B2P2K1/8 w - - 0 1", 6, 1015133ULL, 6, 1015133ULL},
    {"E.p. capture checks opponent", "8/8/1k6/2b5/2pP4/8/5K2/8 b - d3 0 1", 6, 1440467ULL, 6, 1440467ULL},
    {"Short castling gives check", "5k2/8/8/8/8/8/8/4K2R w K - 0 1", 6, 661072ULL, 6, 661072ULL},
    {"Long castling gives check", "3k4/8/8/8/8/8/8/R3K3 w Q - 0 1", 6, 803711ULL, 6, 803711ULL},
    {"Castling (incl. losing rights)", "r3k2r/1b4bq/8/8/8/8/7B/R3K2R w KQkq - 0 1", 4, 1274206ULL, 4, 1274206ULL},
    {"Castling prevented", "r3k2r/8/3Q4/8/8/5q2/8/R3K2R b KQkq - 0 1", 4, 1720476ULL, 4, 1720476ULL},
    {"Promote out of check", "2K2r2/4P3/8/8/8/8/8/3k4 w - - 0 1", 6, 3821001ULL, 6, 3821001ULL},
    {"Discovered check", "8/8/1P2K3/8/2n5/1q6/8/5k2 b - - 0 1", 5, 1004658ULL, 5, 1004658ULL},
    {"Promote to give check", "4k3/1P6/8/8/8/8/K7/8 w - - 0 1", 6, 217342ULL, 6, 217342ULL},
    {"Underpromote to check", "8/P1k5/K7/8/8/8/8/8 w - - 0 1", 6, 92683ULL, 6, 92683ULL},
    {"Self stalemate", "K1k5/8/P7/8/8/8/8/8 w - - 0 1", 6, 2217ULL, 6, 2217ULL},
    {"Stalemate & checkmate", "8/k1P5/8/1K6/8/8/8/8 w - - 0 1", 7, 567584ULL, 7, 567584ULL},
    {"Stalemate & checkmate 2", "8/8/2k5/5q2/5n2/8/5K2/8 b - - 0 1", 4, 23527ULL, 4, 23527ULL},
};
} // namespace

bool runPerftSuite(bool full) {
    std::cout << "Perft verification suite (" << (full ? "full" : "quick") << ")\n";
    std::printf("%-34s %5s %12s %12s %8s %6s\n", "Position", "Depth", "Expected", "Got", "Mnps", "Result");
    bool allOk = true;
    uint64_t totalNodes = 0;
    auto tStart = std::chrono::steady_clock::now();
    for (const auto& c : Cases) {
        Position pos;
        pos.setFEN(c.fen);
        int d = full ? c.fullDepth : c.depth;
        uint64_t exp = full ? c.fullExpected : c.expected;
        auto t0 = std::chrono::steady_clock::now();
        uint64_t got = perft(pos, d);
        double sec = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        bool ok = got == exp;
        allOk &= ok;
        totalNodes += got;
        std::printf("%-34s %5d %12llu %12llu %8.1f %6s\n", c.name, d, (unsigned long long)exp,
                    (unsigned long long)got, got / (sec > 0 ? sec : 1e-9) / 1e6, ok ? "OK" : "FAIL");
    }
    double total = std::chrono::duration<double>(std::chrono::steady_clock::now() - tStart).count();
    std::printf("\nTotal nodes: %llu  time: %.2f s  speed: %.1f Mnps\n", (unsigned long long)totalNodes, total,
                totalNodes / (total > 0 ? total : 1e-9) / 1e6);
    std::cout << (allOk ? "ALL PERFT TESTS PASSED" : "SOME PERFT TESTS FAILED") << std::endl;
    return allOk;
}
