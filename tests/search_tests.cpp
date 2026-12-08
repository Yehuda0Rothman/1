#include "v32_engine.hpp"

#include <array>
#include <iostream>
#include <limits>
#include <cstdlib>
#include <stdexcept>
#include <string>

using namespace v32;

namespace v32 {
struct EngineTestAccess {
    static int scoreAtPlyLimit(Engine& engine, Position& position, int ply) {
        Engine::SearchHistoryContext previous{};
        return engine.negamax(position, 1, -INF_SCORE, INF_SCORE, ply, false, 0, previous);
    }
};
} // namespace v32

int main() {
    Engine engine(16);
    Position maximumPlyMate("7k/6Qp/5K2/8/8/8/8/8 b - - 1 1");
    Position maximumPlyStalemate("7k/5Q2/6K1/8/8/8/8/8 b - - 0 1");
    if (!maximumPlyMate.inCheck(BLACK) || !maximumPlyMate.legalMoves().empty()
        || maximumPlyStalemate.inCheck(BLACK) || !maximumPlyStalemate.legalMoves().empty()) {
        std::cerr << "FAIL maximum-ply terminal test positions are not mate and stalemate\n";
        return 1;
    }
    const int mateAtLimit = EngineTestAccess::scoreAtPlyLimit(engine, maximumPlyMate, MAX_PLY - 1);
    const int stalemateAtLimit = EngineTestAccess::scoreAtPlyLimit(engine, maximumPlyStalemate, MAX_PLY - 1);
    if (mateAtLimit != -MATE_SCORE + MAX_PLY - 1 || stalemateAtLimit != 0) {
        std::cerr << "FAIL maximum-ply terminal scoring: mate=" << mateAtLimit
                  << " stalemate=" << stalemateAtLimit << '\n';
        return 1;
    }
    std::cout << "PASS mate and stalemate scoring at maximum search ply\n";
    Engine warmedEngine(16);
    Engine freshEngine(16);
    SearchLimits warmupLimits;
    warmupLimits.depth = 6;
    Position warmupPosition;
    const SearchResult warmupResult = warmedEngine.search(warmupPosition, warmupLimits);
    if (!warmupResult.hasMove) {
        std::cerr << "FAIL search warmup did not produce a move\n";
        return 1;
    }
    warmedEngine.requestStop();
    warmedEngine.newGame();

    SearchLimits cleanLimits;
    cleanLimits.depth = 5;
    const std::array<std::string, 3> cleanStartPositions{
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
        "r1bq1rk1/ppp2ppp/2np1n2/4p3/2B1P3/2N2N2/PPPP1PPP/R1BQ1RK1 w - - 0 7",
        "8/5pk1/6p1/2P5/1P6/6K1/8/8 w - - 0 1",
    };
    for (const std::string& fen : cleanStartPositions) {
        Position resetPosition(fen);
        Position freshPosition(fen);
        const SearchResult resetResult = warmedEngine.search(resetPosition, cleanLimits);
        const SearchResult freshResult = freshEngine.search(freshPosition, cleanLimits);
        if (resetResult.hasMove != freshResult.hasMove
            || resetResult.bestMove != freshResult.bestMove
            || resetResult.score != freshResult.score
            || resetResult.depth != freshResult.depth
            || resetResult.nodes != freshResult.nodes) {
            std::cerr << "FAIL newGame did not reset search state for FEN: " << fen << '\n';
            return 1;
        }
    }
    std::cout << "PASS newGame resets TT, search histories, and stop state\n";
    bool oversizedHashRejected = false;
    try {
        engine.setHashSize(std::numeric_limits<std::size_t>::max());
    } catch (const std::overflow_error&) {
        oversizedHashRejected = true;
    }
    if (!oversizedHashRejected) {
        std::cerr << "FAIL oversized hash size was not rejected\n";
        return 1;
    }
    std::cout << "PASS oversized hash size rejection\n";

    Position start;
    SearchLimits limits;
    limits.depth = 7;
    const SearchResult opening = engine.search(start, limits);
    if (!opening.hasMove || !start.isLegalMove(opening.bestMove) || opening.depth != 7 || opening.nodes == 0) {
        std::cerr << "FAIL opening search returned an invalid or incomplete result\n";
        return 1;
    }
    std::cout << "PASS opening search: " << Position::moveToUci(opening.bestMove)
              << " depth " << opening.depth << " nodes " << opening.nodes << '\n';

    // White has a forced mate in one: Qg7#.
    Position mateInOne("7k/6pp/5K1Q/8/8/8/8/8 w - - 0 1");
    engine.clearHash();
    limits.depth = 5;
    const SearchResult mate = engine.search(mateInOne, limits);
    const std::string move = mate.hasMove ? Position::moveToUci(mate.bestMove) : "0000";
    if (!mate.hasMove || move != "h6g7" || mate.score < MATE_SCORE - 3) {
        std::cerr << "FAIL mate-in-one search: move=" << move << " score=" << mate.score << '\n';
        return 1;
    }
    std::cout << "PASS mate in one: " << move << " score " << mate.score << '\n';
    // A node limit interrupts a deeper iteration but preserves the last completed one.
    engine.clearHash();
    SearchLimits limited;
    limited.depth = 64;
    limited.nodeLimit = 1000;
    const SearchResult interrupted = engine.search(Position(), limited);
    if (!interrupted.hasMove || interrupted.depth < 1 || interrupted.depth >= limited.depth
        || interrupted.nodes < limited.nodeLimit) {
        std::cerr << "FAIL node-limited search did not preserve a completed iteration"
                  << " depth=" << interrupted.depth << " nodes=" << interrupted.nodes << std::endl;
        return 1;
    }
    Position limitedRoot;
    if (!limitedRoot.isLegalMove(interrupted.bestMove)) {
        std::cerr << "FAIL node-limited search returned an illegal fallback move" << std::endl;
        return 1;
    }
    std::cout << "PASS node-limited search: completed depth " << interrupted.depth
              << " at " << interrupted.nodes << " nodes" << std::endl;

    // isLegalMove is a public boundary: reject impossible and out-of-range
    // caller-supplied moves without mutating the board or its hash history.
    Position inputValidation;
    const std::string inputFen = inputValidation.fen();
    const std::uint64_t inputHash = inputValidation.hash();
    const std::uint64_t inputPawnHash = inputValidation.pawnHash();
    const int inputRepetitions = inputValidation.repetitionCount();
    const Move coordinateOnlyE2E4{12, 28, 0, 0};
    const Move impossibleE2E5{12, 36, 0, 0};
    const Move fromEmptySquare{20, 28, 0, 0};
    const Move outOfRangeSquare{255, 28, 0, 0};
    if (!inputValidation.isLegalMove(coordinateOnlyE2E4)
        || inputValidation.isLegalMove(impossibleE2E5)
        || inputValidation.isLegalMove(fromEmptySquare)
        || inputValidation.isLegalMove(outOfRangeSquare)
        || inputValidation.fen() != inputFen
        || inputValidation.hash() != inputHash
        || inputValidation.pawnHash() != inputPawnHash
        || inputValidation.repetitionCount() != inputRepetitions) {
        std::cerr << "FAIL isLegalMove accepted invalid input or changed position state" << std::endl;
        return 1;
    }
    std::cout << "PASS isLegalMove validates external moves safely" << std::endl;

    // Public makeMove must validate every caller-supplied move before indexing
    // the board or changing the position. A rejected move must be transactional.
    const auto expectRejectedMakeMove = [](Position& position, const Move& move, const char* label) {
        const std::string beforeFen = position.fen();
        const std::uint64_t beforeHash = position.hash();
        const std::uint64_t beforePawnHash = position.pawnHash();
        const int beforeRepetitions = position.repetitionCount();
        bool rejected = false;
        try {
            (void)position.makeMove(move);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        if (!rejected || position.fen() != beforeFen || position.hash() != beforeHash
            || position.pawnHash() != beforePawnHash
            || position.repetitionCount() != beforeRepetitions) {
            std::cerr << "FAIL public makeMove did not safely reject " << label << std::endl;
            std::exit(1);
        }
    };

    Position directInput;
    expectRejectedMakeMove(directInput, outOfRangeSquare, "out-of-range square");
    expectRejectedMakeMove(directInput, impossibleE2E5, "impossible movement");
    expectRejectedMakeMove(directInput, fromEmptySquare, "empty source square");

    // Caller-provided flags are not trusted: coordinates are resolved to the
    // canonical generated move, so forged flags cannot turn e2-e4 into castling.
    const std::string directStartFen = directInput.fen();
    const Move forgedFlagsE2E4{12, 28, 0, 0xFF};
    const Position::Undo directUndo = directInput.makeMove(forgedFlagsE2E4);
    if (directInput.fen() != "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1") {
        std::cerr << "FAIL public makeMove trusted forged flags" << std::endl;
        return 1;
    }

    // A pseudo-legal rook move that exposes its own king must be rolled back.
    Position pinnedMove("k3r3/8/8/8/8/8/4R3/4K3 w - - 0 1");
    expectRejectedMakeMove(pinnedMove, Move{12, 13, 0, 0}, "move exposing the king");

    // The undo token is tied to the exact resulting position and move. A failed
    // or stale undo must not alter the board; coordinate-only input remains valid.
    bool mismatchedUndoRejected = false;
    try {
        directInput.unmakeMove(Move{11, 27, 0, 0}, directUndo);
    } catch (const std::invalid_argument&) {
        mismatchedUndoRejected = true;
    }
    if (!mismatchedUndoRejected || directInput.fen() == directStartFen) {
        std::cerr << "FAIL public unmakeMove accepted a mismatched move" << std::endl;
        return 1;
    }
    directInput.unmakeMove(forgedFlagsE2E4, directUndo);
    if (directInput.fen() != directStartFen) {
        std::cerr << "FAIL public makeMove/unmakeMove did not restore the original position" << std::endl;
        return 1;
    }

    const Move whiteMove{12, 28, 0, 0};
    const Position::Undo whiteUndo = directInput.makeMove(whiteMove);
    const Move blackMove{52, 36, 0, 0};
    const Position::Undo blackUndo = directInput.makeMove(blackMove);
    bool staleUndoRejected = false;
    try {
        directInput.unmakeMove(whiteMove, whiteUndo);
    } catch (const std::invalid_argument&) {
        staleUndoRejected = true;
    }
    if (!staleUndoRejected) {
        std::cerr << "FAIL public unmakeMove accepted a stale undo token" << std::endl;
        return 1;
    }
    directInput.unmakeMove(blackMove, blackUndo);
    directInput.unmakeMove(whiteMove, whiteUndo);
    if (directInput.fen() != directStartFen) {
        std::cerr << "FAIL nested public undo did not restore the original position" << std::endl;
        return 1;
    }
    std::cout << "PASS public makeMove validates moves and preserves the internal fast path" << std::endl;
    std::cout << "PASS public unmakeMove rejects mismatched and stale undo tokens" << std::endl;

    return 0;
}
