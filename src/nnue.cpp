#include "nnue.h"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <cstring>

#ifdef __AVX2__
#include <immintrin.h>
#endif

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

// The three loops over a hidden layer. The AVX2 and scalar versions give identical results.
#ifdef __AVX2__
constexpr int Lanes = 16;  // int16 values per register
static_assert(Hidden % Lanes == 0);

inline __m256i load(const int16_t* p) { return _mm256_loadu_si256(reinterpret_cast<const __m256i*>(p)); }
inline void store(int16_t* p, __m256i x) { _mm256_storeu_si256(reinterpret_cast<__m256i*>(p), x); }

inline void addRow(int16_t* v, const int16_t* w) {
    for (int i = 0; i < Hidden; i += Lanes) store(v + i, _mm256_add_epi16(load(v + i), load(w + i)));
}
inline void subRow(int16_t* v, const int16_t* w) {
    for (int i = 0; i < Hidden; i += Lanes) store(v + i, _mm256_sub_epi16(load(v + i), load(w + i)));
}

// Sum of clamp(v, 0, QA)^2 * w. x * w is kept in 16 bits, which needs |w| <= 128 (nnue/export.py checks it).
inline int32_t screluDot(const int16_t* v, const int16_t* w) {
    const __m256i zero = _mm256_setzero_si256(), top = _mm256_set1_epi16(QA);
    __m256i sum = zero;
    for (int i = 0; i < Hidden; i += Lanes) {
        const __m256i x = _mm256_min_epi16(_mm256_max_epi16(load(v + i), zero), top);
        sum = _mm256_add_epi32(sum, _mm256_madd_epi16(_mm256_mullo_epi16(x, load(w + i)), x));
    }
    __m128i s = _mm_add_epi32(_mm256_castsi256_si128(sum), _mm256_extracti128_si256(sum, 1));
    s = _mm_add_epi32(s, _mm_shuffle_epi32(s, _MM_SHUFFLE(1, 0, 3, 2)));
    s = _mm_add_epi32(s, _mm_shuffle_epi32(s, _MM_SHUFFLE(2, 3, 0, 1)));
    return _mm_cvtsi128_si32(s);
}
#else
inline void addRow(int16_t* v, const int16_t* w) {
    for (int i = 0; i < Hidden; ++i) v[i] = int16_t(v[i] + w[i]);
}
inline void subRow(int16_t* v, const int16_t* w) {
    for (int i = 0; i < Hidden; ++i) v[i] = int16_t(v[i] - w[i]);
}

// Sum of clamp(v, 0, QA)^2 * w.
inline int32_t screluDot(const int16_t* v, const int16_t* w) {
    int32_t sum = 0;
    for (int i = 0; i < Hidden; ++i) {
        const int32_t x = std::clamp<int32_t>(v[i], 0, QA);
        sum += (x * w[i]) * x;
    }
    return sum;
}
#endif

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
    const int32_t sum = screluDot(a.v[us], w) + screluDot(a.v[~us], w + Hidden);
    const int64_t out = (int64_t(sum) / QA + NnueNet[OutBias]) * Scale / (QA * QB);
    return int(std::clamp<int64_t>(out, -20000, 20000));
}

} // namespace NNUE
