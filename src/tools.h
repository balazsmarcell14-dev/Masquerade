// Command-line tools: perft verification, bench, and the personality self-play arena.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "position.h"

uint64_t perft(Position& pos, int depth);
void perftDivide(Position& pos, int depth);
bool runPerftSuite(bool full);
// Fixed-depth search over a fixed set of positions. The total node count is the build's "signature".
// Returns false if any position is rejected or any returned move is illegal.
constexpr int BENCH_DEPTH = 13;
constexpr int BENCH_HASH_MB = 16;
bool runBench(int depth, int hashMb);
int runMatch(const std::vector<std::string>& args);
