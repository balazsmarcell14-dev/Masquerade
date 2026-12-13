// Zobrist-keyed transposition table: 2-entry buckets, depth/age-aware replacement.
#pragma once
#include <algorithm>
#include <cstring>
#include <vector>

#include "types.h"

enum Bound : uint8_t { BOUND_NONE = 0, BOUND_UPPER = 1, BOUND_LOWER = 2, BOUND_EXACT = 3 };

struct TTEntry {
    Key key;
    Move move;
    int16_t score;
    int16_t eval;
    uint8_t depth;
    uint8_t genBound;
    Bound bound() const { return Bound(genBound & 3); }
    uint8_t gen() const { return uint8_t(genBound >> 2); }
};

struct TTBucket {
    TTEntry e[2];
};

class TranspositionTable {
public:
    TranspositionTable() { resize(16); }

    void resize(size_t mb) {
        size_t bytes = std::max<size_t>(1, mb) * 1024 * 1024;
        size_t n = bytes / sizeof(TTBucket), p = 1;
        while (p * 2 <= n) p *= 2;
        table.assign(p, TTBucket{});
        mask = p - 1;
        generation = 0;
    }

    void clear() {
        std::fill(table.begin(), table.end(), TTBucket{});
        generation = 0;
    }

    void newSearch() { generation = uint8_t((generation + 1) & 63); }

    TTEntry* probe(Key k, bool& found) {
        TTBucket& b = table[k & mask];
        for (auto& e : b.e)
            if (e.key == k) {
                found = true;
                return &e;
            }
        found = false;
        auto worth = [&](const TTEntry& e) { return int(e.depth) - 8 * ((generation - e.gen()) & 63); };
        return worth(b.e[1]) < worth(b.e[0]) ? &b.e[1] : &b.e[0];
    }

    void store(TTEntry* e, Key k, Move m, int score, int eval, int depth, Bound bound) {
        if (m != MOVE_NONE || e->key != k) e->move = m;
        if (e->key != k || bound == BOUND_EXACT || depth + 3 >= e->depth || e->gen() != generation) {
            e->key = k;
            e->score = int16_t(score);
            e->eval = int16_t(eval);
            e->depth = uint8_t(std::clamp(depth, 0, 255));
            e->genBound = uint8_t((generation << 2) | bound);
        }
    }

    int hashfull() const {
        int cnt = 0, n = int(std::min<size_t>(500, table.size()));
        for (int i = 0; i < n; ++i)
            for (const auto& e : table[i].e)
                if (e.key && e.gen() == generation) ++cnt;
        return cnt * 1000 / (2 * n);
    }

private:
    std::vector<TTBucket> table;
    size_t mask = 0;
    uint8_t generation = 0;
};
