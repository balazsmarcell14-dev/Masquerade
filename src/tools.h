// Command-line tools: perft verification, bench, and the personality self-play arena.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "position.h"

uint64_t perft(Position& pos, int depth);
void perftDivide(Position& pos, int depth);
bool runPerftSuite(bool full);
void runBench(int depth, int hashMb);
int runMatch(const std::vector<std::string>& args);
