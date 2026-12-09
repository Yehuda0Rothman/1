#include "v32_engine.hpp"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using namespace v32;

int asInt(const std::string& value, int fallback = 0) {
    int parsed = fallback;
    const auto result = std::from_chars(value.data(), value.data() + value.size(), parsed);
    return result.ec == std::errc{} && result.ptr == value.data() + value.size() ? parsed : fallback;
}

void printUciScore(int score) {
    const int magnitude = score < 0 ? -score : score;
    if (magnitude > MATE_SCORE_THRESHOLD) {
        const int plies = MATE_SCORE - magnitude;
        const int sign = score < 0 ? -1 : 1;
        const int moves = sign * ((plies + 1) / 2);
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
    Engine engine(DEFAULT_INTERFACE_HASH_MB);
    Position position;
    std::thread searchThread;
    auto stopAndJoin = [&]() {
        if (!searchThread.joinable()) return;
        engine.requestStop();
        searchThread.join();
    };

    std::string line;
    while (std::getline(std::cin, line)) {
        std::istringstream input(line);
        std::string command;
        input >> command;
        if (command.empty()) continue;

        if (command == "uci") {
            std::cout << "id name " << engine.name() << " C++\nid author V32 project\n"
                      << "option name Hash type spin default " << DEFAULT_INTERFACE_HASH_MB
                      << " min 1 max " << MAX_UCI_HASH_MB << "\n"
                      << "uciok\n" << std::flush;
        } else if (command == "isready") {
            std::cout << "readyok\n" << std::flush;
        } else if (command == "quit") {
            break;
        } else if (command == "stop") {
            stopAndJoin();
        } else if (command == "ucinewgame") {
            stopAndJoin();
            engine.newGame();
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
                engine.setHashSize(static_cast<std::size_t>(
                    std::clamp(asInt(value, static_cast<int>(DEFAULT_INTERFACE_HASH_MB)),
                               1, MAX_UCI_HASH_MB)));
            }
        } else if (command == "position") {
            stopAndJoin();
            std::string mode;
            if (!(input >> mode)) {
                std::cout << "info string invalid position command: missing startpos or fen\n" << std::flush;
                continue;
            }

            // Build the requested position separately. A bad token must not leave
            // the live board half-updated by the legal prefix of a move sequence.
            Position nextPosition;
            if (mode == "fen") {
                std::string fen, field;
                bool completeFen = true;
                for (int i = 0; i < 6; ++i) {
                    if (!(input >> field)) {
                        completeFen = false;
                        break;
                    }
                    if (i) fen.push_back(' ');
                    fen += field;
                }
                if (!completeFen) {
                    std::cout << "info string invalid FEN: expected six fields\n" << std::flush;
                    continue;
                }
                std::string error;
                if (!nextPosition.setFen(fen, &error)) {
                    std::cout << "info string invalid FEN: " << error << "\n" << std::flush;
                    continue;
                }
            } else if (mode != "startpos") {
                std::cout << "info string invalid position mode: " << mode << "\n" << std::flush;
                continue;
            }

            std::string section;
            if (input >> section) {
                if (section != "moves") {
                    std::cout << "info string unexpected position argument: " << section << "\n" << std::flush;
                    continue;
                }
                std::string token;
                bool validSequence = true;
                while (input >> token) {
                    bool parsed = false;
                    const Move wanted = Position::parseUciMove(token, nextPosition, &parsed);
                    if (!parsed) {
                        std::cout << "info string illegal move in position command: " << token << "\n" << std::flush;
                        validSequence = false;
                        break;
                    }
                    try {
                        nextPosition.makeMove(wanted);
                    } catch (const std::invalid_argument&) {
                        std::cout << "info string rejected illegal move: " << token << "\n" << std::flush;
                        validSequence = false;
                        break;
                    }
                }
                if (!validSequence) continue;
            }
            position = std::move(nextPosition);
        } else if (command == "go") {
            stopAndJoin();
            std::vector<std::string> tokens;
            std::string token;
            while (input >> token) tokens.push_back(token);
            if (tokens.size() >= 2 && tokens[0] == "perft") {
                printPerft(engine, position, std::clamp(asInt(tokens[1], 1), 0, MAX_PERFT_DEPTH));
                continue;
            }
            SearchLimits limits;
            for (std::size_t i = 0; i + 1 < tokens.size(); ++i) {
                if (tokens[i] == "depth") limits.depth = asInt(tokens[i + 1], 8);
                else if (tokens[i] == "movetime") limits.moveTimeMs = std::max(1, asInt(tokens[i + 1], 1000));
                else if (tokens[i] == "nodes") limits.nodeLimit = static_cast<std::uint64_t>(std::max(1, asInt(tokens[i + 1], 100000)));
            }
            engine.resetStop();
            Position searchPosition = position;
            searchThread = std::thread([&engine, searchPosition = std::move(searchPosition), limits]() mutable {
                const SearchResult result = engine.search(std::move(searchPosition), limits);
                const std::string bestMove = result.hasMove ? Position::moveToUci(result.bestMove) : "0000";
                std::cout << "info depth " << result.depth << " nodes " << result.nodes << " time " << result.timeMs << ' ';
                printUciScore(result.score);
                if (result.hasMove) std::cout << " pv " << bestMove;
                std::cout << "\nbestmove " << bestMove << "\n" << std::flush;
            });
        } else if (command == "d") {
            std::cout << "info string fen " << position.fen() << "\n" << std::flush;
        }
    }
    stopAndJoin();
    return 0;
}
