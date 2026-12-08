#include "v32_engine.hpp"

#include <algorithm>
#include <string>

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#define V32_KEEPALIVE EMSCRIPTEN_KEEPALIVE
#else
#define V32_KEEPALIVE
#endif

namespace {
v32::Engine engine(64);
v32::Position position;
std::string lastBestMove = "0000";
}

extern "C" {

V32_KEEPALIVE int v32_set_fen(const char* fen) {
    if (!fen) return 0;
    std::string error;
    return position.setFen(fen, &error) ? 1 : 0;
}

V32_KEEPALIVE const char* v32_search(int depth, int moveTimeMs) {
    engine.resetStop();
    v32::SearchLimits limits;
    limits.depth = std::clamp(depth, 1, 64);
    limits.moveTimeMs = std::max(0, moveTimeMs);
    const auto result = engine.search(position, limits);
    lastBestMove = result.hasMove ? v32::Position::moveToUci(result.bestMove) : "0000";
    return lastBestMove.c_str();
}

V32_KEEPALIVE double v32_perft(int depth) {
    return static_cast<double>(engine.perft(position, std::clamp(depth, 0, 12)));
}

V32_KEEPALIVE void v32_clear_hash() { engine.clearHash(); }
V32_KEEPALIVE void v32_new_game() { position = v32::Position(); engine.clearHash(); engine.resetStop(); }

}
