#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <stdexcept>
#include <vector>

namespace v32 {

using Bitboard = std::uint64_t;

constexpr int WHITE = 0;
constexpr int BLACK = 1;
constexpr int PAWN = 0;
constexpr int KNIGHT = 1;
constexpr int BISHOP = 2;
constexpr int ROOK = 3;
constexpr int QUEEN = 4;
constexpr int KING = 5;
constexpr int PIECE_TYPE_COUNT = KING + 1;
constexpr int PIECE_CODE_COUNT = 2 * PIECE_TYPE_COUNT;
constexpr int BOARD_SQUARE_COUNT = 64;
constexpr int NO_SQUARE = -1;
constexpr int MAX_PLY = 128;
constexpr int MAX_SEARCH_DEPTH = 64;
constexpr std::size_t DEFAULT_INTERFACE_HASH_MB = 64;
constexpr int MAX_UCI_HASH_MB = 2048;
constexpr int MAX_PERFT_DEPTH = 12;
constexpr int MATE_SCORE = 30000;
constexpr int INF_SCORE = 32000;
constexpr int MATE_SCORE_THRESHOLD = MATE_SCORE - MAX_PLY;

struct Move {
    std::uint8_t from = 0;
    std::uint8_t to = 0;
    std::uint8_t promotion = 0; // piece type + 1; 0 means no promotion
    std::uint8_t flags = 0;

    friend bool operator==(const Move&, const Move&) = default;
    [[nodiscard]] bool isNull() const { return from == to && promotion == 0 && flags == 0; }
};

struct SearchLimits {
    int depth = MAX_SEARCH_DEPTH;
    int moveTimeMs = 0;
    std::uint64_t nodeLimit = 0;
};

struct SearchResult {
    Move bestMove{};
    int score = 0;       // centipawns from the side-to-move perspective
    int depth = 0;
    std::uint64_t nodes = 0;
    std::uint64_t timeMs = 0;
    bool hasMove = false;
};

class Position;
class MoveGuard;
struct EngineTestAccess;

// Static Exchange Evaluation: estimates the material result of a capture sequence.
// Returns a centipawn score from the side-to-move perspective.
[[nodiscard]] int staticExchangeEvaluation(const Position& position, const Move& move);

class Position {
public:
    Position();
    explicit Position(const std::string& fen);

    bool setFen(const std::string& fen, std::string* error = nullptr);
    [[nodiscard]] std::string fen() const;
    [[nodiscard]] int sideToMove() const { return side_; }
    [[nodiscard]] std::uint64_t hash() const { return hash_; }
    [[nodiscard]] std::uint64_t pawnHash() const { return pawnHash_; }
    [[nodiscard]] int halfmoveClock() const { return halfmove_; }
    [[nodiscard]] int fullmoveNumber() const { return fullmove_; }
    [[nodiscard]] int kingSquare(int side) const {
        if (side != WHITE && side != BLACK) throw std::invalid_argument("Invalid side");
        return kingSquare_[side];
    }
    [[nodiscard]] Bitboard pieces(int side, int type) const {
        if (side != WHITE && side != BLACK) throw std::invalid_argument("Invalid side");
        if (type < PAWN || type > KING) throw std::out_of_range("Piece type is outside the valid range");
        return pieces_[side][type];
    }
    [[nodiscard]] Bitboard occupancy(int side) const {
        if (side != WHITE && side != BLACK) throw std::invalid_argument("Invalid side");
        return occupancy_[side];
    }
    [[nodiscard]] Bitboard occupied() const { return occupancy_[WHITE] | occupancy_[BLACK]; }
    [[nodiscard]] int pieceAt(int square) const {
        if (square < 0 || square >= BOARD_SQUARE_COUNT)
            throw std::out_of_range("Square is outside the board");
        return board_[square];
    }

    [[nodiscard]] bool isSquareAttacked(int square, int bySide) const;
    [[nodiscard]] bool inCheck(int side) const;
    [[nodiscard]] std::vector<Move> legalMoves();
    [[nodiscard]] std::vector<Move> pseudoMoves(bool capturesOnly = false) const;
    [[nodiscard]] int repetitionCount() const;
    [[nodiscard]] bool isInsufficientMaterial() const;

    struct Undo {
        Undo() = default;

    private:
        friend class Position;
        int movedPiece = 0;
        int capturedPiece = 0;
        int capturedSquare = NO_SQUARE;
        int oldCastling = 0;
        int oldEpSquare = NO_SQUARE;
        int oldHalfmove = 0;
        int oldFullmove = 1;
        std::uint64_t oldHash = 0;
        std::uint64_t newHash = 0;
        std::uint64_t oldStateToken = 0;
        std::uint64_t newStateToken = 0;
        std::uint8_t oldNullMoveDepth = 0;
        bool isNullMove = false;
        Move appliedMove{};
    };

