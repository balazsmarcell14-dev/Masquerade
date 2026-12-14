// Zobrist-keyed transposition table: 2-entry buckets, depth/age-aware replacement.
// Shared by all search threads without locks: a slot holds (key ^ data, data) in two atomic words, so
// an entry torn by a concurrent write no longer matches its key and reads as a miss.
#pragma once
#include <algorithm>
#include <atomic>
#include <vector>

#include "types.h"

enum Bound : uint8_t { BOUND_NONE = 0, BOUND_UPPER = 1, BOUND_LOWER = 2, BOUND_EXACT = 3 };

// A private copy of one entry, safe to use while other threads write the table.
struct TTEntry {
    Move move = MOVE_NONE;
    int16_t score = 0;
    int16_t eval = 0;
    uint8_t depth = 0;
    uint8_t genBound = 0;
    Bound bound() const { return Bound(genBound & 3); }
    uint8_t gen() const { return uint8_t(genBound >> 2); }

    uint64_t pack() const {
        return uint64_t(move) | uint64_t(uint16_t(score)) << 16 | uint64_t(uint16_t(eval)) << 32 |
               uint64_t(depth) << 48 | uint64_t(genBound) << 56;
    }
    static TTEntry unpack(uint64_t d) {
        TTEntry e;
        e.move = Move(d);
        e.score = int16_t(uint16_t(d >> 16));
        e.eval = int16_t(uint16_t(d >> 32));
        e.depth = uint8_t(d >> 48);
        e.genBound = uint8_t(d >> 56);
        return e;
    }
};

struct TTSlot {
    std::atomic<uint64_t> check{0};  // key ^ data
    std::atomic<uint64_t> data{0};

    Key load(TTEntry& e) const {
        const uint64_t d = data.load(std::memory_order_relaxed);
        e = TTEntry::unpack(d);
        return check.load(std::memory_order_relaxed) ^ d;
    }
    void save(Key k, const TTEntry& e) {
        const uint64_t d = e.pack();
        check.store(k ^ d, std::memory_order_relaxed);
        data.store(d, std::memory_order_relaxed);
    }
};

struct TTBucket {
    TTSlot s[2];
};

class TranspositionTable {
public:
    TranspositionTable() { resize(1); }

    void resize(size_t mb) {
        size_t bytes = std::max<size_t>(1, mb) * 1024 * 1024;
        size_t n = bytes / sizeof(TTBucket), p = 1;
        while (p * 2 <= n) p *= 2;
        table = std::vector<TTBucket>(p);
        mask = p - 1;
        generation = 0;
    }

    void clear() {
        for (auto& b : table)
            for (auto& s : b.s) {
                s.check.store(0, std::memory_order_relaxed);
                s.data.store(0, std::memory_order_relaxed);
            }
        generation = 0;
    }

    void newSearch() { generation = uint8_t((generation + 1) & 63); }

    // Returns the slot to pass to store(). `out` holds the entry only when `found`.
    TTSlot* probe(Key k, bool& found, TTEntry& out) {
        TTBucket& b = table[k & mask];
        TTEntry e[2];
        for (int i = 0; i < 2; ++i)
            if (b.s[i].load(e[i]) == k) {
                found = true;
                out = e[i];
                return &b.s[i];
            }
        found = false;
        auto worth = [&](const TTEntry& x) { return int(x.depth) - 8 * ((generation - x.gen()) & 63); };
        return worth(e[1]) < worth(e[0]) ? &b.s[1] : &b.s[0];
    }

    void store(TTSlot* slot, Key k, Move m, int score, int eval, int depth, Bound bound) {
        TTEntry e;
        const bool same = slot->load(e) == k;
        if (m != MOVE_NONE || !same) e.move = m;
        if (!same || bound == BOUND_EXACT || depth + 3 >= e.depth || e.gen() != generation) {
            e.score = int16_t(score);
            e.eval = int16_t(eval);
            e.depth = uint8_t(std::clamp(depth, 0, 255));
            e.genBound = uint8_t((generation << 2) | bound);
        } else if (m == MOVE_NONE) {
            return;  // nothing changes
        }
        slot->save(k, e);
    }

    int hashfull() const {
        int cnt = 0, n = int(std::min<size_t>(500, table.size()));
        for (int i = 0; i < n; ++i)
            for (const auto& s : table[i].s) {
                TTEntry e;
                if (s.load(e) && e.gen() == generation) ++cnt;
            }
        return cnt * 1000 / (2 * n);
    }

private:
    std::vector<TTBucket> table;
    size_t mask = 0;
    uint8_t generation = 0;
};
