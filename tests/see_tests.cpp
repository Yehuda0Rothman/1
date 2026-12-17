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
    const std::uint64_t beforePawnHash = position.pawnHash();
    const int actual = staticExchangeEvaluation(position, move);
    if (position.fen() != beforeFen || position.hash() != beforeHash
        || position.pawnHash() != beforePawnHash) {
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
    const std::uint64_t malformedPawnHash = malformedInput.pawnHash();
    const Move malformedMoves[] = {
        Move{255, 1, 0, 0},
        Move{1, 64, 0, 0},
        Move{1, 18, 255, 0},
        Move{1, 0, 0, 2},
        Move{1, 18, KNIGHT + 1, 0}, // a knight cannot promote
        Move{12, 20, QUEEN + 1, 0}, // e2-e3 is not a promotion
    };
    for (const Move& move : malformedMoves) {
        if (staticExchangeEvaluation(malformedInput, move) != 0) {
            std::cerr << "FAIL SEE did not safely reject malformed move input\n";
            return 1;
        }
    }
    if (malformedInput.fen() != malformedFen || malformedInput.hash() != malformedHash
        || malformedInput.pawnHash() != malformedPawnHash) {
        std::cerr << "FAIL malformed SEE input changed the position\n";
        return 1;
    }
    std::cout << "PASS SEE safely rejects malformed external moves\n";

    Position ownPieceCapture("4k3/8/8/3N4/4P3/8/8/4K3 w - - 0 1");
    if (staticExchangeEvaluation(ownPieceCapture, Move{28, 35, 0, 0}) != 0) {
        std::cerr << "FAIL SEE treated a friendly piece as a capture target\n";
        return 1;
    }
    Position wrongSideCapture("4k3/8/8/3p4/4P3/8/8/4K3 w - - 0 1");
    if (staticExchangeEvaluation(wrongSideCapture, Move{35, 28, 0, 0}) != 0) {
        std::cerr << "FAIL SEE accepted a move by the side that is not to move\n";
        return 1;
    }
    Position falseEnPassant("4k3/8/8/3nP3/8/8/8/4K3 w - - 0 1");
    if (staticExchangeEvaluation(falseEnPassant, Move{36, 43, 0, 3}) != 0) {
        std::cerr << "FAIL SEE accepted an en-passant flag without an en-passant pawn\n";
        return 1;
    }
    Position occupiedEnPassant("4k3/8/3q4/3pP3/8/8/8/4K3 w - - 0 1");
    if (staticExchangeEvaluation(occupiedEnPassant, Move{36, 43, 0, 3}) != 0) {
        std::cerr << "FAIL SEE accepted an en-passant capture onto an occupied square\n";
        return 1;
    }
    std::cout << "PASS SEE rejects friendly captures, wrong-side moves and forged special flags\n";

    expectSee("undefended queen", "7k/8/8/8/4q3/8/8/4R1K1 w - - 0 1", "e1e4", 950);
    expectSee("rook loses to rook recapture", "k3r3/8/8/8/4p3/8/8/4R1K1 w - - 0 1", "e1e4", -400);
    expectSee("pawn wins queen despite pawn recapture", "7k/8/8/3p4/4q3/3P4/8/6K1 w - - 0 1", "d3e4", 850);
    expectSee("en passant opens rook recapture", "3r3k/8/8/3pP3/8/8/8/7K w - d6 0 1", "e5d6", 0);
    expectSee("Black en passant captures the pawn behind the target", "4k3/8/8/8/3Pp3/8/8/4K3 b - d3 0 1", "e4d3", 100);
    expectSee("capture promotion", "7r/6P1/6k1/8/8/8/8/7K w - - 0 1", "g7h8q", 1350);
    expectSee("Black capture promotion", "4k3/8/8/8/8/8/6p1/4K2R b - - 0 1", "g2h1q", 1350);

    const std::string whiteQuietPromotionFen = "4k3/P7/8/8/8/8/8/4K3 w - - 0 1";
    const std::string blackQuietPromotionFen = "4k3/8/8/8/8/8/p7/4K3 b - - 0 1";
    expectSee("White quiet queen promotion gain", whiteQuietPromotionFen, "a7a8q", 850);
    expectSee("White quiet rook promotion gain", whiteQuietPromotionFen, "a7a8r", 400);
    expectSee("White quiet bishop promotion gain", whiteQuietPromotionFen, "a7a8b", 235);
    expectSee("White quiet knight promotion gain", whiteQuietPromotionFen, "a7a8n", 220);
    expectSee("Black quiet queen promotion gain", blackQuietPromotionFen, "a2a1q", 850);
    expectSee("Black quiet rook promotion gain", blackQuietPromotionFen, "a2a1r", 400);
    expectSee("Black quiet bishop promotion gain", blackQuietPromotionFen, "a2a1b", 235);
    expectSee("Black quiet knight promotion gain", blackQuietPromotionFen, "a2a1n", 220);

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