    Undo makeMove(const Move& move);
    void unmakeMove(const Move& move, const Undo& undo);
    void makeNullMove(Undo& undo);
    void unmakeNullMove(const Undo& undo);
    [[nodiscard]] bool isLegalMove(const Move& move);

    static Move parseUciMove(const std::string& text, const Position& position, bool* ok = nullptr);
    static std::string moveToUci(const Move& move);

private:
    friend class MoveGuard;
    Undo makeMoveUnchecked(const Move& move, bool trackUndoToken);
    void unmakeMoveUnchecked(const Undo& undo);

    std::array<int, BOARD_SQUARE_COUNT> board_{}; // 0 = empty; otherwise side * PIECE_TYPE_COUNT + type + 1
    std::array<std::array<Bitboard, PIECE_TYPE_COUNT>, 2> pieces_{};
    std::array<Bitboard, 2> occupancy_{};
    std::array<int, 2> kingSquare_{{4, 60}};
    int side_ = WHITE;
    int castling_ = 15; // KQkq = bits 0..3
    int epSquare_ = NO_SQUARE;
    int halfmove_ = 0;
    int fullmove_ = 1;
    std::uint64_t hash_ = 0;
    std::uint64_t pawnHash_ = 0;
    std::uint64_t stateToken_ = 0;
    std::vector<std::uint64_t> history_;
    // Null-move pruning creates a hypothetical line, not a legal game history.
    std::uint8_t nullMoveDepth_ = 0;

    void clear();
    void togglePieceHash(int square, int pieceCode);
    void addPiece(int square, int pieceCode);
    void removePiece(int square);
    void movePiece(int from, int to);
    void toggleEnPassantHash();
    [[nodiscard]] bool hasLegalEnPassantCapture();
    friend int staticExchangeEvaluation(const Position& position, const Move& move);
    friend class Engine;
};

class Engine {
public:
    explicit Engine(std::size_t hashMegabytes = 32);
    void setHashSize(std::size_t hashMegabytes);
    void clearHash();
    void newGame();
    void requestStop() { stop_.store(true, std::memory_order_relaxed); }
    void resetStop() { stop_.store(false, std::memory_order_relaxed); }
    [[nodiscard]] SearchResult search(Position position, const SearchLimits& limits);
    [[nodiscard]] std::uint64_t perft(Position& position, int depth);
    [[nodiscard]] std::string name() const { return "V32 Native"; }

private:
    friend struct EngineTestAccess;
    static constexpr std::size_t PAWN_HISTORY_SIZE = 2048;
    static constexpr std::size_t PAWN_HISTORY_MASK = PAWN_HISTORY_SIZE - 1;
    static constexpr int LOW_PLY_HISTORY_SIZE = 5;
    static constexpr std::array<int, 3> CONTINUATION_DISTANCES{0, 1, 3};
    enum Bound : std::uint8_t { EXACT = 1, LOWER = 2, UPPER = 3 };
    static constexpr Bound boundForScore(int score, int alpha, int beta) {
        if (score <= alpha) return UPPER;
        if (score >= beta) return LOWER;
        return EXACT;
    }
    struct TTEntry {
        std::uint64_t key = 0;
        Move move{};
        std::int16_t score = 0;
        std::int8_t depth = -1;
        std::uint8_t bound = 0;
        std::uint8_t age = 0;
    };

