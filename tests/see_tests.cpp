#include "v32_engine.hpp"

#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <string>

using namespace v32;

void expectSee(const std::string& label, const std::string& fen,
               const std::string& uci, int expected) {
    Position position(fen);
    bool parsed = false;
    const Move move = Position::parseUciMove(uci, position, &parsed);
    if (!parsed) {
        std::cerr << "FAIL " << label << ": could not parse " << uci << '\n';
        std::exit(1);
    }
    const std::string beforeFen = position.fen();
    const std::uint64_t beforeHash = position.hash();
    const int actual = staticExchangeEvaluation(position, move);
    if (position.fen() != beforeFen || position.hash() != beforeHash) {
        std::cerr << "FAIL " << label << ": SEE changed the source position\n";
        std::exit(1);
    }
    if (actual != expected) {
        std::cerr << "FAIL " << label << ": expected " << expected
                  << ", got " << actual << '\n';
        std::exit(1);
    }
    std::cout << "PASS " << label << " = " << actual << '\n';
}

int main() {
    Position malformedInput;
    const std::string malformedFen = malformedInput.fen();
    const std::uint64_t malformedHash = malformedInput.hash();
    const Move malformedMoves[] = {
        Move{255, 1, 0, 0},
        Move{1, 64, 0, 0},
        Move{1, 18, 255, 0},
        Move{1, 0, 0, 2},
    };
    for (const Move& move : malformedMoves) {
        if (staticExchangeEvaluation(malformedInput, move) != 0) {
            std::cerr << "FAIL SEE did not safely reject malformed move input\\n";
            return 1;
        }
    }
    if (malformedInput.fen() != malformedFen || malformedInput.hash() != malformedHash) {
        std::cerr << "FAIL malformed SEE input changed the position\\n";
        return 1;
    }
    std::cout << "PASS SEE safely rejects malformed external moves\\n";

    expectSee("undefended queen", "7k/8/8/8/4q3/8/8/4R1K1 w - - 0 1", "e1e4", 950);
    expectSee("rook loses to rook recapture", "k3r3/8/8/8/4p3/8/8/4R1K1 w - - 0 1", "e1e4", -400);
    expectSee("pawn wins queen despite pawn recapture", "7k/8/8/3p4/4q3/3P4/8/6K1 w - - 0 1", "d3e4", 850);
    expectSee("en passant opens rook recapture", "3r3k/8/8/3pP3/8/8/8/7K w - d6 0 1", "e5d6", 0);
    expectSee("capture promotion", "7r/6P1/6k1/8/8/8/8/7K w - - 0 1", "g7h8q", 1350);

    Position stalemate("7k/5Q2/6K1/8/8/8/8/8 b - - 0 1");
    Engine engine(2);
    SearchLimits limits;
    limits.depth = 4;
    const SearchResult result = engine.search(stalemate, limits);
    if (result.hasMove || result.score != 0) {
        std::cerr << "FAIL root stalemate should be a draw\n";
        return 1;
    }
    std::cout << "PASS root stalemate = draw\n";
    return 0;
}
