#include "v32_engine.hpp"

#include <algorithm>
#include <charconv>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace {

using namespace v32;

int asInt(const std::string& value, int fallback = 0) {
    int parsed = fallback;
    const auto result = std::from_chars(value.data(), value.data() + value.size(), parsed);
    return result.ec == std::errc{} ? parsed : fallback;
}

void printUciScore(int score) {
    if (score > MATE_SCORE - MAX_PLY) {
        const int plies = MATE_SCORE - score;
        const int moves = (plies + 1) / 2;
        std::cout << "score mate " << moves;
    } else if (score < -MATE_SCORE + MAX_PLY) {
        const int plies = MATE_SCORE + score;
        const int moves = -((plies + 1) / 2);
        std::cout << "score mate " << moves;
    } else {
        std::cout << "score cp " << score;
    }
}

void printPerft(Engine& engine, Position& position, int depth) {
    const auto begin = std::chrono::steady_clock::now();
    const std::uint64_t nodes = engine.perft(position, depth);
    const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - begin).count();
    std::cout << "Nodes searched: " << nodes << "\nTime: " << elapsed << " ms\n" << std::flush;
}

} // namespace

int main() {
    using namespace v32;
    Engine engine(64);
    Position position;
    std::thread searchThread;
    auto stopAndJoin = [&]() {
        if (searchThread.joinable()) {
            engine.requestStop();
            searchThread.join();
        }
    };

    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream input(line);
        std::string command;
        input >> command;
        if (command.empty()) continue;

        if (command == "uci") {
            std::cout << "id name V32 Native C++\nid author V32 project\n"
                      << "option name Hash type spin default 64 min 1 max 2048\n"
                      << "uciok\n" << std::flush;
        } else if (command == "isready") {
            std::cout << "readyok\n" << std::flush;
        } else if (command == "quit") {
            stopAndJoin();
            break;
        } else if (command == "stop") {
            stopAndJoin();
        } else if (command == "ucinewgame") {
            stopAndJoin();
            engine.clearHash();
            position = Position();
        } else if (command == "setoption") {
            stopAndJoin();
            std::string setting;
            std::getline(input, setting);
            const auto first = setting.find_first_not_of(" \t");
            if (first != std::string::npos) setting.erase(0, first);
            if (setting.rfind("name ", 0) == 0) setting.erase(0, 5);
            const auto valuePos = setting.find(" value ");
            const std::string name = valuePos == std::string::npos ? setting : setting.substr(0, valuePos);
            const std::string value = valuePos == std::string::npos ? "" : setting.substr(valuePos + 7);
            if (name == "Hash") {
                engine.setHashSize(static_cast<std::size_t>(std::clamp(asInt(value, 64), 1, 2048)));
            }
        } else if (command == "position") {
            stopAndJoin();
            std::string mode;
            input >> mode;
            std::string fen;
            if (mode == "startpos") fen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
            else if (mode == "fen") {
                std::string token;
                for (int i = 0; i < 6 && input >> token; ++i) fen += (i ? " " : "") + token;
            }
            if (!fen.empty()) {
                std::string error;
                if (!position.setFen(fen, &error)) {
                    std::cout << "info string invalid FEN: " << error << "\n" << std::flush;
                    continue;
                }
            }
            std::string token;
            if (input >> token && token == "moves") {
                while (input >> token) {
                    bool parsed = false;
                    const Move wanted = Position::parseUciMove(token, position, &parsed);
                    if (!parsed) { std::cout << "info string illegal move in position command: " << token << "\n"; break; }
                    if (!position.isLegalMove(wanted)) {
                        std::cout << "info string rejected illegal move: " << token << "\n";
                        break;
                    }
                    position.makeMove(wanted);
                }
            }
        } else if (command == "go") {
            stopAndJoin();
            std::vector<std::string> tokens;
            std::string token;
            while (input >> token) tokens.push_back(token);
            if (tokens.size() >= 2 && tokens[0] == "perft") {
                printPerft(engine, position, std::clamp(asInt(tokens[1], 1), 0, 12));
                continue;
            }
            SearchLimits limits;
            for (std::size_t i = 0; i + 1 < tokens.size(); ++i) {
                if (tokens[i] == "depth") limits.depth = std::clamp(asInt(tokens[i + 1], 8), 1, 64);
                else if (tokens[i] == "movetime") limits.moveTimeMs = std::max(1, asInt(tokens[i + 1], 1000));
                else if (tokens[i] == "nodes") limits.nodeLimit = static_cast<std::uint64_t>(std::max(1, asInt(tokens[i + 1], 100000)));
            }
            engine.resetStop();
            Position searchPosition = position;
            searchThread = std::thread([&engine, searchPosition = std::move(searchPosition), limits]() mutable {
                const SearchResult result = engine.search(std::move(searchPosition), limits);
                std::cout << "info depth " << result.depth << " nodes " << result.nodes << " time " << result.timeMs << ' ';
                printUciScore(result.score);
                if (result.hasMove) std::cout << " pv " << Position::moveToUci(result.bestMove);
                std::cout << "\nbestmove " << (result.hasMove ? Position::moveToUci(result.bestMove) : "0000") << "\n" << std::flush;
            });
        } else if (command == "d") {
            std::cout << "info string fen " << position.fen() << "\n" << std::flush;
        }
    }
    stopAndJoin();
    return 0;
}
