#include "v32_engine.hpp"

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace v32;

void expectRejectedFen(const std::string& fen, const char* label) {
    Position position;
    const std::string originalFen = position.fen();
    const std::uint64_t originalHash = position.hash();
    const std::uint64_t originalPawnHash = position.pawnHash();
    std::string error;
    if (position.setFen(fen, &error) || position.fen() != originalFen
        || position.hash() != originalHash || position.pawnHash() != originalPawnHash || error.empty()) {
        std::cerr << "FAIL invalid FEN changed existing position: " << label << '\n';
        std::exit(1);
    }
}

void expectPerft(Engine& engine, const std::string& name, const std::string& fen, int depth, std::uint64_t expected) {
    Position position(fen);
    const std::string beforeFen = position.fen();
    const std::uint64_t beforeHash = position.hash();
    const std::uint64_t beforePawnHash = position.pawnHash();
    const std::uint64_t actual = engine.perft(position, depth);
    if (actual != expected) {
        std::cerr << "FAIL " << name << " depth " << depth << ": expected " << expected << ", got " << actual << '\n';
        std::exit(1);
    }
    if (position.fen() != beforeFen || position.hash() != beforeHash
        || position.pawnHash() != beforePawnHash) {
        std::cerr << "FAIL " << name << ": make/unmake did not restore the position\n";
        std::exit(1);
    }
    std::cout << "PASS " << name << " depth " << depth << " = " << actual << '\n';
}

