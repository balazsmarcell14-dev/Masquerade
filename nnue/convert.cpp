// Reads Lichess evaluation lines (JSON, one position per line) on stdin and writes packed training
// records. Keeps quiet positions only: not in check, best move neither a capture nor a promotion, and a
// centipawn score (not a mate) within +-3000.
//
//   python nnue/prepare.py  (decompresses the download and pipes it here)
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <string_view>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

#include "bitboard.h"
#include "position.h"

#pragma pack(push, 1)
struct Record {
    uint64_t occupied;   // a1 = bit 0
    uint8_t pieces[16];  // 4 bits per occupied square, in ascending square order (Piece 0..11)
    int16_t score;       // centipawns, from the side to move
    uint8_t stm;         // 0 White, 1 Black
    uint8_t pad;
};
#pragma pack(pop)
static_assert(sizeof(Record) == 28);

namespace {

long long intAfter(std::string_view s, size_t at) { return std::atoll(s.data() + at); }

// The first principal variation of the deepest evaluation. Returns false for mate scores.
bool bestEval(std::string_view line, int& cp, std::string_view& move) {
    size_t pos = 0;
    long long bestDepth = -1;
    bool isCp = false;
    while ((pos = line.find("{\"pvs\":[{", pos)) != std::string_view::npos) {
        pos += 9;  // past the opening brace of the first variation
        const size_t next = line.find("{\"pvs\":[{", pos);
        const std::string_view e = line.substr(pos, next == std::string_view::npos ? next : next - pos);
        const size_t d = e.find("\"depth\":");
        if (d == std::string_view::npos) continue;
        const long long depth = intAfter(e, d + 8);
        if (depth <= bestDepth) continue;
        const std::string_view pv = e.substr(0, e.find('}'));
        const size_t c = pv.find("\"cp\":"), l = pv.find("\"line\":\"");
        bestDepth = depth;
        isCp = c != std::string_view::npos && l != std::string_view::npos;
        if (isCp) {
            cp = int(intAfter(pv, c + 5));
            const std::string_view rest = pv.substr(l + 8);
            move = rest.substr(0, rest.find_first_of(" \""));
        }
    }
    return isCp;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: convert <out.bin> < lines.jsonl\n";
        return 1;
    }
    BB::init();
    Zobrist::init();
    std::ios::sync_with_stdio(false);
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
#endif
    std::FILE* out = std::fopen(argv[1], "wb");
    if (!out) {
        std::cerr << "cannot write " << argv[1] << "\n";
        return 1;
    }

    Position pos;
    std::string line;
    long long read = 0, kept = 0, bad = 0, mate = 0, check = 0, tactical = 0, decided = 0;
    while (std::getline(std::cin, line)) {
        ++read;
        const size_t f = line.find("\"fen\":\"");
        const size_t end = f == std::string::npos ? f : line.find('"', f + 7);
        if (end == std::string::npos || line.back() != '}') { ++bad; continue; }
        int cp = 0;
        std::string_view move;
        if (!bestEval(line, cp, move)) { ++mate; continue; }
        if (cp > 3000 || cp < -3000) { ++decided; continue; }
        if (!pos.setFEN(line.substr(f + 7, end - f - 7) + " 0 1") || move.size() < 4) { ++bad; continue; }
        if (pos.inCheck()) { ++check; continue; }
        const int from = (move[0] - 'a') + 8 * (move[1] - '1'), to = (move[2] - 'a') + 8 * (move[3] - '1');
        if (from < 0 || from > 63 || to < 0 || to > 63 || pos.pieceOn(from) == NO_PIECE) { ++bad; continue; }
        const Piece target = pos.pieceOn(to);
        const bool capture = (target != NO_PIECE && colorOf(target) != pos.sideToMove()) ||
                             (typeOf(pos.pieceOn(from)) == PAWN && to == pos.epSquare());
        if (capture || move.size() > 4) { ++tactical; continue; }

        Record r{};
        r.occupied = pos.occupied();
        if (popcount(r.occupied) > 32) { ++bad; continue; }
        Bitboard b = r.occupied;
        for (int i = 0; b; ++i) r.pieces[i / 2] |= uint8_t(pos.pieceOn(popLsb(b)) << (4 * (i & 1)));
        r.stm = uint8_t(pos.sideToMove());
        r.score = int16_t(pos.sideToMove() == WHITE ? cp : -cp);
        std::fwrite(&r, sizeof r, 1, out);
        ++kept;
        if (read % 5000000 == 0) std::fprintf(stderr, "%lld read, %lld kept\n", read, kept);
    }
    std::fclose(out);
    std::fprintf(stderr, "Done: %lld read, %lld kept. Dropped: %lld mate or no score, %lld |cp| > 3000, %lld in check, "
                 "%lld capture or promotion best, %lld unreadable.\n", read, kept, mate, decided, check, tactical, bad);
    return 0;
}