    std::vector<TTEntry> tt_;
    std::size_t ttMask_ = 0;
    std::array<std::array<Move, 2>, MAX_PLY> killers_{};
    // היסטוריית מהלכים כללית, לפי צד ומשבצות מקור/יעד.
    std::array<std::array<std::array<std::int16_t, BOARD_SQUARE_COUNT>, BOARD_SQUARE_COUNT>, 2> history_{};
    // היסטוריה לפי סוג הכלי והיעד, כדי להבחין בין כלים שונים לאותה משבצת.
    std::array<std::array<std::int16_t, BOARD_SQUARE_COUNT>, PIECE_CODE_COUNT> pieceHistory_{};
    // היסטוריית הכאות לפי כלי מכה, יעד, האם היעד מוגן וסוג הכלי שנלקח.
    std::array<std::array<std::array<std::array<std::int16_t, PIECE_TYPE_COUNT>, 2>, BOARD_SQUARE_COUNT>, PIECE_CODE_COUNT> captureHistory_{};
    // ארבעה סוגי הקשר להיסטוריית רצפי מהלכים: קודם בשח/לא בשח וקודם הכאה/שקט.
    static constexpr std::size_t CONTINUATION_TABLE_SIZE = PIECE_CODE_COUNT * BOARD_SQUARE_COUNT * PIECE_CODE_COUNT * BOARD_SQUARE_COUNT;
    // Large history tables live on the heap so Engine objects do not overflow the thread stack.
    std::vector<std::int16_t> continuationHistory_;
    // זיכרון רצפים עמוק יותר: מהלך לפני הקודם ומהלך לפני שניים.
    std::vector<std::int16_t> continuation2History_;
    std::vector<std::int16_t> continuation4History_;
    // Contexts are either default-empty or populated from a generated move and its destination piece.
    struct PreviousMoveContext {
        Move move{};
        std::uint8_t pieceCode = 0;
        bool inCheck = false;
        bool capture = false;
    };
    using SearchHistoryContext = std::array<PreviousMoveContext, 4>;
    // Pawn History: העדפת מהלכים לפי מבנה הרגלים הנוכחי.
    struct PawnHistoryBucket {
        std::uint64_t key = 0;
        std::array<std::int16_t, PIECE_CODE_COUNT * BOARD_SQUARE_COUNT> values{};
    };
    std::vector<PawnHistoryBucket> pawnHistory_;
    // תיקון הערכה לפי מבנה הרגלים והצד שמניע.
    std::array<std::array<std::int16_t, PAWN_HISTORY_SIZE>, 2> correctionHistory_{};
    // היסטוריה נפרדת לשכבות הקרובות לשורש החיפוש.
    std::array<std::array<std::array<std::array<std::int16_t, BOARD_SQUARE_COUNT>, BOARD_SQUARE_COUNT>, 2>, LOW_PLY_HISTORY_SIZE> lowPlyHistory_{};
    // מהלך תגובה מוצלח לכל מהלך קודם (Countermove).
    std::array<std::array<Move, BOARD_SQUARE_COUNT>, PIECE_CODE_COUNT> counterMoves_{};
    std::atomic<bool> stop_{false};
    std::chrono::steady_clock::time_point startTime_{};
    std::chrono::steady_clock::time_point deadline_{};
    std::uint64_t nodes_ = 0;
    std::uint64_t nodeLimit_ = 0;
    std::uint8_t age_ = 0;

    [[nodiscard]] int evaluate(const Position& position) const;
    [[nodiscard]] int quietHistoryScore(int side, const Move& move, int movingPiece,
                                        const SearchHistoryContext& previous) const;
    [[nodiscard]] int moveScore(const Position& position, const Move& move, const Move& ttMove,
                                const SearchHistoryContext& previous, int ply) const;
    void orderMoves(const Position& position, std::vector<Move>& moves, const Move& ttMove,
                    const SearchHistoryContext& previous, int ply);
    static void updateHistoryValue(std::int16_t& value, int bonus);
    static int continuationContext(bool previousInCheck, bool previousCapture);
    void preparePawnHistory(const Position& position);
    [[nodiscard]] int correctedEvaluation(const Position& position, int rawEvaluation);
    void updateCorrectionHistory(const Position& position, int rawEvaluation, int searchScore, int depth);
    void updateQuietHistory(const Position& position, const Move& move,
                            const SearchHistoryContext& previous, int ply, int bonus);
    void updateCaptureHistory(const Position& position, const Move& move, int bonus);
    void checkStop();
    [[nodiscard]] int scoreAtSearchLimit(Position& position, bool inCheck, int ply) const;
    [[nodiscard]] bool getDrawOrMateScore(Position& position, bool inCheck, int ply, int& score) const;
    [[nodiscard]] std::uint64_t transpositionKey(const Position& position) const;
    [[nodiscard]] int scoreToTT(int score, int ply) const;
    [[nodiscard]] int quiescence(Position& position, int alpha, int beta, int ply, int qPly);
    [[nodiscard]] int negamax(Position& position, int depth, int alpha, int beta, int ply, bool allowNull,
                              int checkExtensionBudget, const SearchHistoryContext& previous);
    [[nodiscard]] int searchRoot(Position& position, std::vector<Move>& moves, int depth, int alpha, int beta, Move& bestMove);
    void storeTT(std::uint64_t key, int depth, int score, Bound bound, const Move& move, int ply);
    [[nodiscard]] const TTEntry* probeTT(std::uint64_t key) const;
};

} // namespace v32