int main() {
    Engine boundedPerftEngine(2);
    Position boundedPerftPosition;
    bool excessivePerftRejected = false;
    try {
        (void)boundedPerftEngine.perft(boundedPerftPosition, MAX_PERFT_DEPTH + 1);
    } catch (const std::invalid_argument&) {
        excessivePerftRejected = true;
    }
    if (!excessivePerftRejected || boundedPerftPosition.fen()
        != "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1") {
        std::cerr << "FAIL perft did not reject an excessive depth safely\n";
        return 1;
    }
    if (boundedPerftEngine.perft(boundedPerftPosition, 0) != 1) {
        std::cerr << "FAIL perft depth zero must count the current node\n";
        return 1;
    }
    std::cout << "PASS perft enforces a bounded recursion depth\n";

    Position accessorChecks;
    if (accessorChecks.kingSquare(WHITE) != 4 || accessorChecks.kingSquare(BLACK) != 60
        || accessorChecks.pieceAt(4) != KING + 1
        || accessorChecks.occupancy(WHITE) == 0
        || accessorChecks.pieces(WHITE, KING) == 0
        || accessorChecks.isSquareAttacked(4, BLACK)
        || accessorChecks.inCheck(WHITE) || accessorChecks.inCheck(BLACK)) {
        std::cerr << "FAIL public board accessors returned incorrect valid values\n";
        return 1;
    }
    const auto expectRejectedAccessor = [](auto&& operation, const char* label) {
        bool rejected = false;
        try {
            operation();
        } catch (const std::out_of_range&) {
            rejected = true;
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        if (!rejected) {
            std::cerr << "FAIL public accessor accepted invalid input: " << label << '\n';
            std::exit(1);
        }
    };
    expectRejectedAccessor([&] { (void)accessorChecks.pieceAt(-1); }, "negative square");
    expectRejectedAccessor([&] { (void)accessorChecks.pieceAt(64); }, "square 64");
    expectRejectedAccessor([&] { (void)accessorChecks.kingSquare(2); }, "invalid king side");
    expectRejectedAccessor([&] { (void)accessorChecks.pieces(-1, PAWN); }, "invalid piece side");
    expectRejectedAccessor([&] { (void)accessorChecks.pieces(WHITE, PIECE_TYPE_COUNT); }, "invalid piece type");
    expectRejectedAccessor([&] { (void)accessorChecks.occupancy(2); }, "invalid occupancy side");
    expectRejectedAccessor([&] { (void)accessorChecks.isSquareAttacked(-1, BLACK); }, "negative attack square");
    expectRejectedAccessor([&] { (void)accessorChecks.isSquareAttacked(64, WHITE); }, "attack square 64");
    expectRejectedAccessor([&] { (void)accessorChecks.isSquareAttacked(4, 2); }, "invalid attacking side");
    expectRejectedAccessor([&] { (void)accessorChecks.inCheck(-1); }, "invalid check side");
    std::cout << "PASS public position accessors reject invalid indexes and sides\n";

    const std::string start = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
    const std::string kiwipete = "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1";
    const std::string position3 = "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1";
    const std::string position4 = "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1";
    const std::string position5 = "rnbq1k1r/pp1Pbppp/2p5/8/2B5/8/PPP1NnPP/RNBQK2R w KQ - 1 8";
    const std::string position6 = "r4rk1/1pp1qppp/p1np1n2/2b1p1B1/2B1P1b1/P1NP1N2/1PP1QPPP/R4RK1 w - - 0 10";

    Position shuffledCastlingOrder("r3k2r/8/8/8/8/8/8/R3K2R w qkQK - 0 1");
    if (shuffledCastlingOrder.fen() != "r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1") {
        std::cerr << "FAIL FEN castling rights were not serialized in canonical KQkq order\n";
        return 1;
    }
    std::cout << "PASS FEN castling symbols share one canonical parse/output mapping\n";

    Engine engine(1);
    expectPerft(engine, "start position", start, 1, 20);
    expectPerft(engine, "start position", start, 2, 400);
    expectPerft(engine, "start position", start, 3, 8902);
    expectPerft(engine, "start position", start, 4, 197281);
    expectPerft(engine, "start position", start, 5, 4865609);
    expectPerft(engine, "Kiwipete", kiwipete, 1, 48);
    expectPerft(engine, "Kiwipete", kiwipete, 2, 2039);
    expectPerft(engine, "Kiwipete", kiwipete, 3, 97862);
    expectPerft(engine, "Kiwipete", kiwipete, 4, 4085603);

    const std::string initialBlackCastleFen = "r3k2r/8/8/8/8/8/8/R3K2R b KQkq - 0 1";
    const auto checkBlackCastle = [&](const std::string& uci, const std::string& expectedFen) {
        Position blackCastle(initialBlackCastleFen);
        bool parsed = false;
        const Move castleMove = Position::parseUciMove(uci, blackCastle, &parsed);
        if (!parsed) return false;
        const auto undo = blackCastle.makeMove(castleMove);
        const bool correctAfterCastle = blackCastle.fen() == expectedFen;
        blackCastle.unmakeMove(castleMove, undo);
        return correctAfterCastle && blackCastle.fen() == initialBlackCastleFen;
    };
    if (!checkBlackCastle("e8g8", "r4rk1/8/8/8/8/8/8/R3K2R w KQ - 1 2")
        || !checkBlackCastle("e8c8", "2kr3r/8/8/8/8/8/8/R3K2R w KQ - 1 2")) {
        std::cerr << "FAIL black king-side or queen-side castling make/unmake\n";
        return 1;
    }
    std::cout << "PASS black king-side and queen-side castling make/unmake\n";

    const auto checkCastlingRightsAfterMove = [](
        const std::string& startFen, const std::string& uci, const std::string& expectedFen) {
        Position board(startFen);
        bool parsed = false;
        const Move move = Position::parseUciMove(uci, board, &parsed);
        if (!parsed || !board.isLegalMove(move)) return false;
        const auto undo = board.makeMove(move);
        const bool expected = board.fen() == expectedFen;
        board.unmakeMove(move, undo);
        return expected && board.fen() == startFen;
    };
    const std::string allCastlingRightsWhite = "r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1";
    const std::string allCastlingRightsBlack = "r3k2r/8/8/8/8/8/8/R3K2R b KQkq - 0 1";
    if (!checkCastlingRightsAfterMove(
            allCastlingRightsWhite, "a1a2", "r3k2r/8/8/8/8/8/R7/4K2R b Kkq - 1 1")
        || !checkCastlingRightsAfterMove(
            allCastlingRightsWhite, "h1h2", "r3k2r/8/8/8/8/8/7R/R3K3 b Qkq - 1 1")
        || !checkCastlingRightsAfterMove(
            allCastlingRightsBlack, "a8a7", "4k2r/r7/8/8/8/8/8/R3K2R w KQk - 1 2")
        || !checkCastlingRightsAfterMove(
            allCastlingRightsBlack, "h8h7", "r3k3/7r/8/8/8/8/8/R3K2R w KQq - 1 2")
        || !checkCastlingRightsAfterMove(
            allCastlingRightsWhite, "a1a8", "R3k2r/8/8/8/8/8/8/4K2R b Kk - 0 1")) {
        std::cerr << "FAIL castling rights were not cleared for a rook-corner move/capture\n";
        return 1;
    }
    std::cout << "PASS moving/capturing on all rook corners clears only the matching castling rights\n";
    expectPerft(engine, "position 3", position3, 4, 43238);
    expectPerft(engine, "position 4", position4, 3, 9467);
    expectPerft(engine, "position 5", position5, 3, 62379);
    expectPerft(engine, "position 6", position6, 3, 89890);

    Position position(start);
    const auto startHash = position.hash();
    bool parsed = false;
    const Move e2e4 = Position::parseUciMove("e2e4", position, &parsed);
    if (!parsed || !position.isLegalMove(e2e4)) {
        std::cerr << "FAIL UCI move parsing/legal test\n";
        return 1;
    }

    bool malformedSuffixParsed = false;
    (void)Position::parseUciMove("e2e4x", position, &malformedSuffixParsed);
    if (malformedSuffixParsed) {
        std::cerr << "FAIL UCI parser accepted an invalid promotion suffix\n";
        return 1;
    }

    constexpr char promotionSuffixes[] = {'q', 'r', 'b', 'n'};
    constexpr int promotionTypes[] = {QUEEN + 1, ROOK + 1, BISHOP + 1, KNIGHT + 1};
    Position promotion("4k3/P7/8/8/8/8/8/4K3 w - - 0 1");
    Position blackPromotion("4k3/8/8/8/8/8/p7/4K3 b - - 0 1");
    for (std::size_t i = 0; i < 4; ++i) {
        const char suffix = promotionSuffixes[i];
        const int expectedType = promotionTypes[i];

        std::string whiteUci = "a7a8";
        whiteUci += suffix;
        bool whiteParsed = false;
        const Move whiteMove = Position::parseUciMove(whiteUci, promotion, &whiteParsed);
        if (!whiteParsed || whiteMove.promotion != expectedType
            || Position::moveToUci(whiteMove) != whiteUci) {
            std::cerr << "FAIL UCI parser did not round-trip White promotion " << suffix << '\n';
            return 1;
        }

        std::string blackUci = "a2a1";
        blackUci += suffix;
        bool blackParsed = false;
        const Move blackMove = Position::parseUciMove(blackUci, blackPromotion, &blackParsed);
        if (!blackParsed || blackMove.promotion != expectedType
            || Position::moveToUci(blackMove) != blackUci) {
            std::cerr << "FAIL UCI parser did not round-trip Black promotion " << suffix << '\n';
            return 1;
        }
    }
    bool uppercasePromotionParsed = false;
    const Move uppercasePromotion = Position::parseUciMove("a7a8Q", promotion, &uppercasePromotionParsed);
    if (!uppercasePromotionParsed || uppercasePromotion.promotion != QUEEN + 1
        || Position::moveToUci(uppercasePromotion) != "a7a8q") {
        std::cerr << "FAIL UCI parser lost uppercase promotion-suffix support\n";
        return 1;
    }
    for (const std::string& invalidSuffix : {"p", "k", "x"}) {
        bool invalidSuffixParsed = false;
        (void)Position::parseUciMove("a7a8" + invalidSuffix, promotion, &invalidSuffixParsed);
        if (invalidSuffixParsed) {
            std::cerr << "FAIL UCI parser accepted invalid promotion suffix " << invalidSuffix << '\\n';
            return 1;
        }
    }
    std::cout << "PASS all four UCI promotions round-trip for White and Black\n";
    for (const Move& invalidSquares : {Move{255, 1, 0, 0}, Move{1, 64, 0, 0}, Move{1, 1, 0, 0}}) {
        bool rejected = false;
        try {
            (void)Position::moveToUci(invalidSquares);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        if (!rejected) {
            std::cerr << "FAIL moveToUci accepted invalid move squares\n";
            return 1;
        }
    }
    for (const int invalidPromotion : {PAWN + 1, KING + 1, 255}) {
        bool rejected = false;
        try {
            (void)Position::moveToUci(Move{48, 56, static_cast<std::uint8_t>(invalidPromotion), 0});
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        if (!rejected) {
            std::cerr << "FAIL moveToUci accepted invalid promotion code " << invalidPromotion << '\n';
            return 1;
        }
    }
    std::cout << "PASS UCI promotion suffix validation and safe formatting\n";

    Position parsedDoublePawn;
    bool doublePawnParsed = false;
    const Move doublePawnMove = Position::parseUciMove("e2e4", parsedDoublePawn, &doublePawnParsed);
    if (!doublePawnParsed) {
        std::cerr << "FAIL UCI parser did not return the generated double-pawn move\n";
        return 1;
    }
    const auto doublePawnUndo = parsedDoublePawn.makeMove(doublePawnMove);
    if (parsedDoublePawn.fen() != "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1") {
        std::cerr << "FAIL UCI parser did not preserve the generated double-pawn flag\n";
        return 1;
    }
    parsedDoublePawn.unmakeMove(doublePawnMove, doublePawnUndo);
    std::cout << "PASS UCI parser returns canonical move flags\n";

    const auto tacticalPromotions = promotion.pseudoMoves(true);
    int quietPromotionCount = 0;
    for (const Move& candidate : tacticalPromotions)
        if (candidate.from == 48 && candidate.to == 56 && candidate.promotion != 0)
            ++quietPromotionCount;
    if (quietPromotionCount != 4 || tacticalPromotions.size() != 4) {
        std::cerr << "FAIL captures-only generation omitted quiet promotions\n";
        return 1;
    }
    std::cout << "PASS captures-only generation includes all quiet promotions\n";

    Position errorReuse;
    std::string staleFenError = "stale error";
    if (!errorReuse.setFen(start, &staleFenError) || !staleFenError.empty()) {
        std::cerr << "FAIL successful FEN parse retained an old error message\n";
        return 1;
    }
    std::cout << "PASS successful FEN parse clears an old error message\n";

    Position validFenCounters("4k3/8/8/8/8/8/8/4K3 w - - 23 17");
    if (validFenCounters.halfmoveClock() != 23 || validFenCounters.fullmoveNumber() != 17) {
        std::cerr << "FAIL FEN parser rejected valid move counters\n";
        return 1;
    }
    Position maximumHalfmove("4k3/8/8/8/8/8/8/4K3 w - - 2147483647 1");
    if (maximumHalfmove.repetitionCount() != 1) {
        std::cerr << "FAIL maximum FEN halfmove clock caused an invalid repetition count\n";
        return 1;
    }
    std::cout << "PASS repetition count handles the maximum FEN halfmove clock\n";

    Position maximumCounters("4k3/8/8/8/8/8/8/4K3 b - - 2147483647 2147483647");
    bool maximumMoveParsed = false;
    const Move maximumClockMove = Position::parseUciMove("e8e7", maximumCounters, &maximumMoveParsed);
    if (!maximumMoveParsed || !maximumCounters.isLegalMove(maximumClockMove)) {
        std::cerr << "FAIL maximum FEN counters move setup\n";
        return 1;
    }
    const Position::Undo maximumClockUndo = maximumCounters.makeMove(maximumClockMove);
    if (maximumCounters.halfmoveClock() != 2147483647
        || maximumCounters.fullmoveNumber() != 2147483647) {
        std::cerr << "FAIL FEN counters overflowed at their maximum value\n";
        return 1;
    }
    maximumCounters.unmakeMove(maximumClockMove, maximumClockUndo);
    if (maximumCounters.halfmoveClock() != 2147483647
        || maximumCounters.fullmoveNumber() != 2147483647) {
        std::cerr << "FAIL undo did not restore maximum FEN counters\n";
        return 1;
    }
    std::cout << "PASS maximum FEN counters remain safe through make/unmake\n";

    const std::string counterFen = "4k3/8/8/8/8/8/8/4K3 w - - ";
    expectRejectedFen(counterFen + "23tail 17", "trailing text in halfmove");
    expectRejectedFen(counterFen + "23 17tail", "trailing text in fullmove");
    expectRejectedFen(counterFen + "-1 17", "negative halfmove");
    expectRejectedFen(counterFen + "23 0", "zero fullmove");
    expectRejectedFen(counterFen + "999999999999999999999 17", "halfmove overflow");
    expectRejectedFen(counterFen + "23 999999999999999999999", "fullmove overflow");
    std::cout << "PASS strict FEN move-counter validation\n";

    expectRejectedFen("4k3/8/8/8/8/8/8/4K3 w - - 0 1 extra", "seventh FEN field");
    std::cout << "PASS FEN field count validation\n";

    expectRejectedFen("4k3/8/8/8/8/8/8/4K3 w invalid - 0 1", "invalid castling field");
    expectRejectedFen("4k3/8/8/8/8/8/8/4K3 w KK - 0 1", "duplicate white king-side castling right");
    expectRejectedFen("4k3/8/8/8/8/8/8/4K3 b qq - 0 1", "duplicate black queen-side castling right");
    std::cout << "PASS invalid FEN preserves previous board and hash state\n";
    std::cout << "PASS duplicate castling rights are rejected\n";
    const auto pawnHashBefore = position.pawnHash();
    const auto undo = position.makeMove(e2e4);
    if (position.fen() != "rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1") {
        std::cerr << "FAIL FEN after e2e4: " << position.fen() << '\n';
        return 1;
    }
    position.unmakeMove(e2e4, undo);
    if (position.hash() != startHash || position.pawnHash() != pawnHashBefore) {
        std::cerr << "FAIL hash restoration\n";
        return 1;
    }
    std::cout << "PASS move/hash restoration\n";

    // Undo restores a moved king through addPiece, without a separate saved square.
    Position kingMove("4k3/8/8/8/8/8/8/4K3 w - - 0 1");
    const std::string kingFen = kingMove.fen();
    const auto kingHash = kingMove.hash();
    bool kingParsed = false;
    const Move e1d1 = Position::parseUciMove("e1d1", kingMove, &kingParsed);
    if (!kingParsed || !kingMove.isLegalMove(e1d1)) {
        std::cerr << "FAIL king move setup\n";
        return 1;
    }
    const auto kingUndo = kingMove.makeMove(e1d1);
    if (kingMove.kingSquare(WHITE) != 3) {
        std::cerr << "FAIL king square after king move\n";
        return 1;
    }
    kingMove.unmakeMove(e1d1, kingUndo);
    if (kingMove.kingSquare(WHITE) != 4 || kingMove.fen() != kingFen || kingMove.hash() != kingHash) {
        std::cerr << "FAIL king square/hash/FEN restoration\n";
        return 1;
    }
    std::cout << "PASS king move undo restoration\n";

    // Repetition inside a speculative search line: makeMove records every node on
    // the current branch, and unmakeMove must remove it before another branch.
    Position repetition(start);
    struct MoveUndo { Move move; Position::Undo undo; };
    std::vector<MoveUndo> actualLine;
    std::vector<MoveUndo> speculativeLine;
    auto playForHistory = [](Position& pos, const char* uci, std::vector<MoveUndo>& line) {
        bool parsed = false;
        const Move move = Position::parseUciMove(uci, pos, &parsed);
        if (!parsed || !pos.isLegalMove(move)) return false;
        line.push_back({move, pos.makeMove(move)});
        return true;
    };
    const char* knightCycle[] = {"g1f3", "g8f6", "f3g1", "f6g8"};
    for (const char* uci : knightCycle) {
        if (!playForHistory(repetition, uci, actualLine)) {
            std::cerr << "FAIL repetition setup: illegal move " << uci << '\n';
            return 1;
        }
    }
    if (repetition.repetitionCount() != 2) {
        std::cerr << "FAIL repetition setup: first return should be occurrence 2, got "
                  << repetition.repetitionCount() << '\n';
        return 1;
    }
    // Null-move pruning is synthetic: it must not advance the 50-move clock
    // or allow repetitions from an illegal "pass" branch to score as real draws.
    const int halfmoveBeforeNull = repetition.halfmoveClock();
    const std::string fenBeforeNull = repetition.fen();
    const auto hashBeforeNull = repetition.hash();
    const auto expectRejectedNullUndo = [&](const Position::Undo& undo, const char* label) {
        const std::string beforeFen = repetition.fen();
        const std::uint64_t beforeHash = repetition.hash();
        const std::uint64_t beforePawnHash = repetition.pawnHash();
        const int beforeRepetitions = repetition.repetitionCount();
        bool rejected = false;
        try {
            repetition.unmakeNullMove(undo);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        if (!rejected || repetition.fen() != beforeFen || repetition.hash() != beforeHash
            || repetition.pawnHash() != beforePawnHash
            || repetition.repetitionCount() != beforeRepetitions) {
            std::cerr << "FAIL invalid null-move undo changed position: " << label << '\n';
            std::exit(1);
        }
    };
    Position::Undo invalidNullUndo;
    expectRejectedNullUndo(invalidNullUndo, "default undo token");

    // Normal moves can occur inside a hypothetical null-move search branch,
    // but their Undo tokens must never be accepted by unmakeNullMove().
    Position nestedNullUndo;
    Position::Undo nestedNullToken;
    nestedNullUndo.makeNullMove(nestedNullToken);
    bool nestedMoveParsed = false;
    const Move nestedBlackMove = Position::parseUciMove("e7e5", nestedNullUndo, &nestedMoveParsed);
    if (!nestedMoveParsed) {
        std::cerr << "FAIL nested null-move Undo test could not parse e7e5" << std::endl;
        return 1;
    }
    const Position::Undo nestedMoveToken = nestedNullUndo.makeMove(nestedBlackMove);
    const std::string nestedBeforeFen = nestedNullUndo.fen();
    const std::uint64_t nestedBeforeHash = nestedNullUndo.hash();
    bool wrongNullUndoRejected = false;
    try {
        nestedNullUndo.unmakeNullMove(nestedMoveToken);
    } catch (const std::invalid_argument&) {
        wrongNullUndoRejected = true;
    }
    if (!wrongNullUndoRejected || nestedNullUndo.fen() != nestedBeforeFen
        || nestedNullUndo.hash() != nestedBeforeHash) {
        std::cerr << "FAIL normal move Undo was accepted by unmakeNullMove" << std::endl;
        return 1;
    }
    nestedNullUndo.unmakeMove(nestedBlackMove, nestedMoveToken);
    nestedNullUndo.unmakeNullMove(nestedNullToken);

    // Reusing a previously populated normal Undo object for makeNullMove()
    // must also change its kind, so unmakeMove() cannot mistake it for the old move.
    Position reusedTokenPosition;
    bool reusedMoveParsed = false;
    const Move reusedMove = Position::parseUciMove("e2e4", reusedTokenPosition, &reusedMoveParsed);
    if (!reusedMoveParsed) {
        std::cerr << "FAIL reused Undo test could not parse e2e4" << std::endl;
        return 1;
    }
    Position::Undo reusedToken = reusedTokenPosition.makeMove(reusedMove);
    reusedTokenPosition.unmakeMove(reusedMove, reusedToken);
    reusedTokenPosition.makeNullMove(reusedToken);
    const std::string reusedNullFen = reusedTokenPosition.fen();
    bool wrongMoveUndoRejected = false;
    try {
        reusedTokenPosition.unmakeMove(reusedMove, reusedToken);
    } catch (const std::invalid_argument&) {
        wrongMoveUndoRejected = true;
    }
    if (!wrongMoveUndoRejected || reusedTokenPosition.fen() != reusedNullFen) {
        std::cerr << "FAIL null-move Undo was accepted by unmakeMove after token reuse" << std::endl;
        return 1;
    }
    reusedTokenPosition.unmakeNullMove(reusedToken);
    std::cout << "PASS normal and null-move Undo tokens cannot be interchanged" << std::endl;

    // The repetition hash omits an uncapturable en-passant right. A null-move
    // undo from the otherwise identical no-EP position must not be reusable here.
    Position noEpNull("4k3/8/8/4p3/8/8/8/4K1N1 w - - 0 1");
    Position withEpNull("4k3/8/8/4p3/8/8/8/4K1N1 w - e6 0 1");
    if (noEpNull.hash() != withEpNull.hash()) {
        std::cerr << "FAIL null-undo setup expected equal hashes without a legal EP capture" << std::endl;
        return 1;
    }
    Position::Undo foreignNullUndo;
    Position::Undo ownEpNullUndo;
    noEpNull.makeNullMove(foreignNullUndo);
    withEpNull.makeNullMove(ownEpNullUndo);
    if (noEpNull.hash() != withEpNull.hash()) {
        std::cerr << "FAIL null-undo setup did not produce equal post-null hashes" << std::endl;
        return 1;
    }
    bool foreignNullRejected = false;
    const std::string withEpNullFen = withEpNull.fen();
    try {
        withEpNull.unmakeNullMove(foreignNullUndo);
    } catch (const std::invalid_argument&) {
        foreignNullRejected = true;
    }
    if (!foreignNullRejected || withEpNull.fen() != withEpNullFen) {
        std::cerr << "FAIL null-move undo token from a different EP state was accepted" << std::endl;
        return 1;
    }
    withEpNull.unmakeNullMove(ownEpNullUndo);
    noEpNull.unmakeNullMove(foreignNullUndo);
    std::cout << "PASS null-move undo tokens reject identical hashes from different FEN states" << std::endl;

    Position::Undo nullUndo;
    repetition.makeNullMove(nullUndo);
    if (repetition.halfmoveClock() != halfmoveBeforeNull || repetition.repetitionCount() != 0) {
        std::cerr << "FAIL null move changed real-game draw state\n";
        return 1;
    }
    std::vector<MoveUndo> nullBranch;
    if (!playForHistory(repetition, "e7e5", nullBranch) || repetition.repetitionCount() != 0) {
        std::cerr << "FAIL repetition was counted inside a null-move search branch\n";
        return 1;
    }
    expectRejectedNullUndo(nullUndo, "position changed after null move");
    for (auto it = nullBranch.rbegin(); it != nullBranch.rend(); ++it)
        repetition.unmakeMove(it->move, it->undo);
    repetition.unmakeNullMove(nullUndo);
    if (repetition.halfmoveClock() != halfmoveBeforeNull || repetition.repetitionCount() != 2
        || repetition.fen() != fenBeforeNull || repetition.hash() != hashBeforeNull) {
        std::cerr << "FAIL null-move rollback did not restore the original position\n";
        return 1;
    }
    expectRejectedNullUndo(nullUndo, "reused null-move undo token");
    std::cout << "PASS synthetic null moves do not affect repetition or 50-move history\n";
    std::cout << "PASS invalid null-move undo tokens are rejected without mutation\n";

    for (const char* uci : knightCycle) {
        if (!playForHistory(repetition, uci, speculativeLine)) {
            std::cerr << "FAIL speculative repetition line: illegal move " << uci << '\n';
            return 1;
        }
    }
    if (repetition.repetitionCount() != 3) {
        std::cerr << "FAIL speculative line should reach third occurrence, got "
                  << repetition.repetitionCount() << '\n';
        return 1;
    }
    for (auto it = speculativeLine.rbegin(); it != speculativeLine.rend(); ++it)
        repetition.unmakeMove(it->move, it->undo);
    if (repetition.repetitionCount() != 2) {
        std::cerr << "FAIL speculative branch history was not removed by unmakeMove\n";
        return 1;
    }
    for (auto it = actualLine.rbegin(); it != actualLine.rend(); ++it)
        repetition.unmakeMove(it->move, it->undo);
    if (repetition.repetitionCount() != 1) {
        std::cerr << "FAIL repetition history did not return to the initial position\n";
        return 1;
    }
    std::cout << "PASS threefold repetition in speculative line and history rollback\n";

    Position walk(start);
    std::vector<MoveUndo> played;
    std::uint64_t randomState = 0x4d595df4d0f33173ULL;
    for (int ply = 0; ply < 120; ++ply) {
        auto legal = walk.legalMoves();
        if (legal.empty()) break;
        randomState ^= randomState << 13;
        randomState ^= randomState >> 7;
        randomState ^= randomState << 17;
        const Move move = legal[randomState % legal.size()];
        const auto undoMove = walk.makeMove(move);
        played.push_back({move, undoMove});
        Position rebuilt(walk.fen());
        if (walk.hash() != rebuilt.hash() || walk.pawnHash() != rebuilt.pawnHash()) {
            std::cerr << "FAIL incremental Zobrist key mismatch after " << ply + 1 << " plies\n";
            return 1;
        }
    }
    for (auto it = played.rbegin(); it != played.rend(); ++it) {
        walk.unmakeMove(it->move, it->undo);
        Position rebuilt(walk.fen());
        if (walk.hash() != rebuilt.hash() || walk.pawnHash() != rebuilt.pawnHash()) {
            std::cerr << "FAIL incremental Zobrist restoration mismatch while unmaking\n";
            return 1;
        }
    }
    std::cout << "PASS incremental full/pawn Zobrist keys across deterministic play and undo\n";

    Position sameColorBishops("4k3/8/8/8/8/4B3/8/2B1K3 w - - 0 1");
    Position oppositeColorBishops("4k3/8/8/8/8/5B2/8/2B1K3 w - - 0 1");
    if (!sameColorBishops.isInsufficientMaterial() || oppositeColorBishops.isInsufficientMaterial()) {
        std::cerr << "FAIL bishop-only material classification\n";
        return 1;
    }
    std::cout << "PASS same-color bishop dead-position detection\n";

    // An en-passant target belongs in the repetition key only when a legal capture exists.
    Position noEpCapture("rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq - 0 1");
    Position irrelevantEp("rnbqkbnr/pppppppp/8/8/4P3/8/PPPP1PPP/RNBQKBNR b KQkq e3 0 1");
    if (noEpCapture.hash() != irrelevantEp.hash()) {
        std::cerr << "FAIL uncapturable en-passant target changed the repetition key\n";
        return 1;
    }

    Position legalEp("k7/8/8/3pP3/8/8/8/4K3 w - d6 0 1");
    Position legalEpAbsent("k7/8/8/3pP3/8/8/8/4K3 w - - 0 1");
    if (legalEp.hash() == legalEpAbsent.hash()) {
        std::cerr << "FAIL legal en-passant right was omitted from the repetition key\n";
        return 1;
    }
    bool epParsed = false;
    const Move epMove = Position::parseUciMove("e5d6", legalEp, &epParsed);
    if (!epParsed || !legalEp.isLegalMove(epMove)) {
        std::cerr << "FAIL legal en-passant move setup\n";
        return 1;
    }

    // The pawn is pinned on the e-file: e5xd6 en-passant would expose its king to the rook.
    Position pinnedEp("k3r3/8/8/3pP3/8/8/8/4K3 w - d6 0 1");
    Position pinnedEpAbsent("k3r3/8/8/3pP3/8/8/8/4K3 w - - 0 1");
    if (pinnedEp.hash() != pinnedEpAbsent.hash() || pinnedEp.isLegalMove(epMove)) {
        std::cerr << "FAIL pinned en-passant right was treated as a legal capture\n";
        return 1;
    }

    // Black's en-passant capture uses the mirrored target rank and captured-pawn square.
    Position blackLegalEp("4k3/8/8/8/3Pp3/8/8/4K3 b - d3 0 1");
    Position blackLegalEpAbsent("4k3/8/8/8/3Pp3/8/8/4K3 b - - 0 1");
    bool blackEpParsed = false;
    const Move blackEpMove = Position::parseUciMove("e4d3", blackLegalEp, &blackEpParsed);
    if (blackLegalEp.hash() == blackLegalEpAbsent.hash()
        || !blackEpParsed || !blackLegalEp.isLegalMove(blackEpMove)) {
        std::cerr << "FAIL Black en-passant target or capture was not recognized\n";
        return 1;
    }
    const auto blackEpUndo = blackLegalEp.makeMove(blackEpMove);
    if (blackLegalEp.fen() != "4k3/8/8/8/8/3p4/8/4K3 w - - 0 2") {
        std::cerr << "FAIL Black en-passant capture removed the wrong pawn square\n";
        return 1;
    }
    blackLegalEp.unmakeMove(blackEpMove, blackEpUndo);
    std::cout << "PASS Black en-passant hashing, legality and make/unmake\n";
    // FEN must describe the actual double-pawn move behind the EP target.
    expectRejectedFen("4k3/8/8/4p3/8/8/8/4K3 w - e5 0 1", "wrong en-passant target rank");
    expectRejectedFen("4k3/8/8/8/8/8/8/4K3 w - e6 0 1", "missing double-pushed pawn");
    expectRejectedFen("4k3/8/8/4n3/8/8/8/4K3 w - e6 0 1", "wrong captured piece");
    expectRejectedFen("4k3/8/4N3/4p3/8/8/8/4K3 w - e6 0 1", "occupied en-passant target");
    expectRejectedFen("4k3/4N3/8/4p3/8/8/8/4K3 w - e6 0 1", "occupied pawn origin");
    expectRejectedFen("4k3/8/8/4P3/8/8/8/4K3 b - e4 0 1", "wrong en-passant rank for Black");
    expectRejectedFen("4k3/8/8/8/8/8/8/K34 w - - 0 1", "adjacent empty-square counts in placement");

    Position validEpWithoutCapturer("4k3/8/8/4p3/8/8/8/4K3 w - e6 0 1");
    if (validEpWithoutCapturer.fen() != "4k3/8/8/4p3/8/8/8/4K3 w - e6 0 1") {
        std::cerr << "FAIL valid en-passant target without adjacent capturer was rejected\n";
        return 1;
    }

    // Reload a position with a capturable en-passant right and compare both hashes
    // against the same position built incrementally by a legal double-pawn move.
    Position enPassantStart("4k3/3p4/8/4P3/8/8/8/4K3 b - - 0 1");
    bool doublePushParsed = false;
    const Move doublePush = Position::parseUciMove("d7d5", enPassantStart, &doublePushParsed);
    if (!doublePushParsed) {
        std::cerr << "FAIL en-passant hash test could not parse d7d5\n";
        return 1;
    }
    const auto doublePushUndo = enPassantStart.makeMove(doublePush);
    Position reloadedEnPassant(enPassantStart.fen());
    if (reloadedEnPassant.hash() != enPassantStart.hash()
        || reloadedEnPassant.pawnHash() != enPassantStart.pawnHash()) {
        std::cerr << "FAIL FEN reload changed hashes for a legal en-passant right\n";
        return 1;
    }
    enPassantStart.unmakeMove(doublePush, doublePushUndo);

    Position castlingStart("r3k2r/8/8/8/8/8/8/R3K2R w KQkq - 0 1");
    bool rookMoveParsed = false;
    const Move rookMove = Position::parseUciMove("a1a2", castlingStart, &rookMoveParsed);
    if (!rookMoveParsed) {
        std::cerr << "FAIL castling-right hash test could not parse a1a2\n";
        return 1;
    }
    const auto rookMoveUndo = castlingStart.makeMove(rookMove);
    Position reloadedCastling(castlingStart.fen());
    if (reloadedCastling.hash() != castlingStart.hash()
        || reloadedCastling.pawnHash() != castlingStart.pawnHash()) {
        std::cerr << "FAIL FEN reload changed hashes after castling rights changed\n";
        return 1;
    }
    castlingStart.unmakeMove(rookMove, rookMoveUndo);
    std::cout << "PASS FEN reload preserves piece, pawn, side, castling and en-passant hashes\n";

    std::cout << "PASS en-passant FEN validates double-pawn state\n";
    std::cout << "PASS en-passant hashing respects actual legal captures\n";
    return 0;
}
