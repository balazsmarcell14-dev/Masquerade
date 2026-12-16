// Board representation, make/unmake, rules (castling, en passant, draws), SEE and SAN.
#pragma once
#include <string>
#include <vector>

#include "bitboard.h"
#include "nnue.h"
#include "types.h"

namespace Zobrist {
extern Key psq[12][64];
extern Key ep[8];
extern Key castling[16];
extern Key side;
void init();
} // namespace Zobrist

struct StateInfo {
    Key key = 0;
    Key pawnKey = 0;
    int castling = 0;
    int ep = NO_SQ;
    int rule50 = 0;
    int pliesFromNull = 0;
    Piece captured = NO_PIECE;
    Bitboard checkers = 0;
    Bitboard pinned = 0;   // pieces of the side to move pinned to their own king
    Move move = MOVE_NONE;
    NNUE::DirtyPiece dirty;           // pieces this state's move changed
    mutable bool accReady = false;    // acc[] for this state is up to date
};

class Position {
public:
    Position();

    bool setFEN(const std::string& fen);
    std::string fen() const;

    void makeMove(Move m);
    void unmakeMove(Move m);
    void makeNull();
    void unmakeNull();

    bool legal(Move m) const;         // assumes m is pseudo-legal
    bool pseudoLegal(Move m) const;   // validates an arbitrary move (TT / killer moves)
    bool givesCheck(Move m) const;
    bool canCastle(int right) const;

    Bitboard attackersTo(int s, Bitboard occ) const;
    bool attacked(int s, Color by) const { return (attackersTo(s, occ_) & byColor[by]) != 0; }
    int see(Move m) const;

    bool isRepetition(int ply) const;  // repetition draw as used inside search
    bool isThreefold() const;          // strict game-rule threefold repetition
    bool insufficientMaterial() const;
    bool isDraw(int ply) const;
    bool hasLegalMove() const;

    Bitboard pieces(Color c, PieceType pt) const { return byPiece[c][pt]; }
    Bitboard pieces(Color c) const { return byColor[c]; }
    Bitboard pieces(PieceType pt) const { return byPiece[WHITE][pt] | byPiece[BLACK][pt]; }
    Bitboard occupied() const { return occ_; }
    Piece pieceOn(int s) const { return board[s]; }
    Color sideToMove() const { return stm; }
    int kingSq(Color c) const { return lsb(byPiece[c][KING]); }
    const StateInfo& st() const { return states.back(); }
    Key key() const { return st().key; }
    Key pawnKey() const { return st().pawnKey; }
    Bitboard checkers() const { return st().checkers; }
    bool inCheck() const { return st().checkers != 0; }
    int epSquare() const { return st().ep; }
    int castlingRights() const { return st().castling; }
    int rule50() const { return st().rule50; }
    int gamePly() const { return gamePly_; }
    Move lastMove() const { return st().move; }
    int nonPawnCount(Color c) const { return popcount(byColor[c] & ~byPiece[c][PAWN] & ~byPiece[c][KING]); }

    // NNUE accumulators, one per state, filled lazily by NNUE::evaluate.
    mutable std::vector<NNUE::Accumulator> acc;
    int stateCount() const { return int(states.size()); }
    const StateInfo& stateAt(int i) const { return states[i]; }

    std::string pretty() const;
    Move parseMove(const std::string& uci) const;
    std::string san(Move m);
    static std::string uci(Move m);

private:
    Bitboard byPiece[2][6]{};
    Bitboard byColor[2]{};
    Bitboard occ_ = 0;
    Piece board[64];
    Color stm = WHITE;
    int gamePly_ = 0;
    std::vector<StateInfo> states;
    NNUE::DirtyPiece* recording = nullptr;  // set during makeMove

    void put(Piece p, int s);
    void remove(int s);
    void movePiece(int from, int to);
    void updateCheckInfo();
};
