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
    static bool classifiesAsUpper(int score, int alpha, int beta) {
        return Engine::boundForScore(score, alpha, beta) == Engine::UPPER;
    }
    static bool classifiesAsLower(int score, int alpha, int beta) {
        return Engine::boundForScore(score, alpha, beta) == Engine::LOWER;
    }
    static bool classifiesAsExact(int score, int alpha, int beta) {
        return Engine::boundForScore(score, alpha, beta) == Engine::EXACT;
    }
    static int quiescenceScoreAtPlyLimit(Engine& engine, Position& position, int ply) {
        return engine.quiescence(position, -INF_SCORE, INF_SCORE, ply, 0);
    }
    static int quiescenceScoreAtQDepthLimit(Engine& engine, Position& position) {
        return engine.quiescence(position, -INF_SCORE, INF_SCORE, 0, MAX_PLY);
    }
    static int staticEvaluation(Engine& engine, const Position& position) {
        return engine.evaluate(position);
    }
    static void updateHistoryValue(std::int16_t& value, int bonus) {
        Engine::updateHistoryValue(value, bonus);
    }
    static void seedCorrectionHistory(Engine& engine, const Position& position, std::int16_t value) {
        engine.preparePawnHistory(position);
        engine.correctionHistory_[position.sideToMove()][position.pawnHash() & Engine::PAWN_HISTORY_MASK] = value;
    }
    static void updateCorrectionHistory(Engine& engine, const Position& position,
                                        int rawEvaluation, int searchScore, int depth) {
        engine.updateCorrectionHistory(position, rawEvaluation, searchScore, depth);
    }
    static int correctionHistoryValue(const Engine& engine, const Position& position) {
        return engine.correctionHistory_[position.sideToMove()][position.pawnHash() & Engine::PAWN_HISTORY_MASK];
    }
};
} // namespace v32

