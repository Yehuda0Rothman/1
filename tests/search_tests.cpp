#include "v32_engine.hpp"

#include <iostream>
#include <string>

using namespace v32;

int main() {
    Engine engine(16);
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
    return 0;
}
