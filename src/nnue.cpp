#include "nnue.h"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <cstring>

#include "position.h"

extern const int16_t NnueNet[];
extern const size_t NnueNetSize;

namespace NNUE {
namespace {

// Layout of NnueNet: feature weights [Inputs][Hidden], feature biases [Hidden],
// output weights [2 * Hidden] (side to move first), output bias.
constexpr size_t FtWeights = 0, FtBias = size_t(Inputs) * Hidden, OutWeights = FtBias + Hidden,
                 OutBias = OutWeights + 2 * Hidden, NetSize = OutBias + 1;

inline const int16_t* row(int feature) { return NnueNet + FtWeights + size_t(feature) * Hidden; }

inline int featureOf(Color persp, Piece p, int sq) {
    return (colorOf(p) == persp ? 0 : 384) + typeOf(p) * 64 + (persp == WHITE ? sq : sq ^ 56);
}

inline void addRow(int16_t* v, const int16_t* w) {
    for (int i = 0; i < Hidden; ++i) v[i] = int16_t(v[i] + w[i]);
}
inline void subRow(int16_t* v, const int16_t* w) {
    for (int i = 0; i < Hidden; ++i) v[i] = int16_t(v[i] - w[i]);
}

void refresh(const Position& pos, Accumulator& a) {
    for (int c = 0; c < 2; ++c) {
        std::memcpy(a.v[c], NnueNet + FtBias, sizeof a.v[c]);
        for (Bitboard b = pos.occupied(); b;) {
            const int s = popLsb(b);
            addRow(a.v[c], row(featureOf(Color(c), pos.pieceOn(s), s)));
        }
    }
}

void update(const Accumulator& prev, Accumulator& cur, const DirtyPiece& d) {
    cur = prev;
    for (int c = 0; c < 2; ++c)
        for (int k = 0; k < d.n; ++k) {
            if (d.from[k] >= 0) subRow(cur.v[c], row(featureOf(Color(c), d.pc[k], d.from[k])));
            if (d.to[k] >= 0) addRow(cur.v[c], row(featureOf(Color(c), d.pc[k], d.to[k])));
        }
}

// Brings the accumulator of the current state up to date from the nearest computed ancestor.
const Accumulator& current(const Position& pos) {
    const int n = pos.stateCount();
    if (int(pos.acc.size()) < n) pos.acc.resize(std::max<size_t>(n, 256));
    int j = n - 1;
    while (j >= 0 && !pos.stateAt(j).accReady && n - 1 - j <= 32) --j;
    if (j < 0 || !pos.stateAt(j).accReady) {
        refresh(pos, pos.acc[n - 1]);
    } else {
        for (int k = j + 1; k < n; ++k) {
            update(pos.acc[k - 1], pos.acc[k], pos.stateAt(k).dirty);
            pos.stateAt(k).accReady = true;
        }
    }
    pos.stateAt(n - 1).accReady = true;
#ifdef NNUE_VERIFY
    Accumulator check;
    refresh(pos, check);
    if (std::memcmp(&check, &pos.acc[n - 1], sizeof check)) std::abort();
#endif
    return pos.acc[n - 1];
}

} // namespace

bool available() { return NnueNetSize == NetSize; }

int evaluate(const Position& pos) {
    const Accumulator& a = current(pos);
    const Color us = pos.sideToMove();
    const int16_t* w = NnueNet + OutWeights;
    int32_t sum = 0;
    for (int i = 0; i < Hidden; ++i) {
        const int32_t x = std::clamp<int32_t>(a.v[us][i], 0, QA);
        sum += (x * w[i]) * x;
    }
    for (int i = 0; i < Hidden; ++i) {
        const int32_t x = std::clamp<int32_t>(a.v[~us][i], 0, QA);
        sum += (x * w[Hidden + i]) * x;
    }
    const int64_t out = (int64_t(sum) / QA + NnueNet[OutBias]) * Scale / (QA * QB);
    return int(std::clamp<int64_t>(out, -20000, 20000));
}

} // namespace NNUE