int main() {
    std::int16_t historyBonusValue = 1000;
    EngineTestAccess::updateHistoryValue(historyBonusValue, 200);
    std::int16_t historyMalusValue = 1000;
    EngineTestAccess::updateHistoryValue(historyMalusValue, -200);
    if (historyBonusValue != 1188 || historyMalusValue != 788) {
        std::cerr << "FAIL gravity update changed the ordinary history values\\n";
        return 1;
    }
    Engine correctionEngine(1);
    Position correctionPosition;
    EngineTestAccess::seedCorrectionHistory(correctionEngine, correctionPosition, 1000);
    EngineTestAccess::updateCorrectionHistory(correctionEngine, correctionPosition, 0, 320, 10);
    if (EngineTestAccess::correctionHistoryValue(correctionEngine, correctionPosition) != 1002) {
        std::cerr << "FAIL gravity update changed the correction-history value\\n";
        return 1;
    }
    std::cout << "PASS shared gravity update preserves history and correction-history values\\n";

    if (!EngineTestAccess::classifiesAsUpper(99, 100, 200)
        || !EngineTestAccess::classifiesAsUpper(100, 100, 200)
        || !EngineTestAccess::classifiesAsLower(201, 100, 200)
        || !EngineTestAccess::classifiesAsLower(200, 100, 200)
        || !EngineTestAccess::classifiesAsExact(150, 100, 200)) {
        std::cerr << "FAIL transposition bound classification at alpha/beta boundaries\n";
        return 1;
    }
    std::cout << "PASS transposition bound classification (UPPER/LOWER/EXACT)\n";
    if (!Move{}.isNull() || Move{0, 0, KNIGHT + 1, 0}.isNull()) {
        std::cerr << "FAIL Move::isNull misclassified a malformed promotion move" << std::endl;
        return 1;
    }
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
    const int qMateAtLimit = EngineTestAccess::quiescenceScoreAtPlyLimit(
        engine, maximumPlyMate, MAX_PLY - 1);
    const int qStalemateAtLimit = EngineTestAccess::quiescenceScoreAtPlyLimit(
        engine, maximumPlyStalemate, MAX_PLY - 1);
    if (qMateAtLimit != mateAtLimit || qStalemateAtLimit != stalemateAtLimit) {
        std::cerr << "FAIL quiescence maximum-ply terminal scoring: mate=" << qMateAtLimit
                  << " stalemate=" << qStalemateAtLimit << '\n';
        return 1;
    }
    Position qDepthBoundary;
    const int expectedQDepthScore = EngineTestAccess::staticEvaluation(engine, qDepthBoundary);
    const int actualQDepthScore = EngineTestAccess::quiescenceScoreAtQDepthLimit(engine, qDepthBoundary);
    if (actualQDepthScore != expectedQDepthScore) {
        std::cerr << "FAIL quiescence-depth cap did not return static evaluation\n";
        return 1;
    }
    std::cout << "PASS mate/stalemate at maximum ply and quiescence depth cap\n";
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
    limited.depth = MAX_SEARCH_DEPTH;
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

    // Internal legal-move/perft guards must not invalidate an Undo token returned
    // by the public API when they temporarily visit descendant positions.
    Position guardedUndoPosition;
    bool guardedParsed = false;
    const Move guardedMove = Position::parseUciMove("g1f3", guardedUndoPosition, &guardedParsed);
    if (!guardedParsed) {
        std::cerr << "FAIL guarded undo test could not parse g1f3" << std::endl;
        return 1;
    }
    const Position::Undo guardedToken = guardedUndoPosition.makeMove(guardedMove);
    const std::string guardedFen = guardedUndoPosition.fen();
    (void)guardedUndoPosition.legalMoves();
    Engine guardPerftEngine(2);
    (void)guardPerftEngine.perft(guardedUndoPosition, 2);
    if (guardedUndoPosition.fen() != guardedFen) {
        std::cerr << "FAIL internal move guards changed the public move position" << std::endl;
        return 1;
    }
    guardedUndoPosition.unmakeMove(guardedMove, guardedToken);
    if (guardedUndoPosition.fen() != "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1") {
        std::cerr << "FAIL public Undo token was invalidated by internal speculative guards" << std::endl;
        return 1;
    }
    std::cout << "PASS internal speculative move guards preserve public Undo tokens" << std::endl;

    // A repeated board hash is not enough to identify the exact makeMove call:
    // reversible moves can return to a prior position with a different history.
    Position repeatedUndo;
    bool repeatedParsed = false;
    const Move knightMove = Position::parseUciMove("g1f3", repeatedUndo, &repeatedParsed);
    if (!repeatedParsed) {
        std::cerr << "FAIL repeated-undo setup could not parse g1f3" << std::endl;
        return 1;
    }
    const Position::Undo firstKnightUndo = repeatedUndo.makeMove(knightMove);
    const std::uint64_t firstKnightHash = repeatedUndo.hash();
    repeatedUndo.unmakeMove(knightMove, firstKnightUndo);
    const char* reversibleCycle[] = {"g1f3", "g8f6", "f3g1", "f6g8"};
    for (const char* uci : reversibleCycle) {
        bool ok = false;
        const Move move = Position::parseUciMove(uci, repeatedUndo, &ok);
        if (!ok) {
            std::cerr << "FAIL repeated-undo cycle setup: " << uci << std::endl;
            return 1;
        }
        (void)repeatedUndo.makeMove(move);
    }
    const Move repeatedKnight = Position::parseUciMove("g1f3", repeatedUndo, &repeatedParsed);
    if (!repeatedParsed) {
        std::cerr << "FAIL repeated-undo final move could not be parsed" << std::endl;
        return 1;
    }
    const Position::Undo currentKnightUndo = repeatedUndo.makeMove(repeatedKnight);
    const std::string repeatedBeforeFen = repeatedUndo.fen();
    const std::uint64_t repeatedBeforeHash = repeatedUndo.hash();
    const std::uint64_t repeatedBeforePawnHash = repeatedUndo.pawnHash();
    const int repeatedBeforeCount = repeatedUndo.repetitionCount();
    bool repeatedStaleRejected = false;
    if (repeatedUndo.hash() != firstKnightHash) {
        std::cerr << "FAIL repeated-undo test did not reproduce the original board hash" << std::endl;
        return 1;
    }
    try {
        repeatedUndo.unmakeMove(repeatedKnight, firstKnightUndo);
    } catch (const std::invalid_argument&) {
        repeatedStaleRejected = true;
    }
    if (!repeatedStaleRejected || repeatedUndo.fen() != repeatedBeforeFen
        || repeatedUndo.hash() != repeatedBeforeHash
        || repeatedUndo.pawnHash() != repeatedBeforePawnHash
        || repeatedUndo.repetitionCount() != repeatedBeforeCount) {
        std::cerr << "FAIL stale undo token was accepted after a repeated position" << std::endl;
        return 1;
    }
    repeatedUndo.unmakeMove(repeatedKnight, currentKnightUndo);

    // FEN counters are deliberately absent from the repetition hash, but an undo
    // token must still belong to the exact Position instance and history branch.
    Position originalCounters("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1");
    Position laterCounters("rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 10 15");
    bool originalParsed = false, laterParsed = false;
    const Move originalKnight = Position::parseUciMove("g1f3", originalCounters, &originalParsed);
    const Move laterKnight = Position::parseUciMove("g1f3", laterCounters, &laterParsed);
    const Position::Undo foreignUndo = originalCounters.makeMove(originalKnight);
    (void)laterCounters.makeMove(laterKnight);
    if (!originalParsed || !laterParsed || originalCounters.hash() != laterCounters.hash()) {
        std::cerr << "FAIL cross-position undo setup did not produce matching repetition hashes" << std::endl;
        return 1;
    }
    const std::string laterBeforeFen = laterCounters.fen();
    const std::uint64_t laterBeforeHash = laterCounters.hash();
    bool foreignUndoRejected = false;
    try {
        laterCounters.unmakeMove(laterKnight, foreignUndo);
    } catch (const std::invalid_argument&) {
        foreignUndoRejected = true;
    }
    if (!foreignUndoRejected || laterCounters.fen() != laterBeforeFen
        || laterCounters.hash() != laterBeforeHash) {
        std::cerr << "FAIL undo token from a different position was accepted" << std::endl;
        return 1;
    }
    std::cout << "PASS undo tokens are bound to the exact position-state lineage" << std::endl;

    return 0;
}
