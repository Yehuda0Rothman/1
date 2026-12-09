#include "v32_engine.hpp"

#include <algorithm>
#include <bit>
#include <charconv>
#include <cctype>
#include <cmath>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace v32 {
namespace {

constexpr std::array<int, PIECE_TYPE_COUNT> VALUE{100, 320, 335, 500, 950, 0};
constexpr std::uint8_t FLAG_CAPTURE = 1;
constexpr std::uint8_t FLAG_EN_PASSANT = 2;
constexpr std::uint8_t FLAG_CASTLE = 4;
constexpr std::uint8_t FLAG_DOUBLE_PAWN = 8;
constexpr int MAX_QUIESCENCE_PLY = 24;
constexpr int FIFTY_MOVE_RULE_PLIES = 100;
constexpr int CASTLE_WHITE_KING_SIDE = 1;
constexpr int CASTLE_WHITE_QUEEN_SIDE = 2;
constexpr int CASTLE_BLACK_KING_SIDE = 4;
constexpr int CASTLE_BLACK_QUEEN_SIDE = 8;
constexpr std::array<int, 8> KNIGHT_DF{-2, -2, -1, -1, 1, 1, 2, 2};
constexpr std::array<int, 8> KNIGHT_DR{-1, 1, -2, 2, -2, 2, -1, 1};
constexpr std::array<int, 8> KING_DF{-1, 0, 1, -1, 1, -1, 0, 1};
constexpr std::array<int, 8> KING_DR{-1, -1, -1, 0, 0, 1, 1, 1};
constexpr std::array<int, 4> BISHOP_DF{-1, 1, -1, 1};
constexpr std::array<int, 4> BISHOP_DR{-1, -1, 1, 1};
constexpr std::array<int, 4> ROOK_DF{-1, 1, 0, 0};
constexpr std::array<int, 4> ROOK_DR{0, 0, -1, 1};
constexpr std::array<char, PIECE_TYPE_COUNT> PIECE_CHARS{'p', 'n', 'b', 'r', 'q', 'k'};
constexpr std::string_view START_FEN = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";

struct ZobristKeys {
    std::uint64_t piece[PIECE_CODE_COUNT][BOARD_SQUARE_COUNT]{};
    std::uint64_t pawn[2][BOARD_SQUARE_COUNT]{};
    std::uint64_t side = 0;
    std::uint64_t castle[16]{};
    std::uint64_t epFile[8]{};
    std::uint64_t rule50[FIFTY_MOVE_RULE_PLIES + 1]{};
    ZobristKeys() {
        std::uint64_t state = 0x9e3779b97f4a7c15ULL;
        auto next = [&state]() {
            state += 0x9e3779b97f4a7c15ULL;
            std::uint64_t z = state;
            z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
            z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
            return z ^ (z >> 31);
        };
        for (auto& byPiece : piece) for (auto& square : byPiece) square = next();
        for (auto& bySide : pawn) for (auto& square : bySide) square = next();
        side = next();
        for (auto& value : castle) value = next();
        for (auto& value : epFile) value = next();
        for (auto& value : rule50) value = next();
    }
};

const ZobristKeys Z{};

inline Bitboard bit(int square) { return 1ULL << square; }
inline int fileOf(int square) { return square & 7; }
inline int rankOf(int square) { return square >> 3; }
inline int pieceCode(int side, int type) { return side * PIECE_TYPE_COUNT + type + 1; }
inline int codeSide(int code) { return (code - 1) / PIECE_TYPE_COUNT; }
inline int codeType(int code) { return (code - 1) % PIECE_TYPE_COUNT; }
inline bool isValidPieceCode(int code) { return code >= 1 && code <= PIECE_CODE_COUNT; }
inline std::size_t pieceMoveHistoryIndex(int pieceCode, int target) {
    return static_cast<std::size_t>(pieceCode - 1) * BOARD_SQUARE_COUNT + static_cast<std::size_t>(target);
}
inline std::size_t continuationHistoryIndex(int previousPiece, int previousTo,
                                            int movingPiece, int target) {
    return ((static_cast<std::size_t>(previousPiece - 1) * BOARD_SQUARE_COUNT
           + static_cast<std::size_t>(previousTo)) * PIECE_CODE_COUNT
           + static_cast<std::size_t>(movingPiece - 1)) * BOARD_SQUARE_COUNT
           + static_cast<std::size_t>(target);
}
inline bool onBoard(int file, int rank) { return file >= 0 && file < 8 && rank >= 0 && rank < 8; }
inline int popLsb(Bitboard& board) { const int square = std::countr_zero(board); board &= board - 1; return square; }

inline int capturedPieceCode(int sideToMove, int targetPiece, const Move& move) {
    return (move.flags & FLAG_EN_PASSANT) ? pieceCode(sideToMove ^ 1, PAWN) : targetPiece;
}

std::uint64_t nextUndoToken(std::uint64_t previous, std::uint64_t hash,
                            int epSquare, int halfmove, int fullmove,
                            std::uint8_t nullMoveDepth) {
    // Chain a fingerprint of the complete position state without an atomic
    // increment in the per-node make/unmake hot path.
    std::uint64_t value = previous ^ hash;
    value ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(epSquare + 1))
             * 0x9e3779b97f4a7c15ULL;
    value ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(halfmove))
             * 0xbf58476d1ce4e5b9ULL;
    value ^= static_cast<std::uint64_t>(static_cast<std::uint32_t>(fullmove))
             * 0x94d049bb133111ebULL;
    value ^= static_cast<std::uint64_t>(nullMoveDepth) << 56;
    value ^= value >> 30;
    value *= 0xbf58476d1ce4e5b9ULL;
    value ^= value >> 27;
    value *= 0x94d049bb133111ebULL;
    value ^= value >> 31;
    return value ? value : 1;
}

std::string squareName(int square) {
    if (square < 0 || square >= BOARD_SQUARE_COUNT) return "-";
    std::string result(2, ' ');
    result[0] = static_cast<char>('a' + fileOf(square));
    result[1] = static_cast<char>('1' + rankOf(square));
    return result;
}

int parseSquare(std::string_view value) {
    if (value.size() != 2 || value[0] < 'a' || value[0] > 'h' || value[1] < '1' || value[1] > '8') return NO_SQUARE;
    return (value[1] - '1') * 8 + (value[0] - 'a');
}

struct AttackTables {
    std::array<Bitboard, BOARD_SQUARE_COUNT> knight{};
    std::array<Bitboard, BOARD_SQUARE_COUNT> king{};
    std::array<std::array<Bitboard, BOARD_SQUARE_COUNT>, 2> pawn{};
    std::array<std::array<Bitboard, 8>, BOARD_SQUARE_COUNT> rays{};

    AttackTables() {
        for (int square = 0; square < BOARD_SQUARE_COUNT; ++square) {
            const int file = fileOf(square);
            const int rank = rankOf(square);
            for (int i = 0; i < 8; ++i) {
                const int knightFile = file + KNIGHT_DF[i];
                const int knightRank = rank + KNIGHT_DR[i];
                if (onBoard(knightFile, knightRank)) knight[square] |= bit(knightRank * 8 + knightFile);
                const int kingFile = file + KING_DF[i];
                const int kingRank = rank + KING_DR[i];
                if (onBoard(kingFile, kingRank)) king[square] |= bit(kingRank * 8 + kingFile);
            }
            for (int side = WHITE; side <= BLACK; ++side) {
                const int pawnRank = rank + (side == WHITE ? 1 : -1);
                if (pawnRank < 0 || pawnRank >= 8) continue;
                for (int df : {-1, 1}) {
                    const int pawnFile = file + df;
                    if (pawnFile >= 0 && pawnFile < 8) pawn[side][square] |= bit(pawnRank * 8 + pawnFile);
                }
            }
            for (int direction = 0; direction < 8; ++direction) {
                const bool diagonal = direction < 4;
                const int df = diagonal ? BISHOP_DF[direction] : ROOK_DF[direction - 4];
                const int dr = diagonal ? BISHOP_DR[direction] : ROOK_DR[direction - 4];
                int rayFile = file + df;
                int rayRank = rank + dr;
                while (onBoard(rayFile, rayRank)) {
                    rays[square][direction] |= bit(rayRank * 8 + rayFile);
                    rayFile += df;
                    rayRank += dr;
                }
            }
        }
    }
};

const AttackTables ATTACKS{};

Bitboard knightAttacks(int square) { return ATTACKS.knight[square]; }
Bitboard kingAttacks(int square) { return ATTACKS.king[square]; }
Bitboard pawnAttacks(int square, int side) { return ATTACKS.pawn[side][square]; }

Bitboard slidingAttacks(int square, Bitboard occupied, bool diagonal, bool orthogonal) {
    Bitboard result = 0;
    for (int direction = 0; direction < 8; ++direction) {
        const bool isDiagonal = direction < 4;
        if ((isDiagonal && !diagonal) || (!isDiagonal && !orthogonal)) continue;
        Bitboard ray = ATTACKS.rays[square][direction];
        const Bitboard blockers = ray & occupied;
        if (blockers) {
            const int df = isDiagonal ? BISHOP_DF[direction] : ROOK_DF[direction - 4];
            const int dr = isDiagonal ? BISHOP_DR[direction] : ROOK_DR[direction - 4];
            const int step = dr * 8 + df;
            const int nearest = step > 0
                ? static_cast<int>(std::countr_zero(blockers))
                : 63 - static_cast<int>(std::countl_zero(blockers));
            // Remove the squares beyond the first blocker, keeping the blocker itself.
            ray &= ~ATTACKS.rays[nearest][direction];
        }
        result |= ray;
    }
    return result;
}

int promotionType(char c) {
    switch (static_cast<char>(std::tolower(static_cast<unsigned char>(c)))) {
        case 'q': return QUEEN + 1;
        case 'r': return ROOK + 1;
        case 'b': return BISHOP + 1;
        case 'n': return KNIGHT + 1;
        default: return 0;
    }
}

bool parseInt(std::string_view text, int& value) {
    int parsed = 0;
    const auto result = std::from_chars(text.data(), text.data() + text.size(), parsed);
    if (result.ec != std::errc{} || result.ptr != text.data() + text.size()) return false;
    value = parsed;
    return true;
}

struct SearchStopped {};

} // namespace

class MoveGuard {
public:
    MoveGuard(Position& position, const Move& move)
        : position_(position), move_(move), undo_(position.makeMoveUnchecked(move_, false)) {}
    MoveGuard(const MoveGuard&) = delete;
    MoveGuard& operator=(const MoveGuard&) = delete;
    ~MoveGuard() { position_.unmakeMoveUnchecked(move_, undo_); }

private:
    Position& position_;
    Move move_;
    Position::Undo undo_;
};

namespace {

class NullMoveGuard {
public:
    explicit NullMoveGuard(Position& position) : position_(position) {
        position_.makeNullMove(undo_);
    }
    NullMoveGuard(const NullMoveGuard&) = delete;
    NullMoveGuard& operator=(const NullMoveGuard&) = delete;
    ~NullMoveGuard() { position_.unmakeNullMove(undo_); }

private:
    Position& position_;
    Position::Undo undo_;
};

bool findGeneratedMove(const Position& position, const Move& requested, Move& canonical) {
    if (requested.from >= BOARD_SQUARE_COUNT || requested.to >= BOARD_SQUARE_COUNT) return false;
    const auto candidates = position.pseudoMoves(false);
    const auto found = std::find_if(candidates.begin(), candidates.end(), [&](const Move& candidate) {
        return candidate.from == requested.from && candidate.to == requested.to
            && candidate.promotion == requested.promotion;
    });
    if (found == candidates.end()) return false;
    canonical = *found;
    return true;
}

bool hasLegalMove(Position& position) {
    const int movingSide = position.sideToMove();
    // These moves already come from pseudoMoves(), so avoid regenerating the list
    // inside the public input validator during search.
    for (const Move& move : position.pseudoMoves(false)) {
        MoveGuard guard(position, move);
        if (!position.inCheck(movingSide)) return true;
    }
    return false;
}

} // namespace

Position::Position() { setFen(std::string(START_FEN)); }
Position::Position(const std::string& fenText) {
    std::string error;
    if (!setFen(fenText, &error)) throw std::invalid_argument(error);
}

void Position::clear() {
    board_.fill(0);
    for (auto& side : pieces_) side.fill(0);
    occupancy_.fill(0);
    kingSquare_ = {4, 60};
    side_ = WHITE;
    castling_ = 0;
    epSquare_ = NO_SQUARE;
    halfmove_ = 0;
    fullmove_ = 1;
    hash_ = 0;
    pawnHash_ = 0;
    stateToken_ = 0;
    history_.clear();
    nullMoveDepth_ = 0;
}

void Position::togglePieceHash(int square, int code) {
    hash_ ^= Z.piece[code - 1][square];
    if (codeType(code) == PAWN) pawnHash_ ^= Z.pawn[codeSide(code)][square];
}


void Position::addPiece(int square, int code) {
    board_[square] = code;
    const int side = codeSide(code), type = codeType(code);
    pieces_[side][type] |= bit(square);
    occupancy_[side] |= bit(square);
    togglePieceHash(square, code);
    if (type == KING) kingSquare_[side] = square;
}

void Position::removePiece(int square) {
    const int code = board_[square];
    if (!code) return;
    const int side = codeSide(code), type = codeType(code);
    pieces_[side][type] &= ~bit(square);
    occupancy_[side] &= ~bit(square);
    togglePieceHash(square, code);
    board_[square] = 0;
}

void Position::movePiece(int from, int to) {
    const int code = board_[from];
    removePiece(from);
    addPiece(to, code);
}

void Position::recomputeHash() {
    hash_ = Z.castle[castling_];
    pawnHash_ = 0;
    if (side_ == BLACK) hash_ ^= Z.side;
    for (int square = 0; square < BOARD_SQUARE_COUNT; ++square) {
        const int code = board_[square];
        if (!code) continue;
        togglePieceHash(square, code);
    }
    toggleEnPassantHash();
}

bool Position::hasLegalEnPassantCapture() {
    if (epSquare_ == NO_SQUARE || board_[epSquare_] != 0) return false;

    // White can capture onto rank 6; Black can capture onto rank 3.
    if (rankOf(epSquare_) != (side_ == WHITE ? 5 : 2)) return false;
    const int capturedSquare = epSquare_ + (side_ == WHITE ? -8 : 8);
    const int capturedPawn = pieceCode(side_ ^ 1, PAWN);
    if (board_[capturedSquare] != capturedPawn) return false;

    // Reverse pawn attacks find every pawn that could capture the EP target.
    Bitboard candidates = pawnAttacks(epSquare_, side_ ^ 1) & pieces_[side_][PAWN];
    while (candidates) {
        const int from = popLsb(candidates);
        const int movingPawn = board_[from];

        // Test king safety by applying only the three piece changes, then restore them.
        removePiece(from);
        removePiece(capturedSquare);
        addPiece(epSquare_, movingPawn);
        const bool legal = !inCheck(side_);
        removePiece(epSquare_);
        addPiece(capturedSquare, capturedPawn);
        addPiece(from, movingPawn);

        if (legal) return true;
    }
    return false;
}

void Position::toggleEnPassantHash() {
    if (epSquare_ != NO_SQUARE && hasLegalEnPassantCapture())
        hash_ ^= Z.epFile[fileOf(epSquare_)];
}

bool Position::setFen(const std::string& fenText, std::string* error) {
    if (error) error->clear();
    // Parse transactionally: a rejected command must not destroy the live position.
    Position previous = *this;
    clear();
    const auto fail = [this, &previous, error](const char* message) {
        *this = std::move(previous);
        if (error) *error = message;
        return false;
    };
    std::istringstream input(fenText);
    std::string placement, active, castling, ep, half, full;
    if (!(input >> placement >> active >> castling >> ep >> half >> full))
        return fail("FEN must contain exactly six fields");
    std::string extra;
    if (input >> extra) return fail("FEN must contain exactly six fields");

    int parsedHalfmove = 0;
    int parsedFullmove = 1;
    if (!parseInt(half, parsedHalfmove) || parsedHalfmove < 0)
        return fail("Invalid halfmove clock in FEN");
    if (!parseInt(full, parsedFullmove) || parsedFullmove < 1)
        return fail("Invalid fullmove number in FEN");

    int rank = 7, file = 0;
    bool previousWasDigit = false;
    for (char c : placement) {
        if (c == '/') {
            if (file != 8 || rank == 0) return fail("Invalid FEN rank");
            --rank;
            file = 0;
            previousWasDigit = false;
            continue;
        }
        if (c >= '1' && c <= '8') {
            if (previousWasDigit) return fail("Adjacent empty-square counts in FEN");
            file += c - '0';
            if (file > 8) return fail("FEN rank too wide");
            previousWasDigit = true;
            continue;
        }
        previousWasDigit = false;
        const char lower = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        const auto found = std::find(PIECE_CHARS.begin(), PIECE_CHARS.end(), lower);
        if (found == PIECE_CHARS.end() || file >= 8)
            return fail("Invalid FEN piece placement");
        const int type = static_cast<int>(found - PIECE_CHARS.begin());
        const int side = std::isupper(static_cast<unsigned char>(c)) ? WHITE : BLACK;
        addPiece(rank * 8 + file, pieceCode(side, type));
        ++file;
    }
    if (rank != 0 || file != 8)
        return fail("FEN does not describe eight complete ranks");

    if (active == "w") side_ = WHITE;
    else if (active == "b") side_ = BLACK;
    else return fail("Invalid active color in FEN");

    castling_ = 0;
    if (castling != "-") {
        for (char c : castling) {
            int right = 0;
            switch (c) {
                case 'K': right = CASTLE_WHITE_KING_SIDE; break;
                case 'Q': right = CASTLE_WHITE_QUEEN_SIDE; break;
                case 'k': right = CASTLE_BLACK_KING_SIDE; break;
                case 'q': right = CASTLE_BLACK_QUEEN_SIDE; break;
                default: return fail("Invalid castling field in FEN");
            }
            if (castling_ & right) return fail("Duplicate castling right in FEN");
            castling_ |= right;
        }
    }
    epSquare_ = ep == "-" ? NO_SQUARE : parseSquare(ep);
    if (ep != "-") {
        if (epSquare_ == NO_SQUARE) return fail("Invalid en-passant square in FEN");

        // The target is rank 6 for White to move or rank 3 for Black to move.
        // The just-moved enemy pawn must be behind it, and its origin must be empty.
        const int expectedRank = side_ == WHITE ? 5 : 2;
        const int capturedSquare = epSquare_ + (side_ == WHITE ? -8 : 8);
        const int originSquare = epSquare_ + (side_ == WHITE ? 8 : -8);
        const int previousPawn = pieceCode(side_ ^ 1, PAWN);
        if (rankOf(epSquare_) != expectedRank || board_[epSquare_] != 0
            || board_[capturedSquare] != previousPawn || board_[originSquare] != 0) {
            return fail("Invalid en-passant position in FEN");
        }
    }
    halfmove_ = parsedHalfmove;
    fullmove_ = parsedFullmove;
    if (std::popcount(pieces_[WHITE][KING]) != 1 || std::popcount(pieces_[BLACK][KING]) != 1)
        return fail("FEN must contain exactly one king per side");
    recomputeHash();
    history_.push_back(hash_);
    stateToken_ = nextUndoToken(0, hash_, epSquare_, halfmove_, fullmove_, nullMoveDepth_);
    return true;
}

std::string Position::fen() const {
    std::ostringstream out;
    for (int rank = 7; rank >= 0; --rank) {
        int empty = 0;
        for (int file = 0; file < 8; ++file) {
            const int code = board_[rank * 8 + file];
            if (!code) { ++empty; continue; }
            if (empty) { out << empty; empty = 0; }
            char c = PIECE_CHARS[codeType(code)];
            if (codeSide(code) == WHITE) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            out << c;
        }
        if (empty) out << empty;
        if (rank) out << '/';
    }
    out << (side_ == WHITE ? " w " : " b ");
    if (!castling_) out << '-';
    else {
        if (castling_ & CASTLE_WHITE_KING_SIDE) out << 'K';
        if (castling_ & CASTLE_WHITE_QUEEN_SIDE) out << 'Q';
        if (castling_ & CASTLE_BLACK_KING_SIDE) out << 'k';
        if (castling_ & CASTLE_BLACK_QUEEN_SIDE) out << 'q';
    }
    out << ' ' << (epSquare_ == NO_SQUARE ? "-" : squareName(epSquare_))
        << ' ' << halfmove_ << ' ' << fullmove_;
    return out.str();
}

bool Position::isSquareAttacked(int square, int bySide) const {
    if (square < 0 || square >= BOARD_SQUARE_COUNT)
        throw std::out_of_range("Attack square is outside the board");
    if (bySide != WHITE && bySide != BLACK) throw std::invalid_argument("Invalid attacking side");

    // Reverse pawn attacks: find attacking pawns directly from the target square.
    if (pawnAttacks(square, bySide ^ 1) & pieces_[bySide][PAWN]) return true;
    if (knightAttacks(square) & pieces_[bySide][KNIGHT]) return true;
    if (kingAttacks(square) & pieces_[bySide][KING]) return true;
    const Bitboard occ = occupied();
    if (slidingAttacks(square, occ, true, false) & (pieces_[bySide][BISHOP] | pieces_[bySide][QUEEN])) return true;
    if (slidingAttacks(square, occ, false, true) & (pieces_[bySide][ROOK] | pieces_[bySide][QUEEN])) return true;
    return false;
}

bool Position::inCheck(int side) const {
    if (side != WHITE && side != BLACK) throw std::invalid_argument("Invalid side");
    return isSquareAttacked(kingSquare_[side], side ^ 1);
}

std::vector<Move> Position::pseudoMoves(bool capturesOnly) const {
    std::vector<Move> moves;
    moves.reserve(capturesOnly ? 32 : 64);
    const Bitboard own = occupancy_[side_];
    const Bitboard enemyKing = pieces_[side_ ^ 1][KING];
    const Bitboard enemy = occupancy_[side_ ^ 1] & ~enemyKing;
    const Bitboard occ = occupied();
    const auto appendTargets = [&](int from, Bitboard targets) {
        while (targets) {
            const int to = popLsb(targets);
            const auto flags = static_cast<std::uint8_t>((enemy & bit(to)) ? FLAG_CAPTURE : 0);
            moves.push_back({static_cast<std::uint8_t>(from), static_cast<std::uint8_t>(to), 0, flags});
        }
    };
    const auto appendPromotions = [&](int from, int to, std::uint8_t flags) {
        for (int promo : {QUEEN, ROOK, BISHOP, KNIGHT})
            moves.push_back({static_cast<std::uint8_t>(from), static_cast<std::uint8_t>(to),
                             static_cast<std::uint8_t>(promo + 1), flags});
    };

    Bitboard pawns = pieces_[side_][PAWN];
    while (pawns) {
        const int from = popLsb(pawns);
        const int step = side_ == WHITE ? 8 : -8;
        const int promotionRank = side_ == WHITE ? 7 : 0;
        const int startRank = side_ == WHITE ? 1 : 6;
        const int to = from + step;
        if (to >= 0 && to < BOARD_SQUARE_COUNT && !(occ & bit(to))) {
            if (rankOf(to) == promotionRank) {
                // Quiet promotions are tactical moves and belong in captures-only generation.
                appendPromotions(from, to, 0);
            } else if (!capturesOnly) {
                moves.push_back({static_cast<std::uint8_t>(from), static_cast<std::uint8_t>(to), 0, 0});
                const int to2 = from + step * 2;
                if (rankOf(from) == startRank && !(occ & bit(to2)))
                    moves.push_back({static_cast<std::uint8_t>(from), static_cast<std::uint8_t>(to2), 0, FLAG_DOUBLE_PAWN});
            }
        }
        Bitboard captures = pawnAttacks(from, side_) & (enemy | (epSquare_ == NO_SQUARE ? 0 : bit(epSquare_)));
        while (captures) {
            const int target = popLsb(captures);
            const bool ep = target == epSquare_ && !(enemy & bit(target));
            const bool promotion = rankOf(target) == promotionRank;
            const std::uint8_t flags = static_cast<std::uint8_t>(FLAG_CAPTURE | (ep ? FLAG_EN_PASSANT : 0));
            if (promotion) {
                appendPromotions(from, target, flags);
            } else moves.push_back({static_cast<std::uint8_t>(from), static_cast<std::uint8_t>(target), 0, flags});
        }
    }

    Bitboard knights = pieces_[side_][KNIGHT];
    while (knights) {
        const int from = popLsb(knights);
        Bitboard targets = knightAttacks(from) & ~own & ~enemyKing;
        if (capturesOnly) targets &= enemy;
        appendTargets(from, targets);
    }

    for (int type : {BISHOP, ROOK, QUEEN}) {
        Bitboard sliders = pieces_[side_][type];
        while (sliders) {
            const int from = popLsb(sliders);
            Bitboard targets = slidingAttacks(from, occ, type != ROOK, type != BISHOP) & ~own & ~enemyKing;
            if (capturesOnly) targets &= enemy;
            appendTargets(from, targets);
        }
    }

    Bitboard kings = pieces_[side_][KING];
    while (kings) {
        const int from = popLsb(kings);
        Bitboard targets = kingAttacks(from) & ~own & ~enemyKing;
        if (capturesOnly) targets &= enemy;
        appendTargets(from, targets);
        if (capturesOnly || inCheck(side_)) continue;
        const int home = side_ == WHITE ? 4 : 60;
        const int rookCode = pieceCode(side_, ROOK);
        const int enemySide = side_ ^ 1;
        if (from != home) continue;
        if ((castling_ & (side_ == WHITE ? CASTLE_WHITE_KING_SIDE : CASTLE_BLACK_KING_SIDE)) && board_[home + 1] == 0 && board_[home + 2] == 0
            && board_[home + 3] == rookCode && !isSquareAttacked(home + 1, enemySide) && !isSquareAttacked(home + 2, enemySide))
            moves.push_back({static_cast<std::uint8_t>(home), static_cast<std::uint8_t>(home + 2), 0, FLAG_CASTLE});
        if ((castling_ & (side_ == WHITE ? CASTLE_WHITE_QUEEN_SIDE : CASTLE_BLACK_QUEEN_SIDE)) && board_[home - 1] == 0 && board_[home - 2] == 0 && board_[home - 3] == 0
            && board_[home - 4] == rookCode && !isSquareAttacked(home - 1, enemySide) && !isSquareAttacked(home - 2, enemySide))
            moves.push_back({static_cast<std::uint8_t>(home), static_cast<std::uint8_t>(home - 2), 0, FLAG_CASTLE});
    }
    return moves;
}

bool Position::findPseudoLegalMove(const Move& move, Move& canonical) const {
    return findGeneratedMove(*this, move, canonical);
}

Position::Undo Position::makeMove(const Move& move) {
    if (move.from >= BOARD_SQUARE_COUNT || move.to >= BOARD_SQUARE_COUNT)
        throw std::invalid_argument("Move square is outside the board");

    Move canonical;
    if (!findPseudoLegalMove(move, canonical))
        throw std::invalid_argument("Move is not pseudo-legal in this position");
    const int movingSide = side_;
    Undo undo = makeMoveUnchecked(canonical, true);
    if (inCheck(movingSide)) {
        unmakeMoveUnchecked(canonical, undo);
        throw std::invalid_argument("Move leaves the moving side's king in check");
    }
    return undo;
}

Position::Undo Position::makeMoveUnchecked(const Move& move, bool trackUndoToken) {
    Undo undo;
    undo.appliedMove = move;
    const int from = move.from, to = move.to;
    undo.movedPiece = board_[from];
    undo.oldCastling = castling_;
    undo.oldEpSquare = epSquare_;
    undo.oldHalfmove = halfmove_;
    undo.oldFullmove = fullmove_;
    undo.oldHash = hash_;
    undo.oldStateToken = stateToken_;

    toggleEnPassantHash();
    hash_ ^= Z.castle[castling_];
    epSquare_ = NO_SQUARE;

    int capturedSquare = to;
    if (move.flags & FLAG_EN_PASSANT) capturedSquare = to + (side_ == WHITE ? -8 : 8);
    undo.capturedSquare = capturedSquare;
    undo.capturedPiece = board_[capturedSquare];
    if (undo.capturedPiece) removePiece(capturedSquare);

    removePiece(from);
    if (move.promotion) addPiece(to, pieceCode(side_, move.promotion - 1));
    else addPiece(to, undo.movedPiece);

    if (move.flags & FLAG_CASTLE) {
        if (to > from) movePiece(from + 3, from + 1);
        else movePiece(from - 4, from - 1);
    }

    if (codeType(undo.movedPiece) == KING) {
        const int sideCastling = side_ == WHITE
            ? (CASTLE_WHITE_KING_SIDE | CASTLE_WHITE_QUEEN_SIDE)
            : (CASTLE_BLACK_KING_SIDE | CASTLE_BLACK_QUEEN_SIDE);
        castling_ &= ~sideCastling;
    }
    if (from == 0 || to == 0) castling_ &= ~CASTLE_WHITE_QUEEN_SIDE;
    if (from == 7 || to == 7) castling_ &= ~CASTLE_WHITE_KING_SIDE;
    if (from == 56 || to == 56) castling_ &= ~CASTLE_BLACK_QUEEN_SIDE;
    if (from == 63 || to == 63) castling_ &= ~CASTLE_BLACK_KING_SIDE;

    if (move.flags & FLAG_DOUBLE_PAWN) epSquare_ = (from + to) / 2;
    if (codeType(undo.movedPiece) == PAWN || undo.capturedPiece) halfmove_ = 0;
    else if (halfmove_ < std::numeric_limits<int>::max()) ++halfmove_;
    if (side_ == BLACK && fullmove_ < std::numeric_limits<int>::max()) ++fullmove_;

    side_ ^= 1;
    hash_ ^= Z.side;
    hash_ ^= Z.castle[castling_];
    toggleEnPassantHash();
    history_.push_back(hash_);
    undo.newHash = hash_;
    if (trackUndoToken) {
        undo.newStateToken = nextUndoToken(undo.oldStateToken, hash_, epSquare_, halfmove_, fullmove_, nullMoveDepth_);
        stateToken_ = undo.newStateToken;
    } else {
        // Search guards are strictly LIFO and never expose their Undo token.
        undo.newStateToken = undo.oldStateToken;
    }
    return undo;
}

void Position::unmakeMove(const Move& move, const Undo& undo) {
    const Move& applied = undo.appliedMove;
    if (move.from != applied.from || move.to != applied.to
        || move.promotion != applied.promotion
        || undo.isNullMove || !isValidPieceCode(undo.movedPiece)
        || (undo.capturedPiece && (!isValidPieceCode(undo.capturedPiece)
            || undo.capturedSquare < 0 || undo.capturedSquare >= BOARD_SQUARE_COUNT))
        || hash_ != undo.newHash || stateToken_ != undo.newStateToken) {
        throw std::invalid_argument("Undo does not match the supplied move and current position");
    }
    unmakeMoveUnchecked(applied, undo);
}

void Position::unmakeMoveUnchecked(const Move& move, const Undo& undo) {
    if (!history_.empty()) history_.pop_back();
    side_ ^= 1;
    const int from = move.from, to = move.to;
    removePiece(to);
    if (move.flags & FLAG_CASTLE) {
        if (to > from) movePiece(from + 1, from + 3);
        else movePiece(from - 1, from - 4);
    }
    addPiece(from, undo.movedPiece);
    if (undo.capturedPiece) addPiece(undo.capturedSquare, undo.capturedPiece);
    castling_ = undo.oldCastling;
    epSquare_ = undo.oldEpSquare;
    halfmove_ = undo.oldHalfmove;
    fullmove_ = undo.oldFullmove;
    hash_ = undo.oldHash;
    stateToken_ = undo.oldStateToken;
}

void Position::makeNullMove(Undo& undo) {
    if (nullMoveDepth_ == std::numeric_limits<std::uint8_t>::max())
        throw std::overflow_error("Null-move nesting limit exceeded");

    undo.oldEpSquare = epSquare_;
    undo.oldHash = hash_;
    undo.oldNullMoveDepth = nullMoveDepth_;
    undo.oldStateToken = stateToken_;
    undo.isNullMove = true;
    toggleEnPassantHash();
    epSquare_ = NO_SQUARE;
    // A null move is not a real ply: do not advance the game clocks or repetition history.
    ++nullMoveDepth_;
    side_ ^= 1;
    hash_ ^= Z.side;
    undo.newHash = hash_;
    undo.newStateToken = nextUndoToken(undo.oldStateToken, hash_, epSquare_, halfmove_, fullmove_, nullMoveDepth_);
    stateToken_ = undo.newStateToken;
}

void Position::unmakeNullMove(const Undo& undo) {
    if (!undo.isNullMove || nullMoveDepth_ == 0
        || static_cast<unsigned int>(nullMoveDepth_) != static_cast<unsigned int>(undo.oldNullMoveDepth) + 1
        || hash_ != undo.newHash || stateToken_ != undo.newStateToken) {
        throw std::invalid_argument("Undo does not match the active null move");
    }
    side_ ^= 1;
    epSquare_ = undo.oldEpSquare;
    hash_ = undo.oldHash;
    nullMoveDepth_ = undo.oldNullMoveDepth;
    stateToken_ = undo.oldStateToken;
}

std::vector<Move> Position::legalMoves() {
    auto moves = pseudoMoves(false);
    const int movingSide = side_;
    moves.erase(std::remove_if(moves.begin(), moves.end(), [this, movingSide](const Move& move) {
        // The candidate is already generated internally; do not call the
        // public input validator, which intentionally checks external moves.
        MoveGuard guard(*this, move);
        return inCheck(movingSide);
    }), moves.end());
    return moves;
}

bool Position::isLegalMove(const Move& move) {
    // Resolve caller input to a generated move so forged flags are never trusted.
    Move canonical;
    if (!findPseudoLegalMove(move, canonical)) return false;

    const int movingSide = side_;
    MoveGuard guard(*this, canonical);
    return !inCheck(movingSide);
}

int Position::repetitionCount() const {
    // Repetition has no legal meaning inside a branch created by a synthetic null move.
    if (nullMoveDepth_ != 0) return 0;
    int count = 0;
    const std::size_t reversible = std::min(
        static_cast<std::size_t>(halfmove_) + 1, history_.size());
    for (std::size_t i = 1; i <= reversible; ++i)
        if (history_[history_.size() - i] == hash_) ++count;
    return count;
}

bool Position::isInsufficientMaterial() const {
    if (pieces_[WHITE][PAWN] || pieces_[BLACK][PAWN] || pieces_[WHITE][ROOK] || pieces_[BLACK][ROOK]
        || pieces_[WHITE][QUEEN] || pieces_[BLACK][QUEEN]) return false;
    const int knights = std::popcount(pieces_[WHITE][KNIGHT] | pieces_[BLACK][KNIGHT]);
    const Bitboard bishops = pieces_[WHITE][BISHOP] | pieces_[BLACK][BISHOP];
    const int bishopCount = std::popcount(bishops);
    if (knights + bishopCount <= 1) return true;
    if (knights == 0 && bishopCount > 0) {
        int color = -1;
        Bitboard remaining = bishops;
        while (remaining) {
            const int square = popLsb(remaining);
            const int squareColor = (fileOf(square) + rankOf(square)) & 1;
            if (color == -1) color = squareColor;
            else if (squareColor != color) return false;
        }
        return true;
    }
    return false;
}

Move Position::parseUciMove(const std::string& text, const Position& position, bool* ok) {
    if (ok) *ok = false;
    if (text.size() < 4 || text.size() > 5) return {};
    const int from = parseSquare(std::string_view(text).substr(0, 2));
    const int to = parseSquare(std::string_view(text).substr(2, 2));
    if (from == NO_SQUARE || to == NO_SQUARE) return {};
    const int promo = text.size() == 5 ? promotionType(text[4]) : 0;
    if (text.size() == 5 && promo == 0) return {};
    const Move requested{static_cast<std::uint8_t>(from), static_cast<std::uint8_t>(to),
                         static_cast<std::uint8_t>(promo), 0};
    Move canonical;
    if (!findGeneratedMove(position, requested, canonical)) return {};
    if (ok) *ok = true;
    return canonical;
}

int staticExchangeEvaluation(const Position& position, const Move& move) {
    if (move.from >= BOARD_SQUARE_COUNT || move.to >= BOARD_SQUARE_COUNT || move.from == move.to
        || (move.promotion && (move.promotion < KNIGHT + 1 || move.promotion > QUEEN + 1)))
        return 0;

    const int sideToMove = position.sideToMove();
    const int movingCode = position.pieceAt(move.from);
    if (!isValidPieceCode(movingCode) || codeSide(movingCode) != sideToMove) return 0;

    const int movingType = codeType(movingCode);
    const bool promotion = move.promotion != 0;
    const int promotionRank = sideToMove == WHITE ? 7 : 0;
    if (promotion && (movingType != PAWN || rankOf(move.to) != promotionRank)) return 0;

    int captureSquare = move.to;
    int victimCode = position.pieceAt(move.to);
    if (move.flags & FLAG_EN_PASSANT) {
        const int enPassantRank = sideToMove == WHITE ? 5 : 2;
        if ((move.flags & FLAG_CAPTURE) == 0 || promotion
            || position.epSquare_ != move.to || victimCode != 0
            || movingType != PAWN || rankOf(move.to) != enPassantRank
            || !(pawnAttacks(move.from, sideToMove) & bit(move.to))) return 0;
        captureSquare = move.to + (sideToMove == WHITE ? -8 : 8);
        if (captureSquare < 0 || captureSquare >= BOARD_SQUARE_COUNT) return 0;
        victimCode = position.pieceAt(captureSquare);
        if (!isValidPieceCode(victimCode) || codeSide(victimCode) != (sideToMove ^ 1)
            || codeType(victimCode) != PAWN) return 0;
    } else if (victimCode
        && (!isValidPieceCode(victimCode) || codeSide(victimCode) != (sideToMove ^ 1)
            || codeType(victimCode) == KING)) {
        return 0;
    }

    const int promotionTypeValue = promotion ? static_cast<int>(move.promotion) - 1 : movingType;
    const int promotionGain = move.promotion ? VALUE[promotionTypeValue] - VALUE[PAWN] : 0;
    if (!victimCode) return promotionGain;

    // SEE copies only the compact piece bitboards; the real position is never modified.
    auto pieces = std::array<std::array<Bitboard, PIECE_TYPE_COUNT>, 2>{};
    for (int side = WHITE; side <= BLACK; ++side)
        for (int type = PAWN; type <= KING; ++type)
            pieces[side][type] = position.pieces(side, type);
    Bitboard occupied = position.occupied();
    const Bitboard fromBit = bit(move.from);
    const Bitboard targetBit = bit(move.to);
    const Bitboard capturedBit = bit(captureSquare);

    pieces[sideToMove][movingType] &= ~fromBit;
    pieces[sideToMove ^ 1][codeType(victimCode)] &= ~capturedBit;
    pieces[sideToMove][promotionTypeValue] |= targetBit;
    occupied = (occupied & ~fromBit & ~capturedBit) | targetBit;

    std::array<int, 32> gain{};
    gain[0] = VALUE[codeType(victimCode)] + promotionGain;
    int depth = 0;
    int occupantType = promotionTypeValue;
    int side = sideToMove ^ 1;

    while (depth < static_cast<int>(gain.size()) - 1) {
        const Bitboard diagonal = slidingAttacks(move.to, occupied, true, false);
        const Bitboard straight = slidingAttacks(move.to, occupied, false, true);
        const Bitboard attackers =
            (pawnAttacks(move.to, side ^ 1) & pieces[side][PAWN]) |
            (knightAttacks(move.to) & pieces[side][KNIGHT]) |
            (diagonal & (pieces[side][BISHOP] | pieces[side][QUEEN])) |
            (straight & (pieces[side][ROOK] | pieces[side][QUEEN])) |
            (kingAttacks(move.to) & pieces[side][KING]);

        int attackerSquare = NO_SQUARE;
        int attackerType = NO_SQUARE;
        for (int type = PAWN; type <= KING; ++type) {
            const Bitboard candidates = attackers & pieces[side][type];
            if (candidates) {
                Bitboard remaining = candidates;
                attackerSquare = popLsb(remaining);
                attackerType = type;
                break;
            }
        }
        if (attackerSquare == NO_SQUARE) break;

        // A pawn reaching the last rank becomes a queen in the exchange sequence.
        const bool promotes = attackerType == PAWN && rankOf(move.to) == (side == WHITE ? 7 : 0);
        const int placedType = promotes ? QUEEN : attackerType;
        const int extraPromotionGain = promotes ? VALUE[QUEEN] - VALUE[PAWN] : 0;
        ++depth;
        gain[depth] = VALUE[occupantType] + extraPromotionGain - gain[depth - 1];

        pieces[side ^ 1][occupantType] &= ~targetBit;
        pieces[side][attackerType] &= ~bit(attackerSquare);
        pieces[side][placedType] |= targetBit;
        occupied &= ~bit(attackerSquare);
        occupantType = placedType;
        side ^= 1;

        // A king is the last possible recapturing piece; a legal king capture
        // cannot be followed by a capture of that king.
        if (attackerType == KING) break;
    }

    // Each side may decline the next exchange, so fold the swap list backwards.
    while (depth > 0) {
        gain[depth - 1] = -std::max(-gain[depth - 1], gain[depth]);
        --depth;
    }
    return gain[0];
}

std::string Position::moveToUci(const Move& move) {
    if (move.from >= BOARD_SQUARE_COUNT || move.to >= BOARD_SQUARE_COUNT || move.from == move.to)
        throw std::invalid_argument("Invalid move squares");
    std::string out = squareName(move.from) + squareName(move.to);
    if (move.promotion) {
        const int type = static_cast<int>(move.promotion) - 1;
        if (type < KNIGHT || type > QUEEN)
            throw std::invalid_argument("Invalid promotion piece in move");
        out.push_back(PIECE_CHARS[type]);
    }
    return out;
}

Engine::Engine(std::size_t hashMegabytes)
    : continuationHistory_(4 * CONTINUATION_TABLE_SIZE, 0),
      continuation2History_(CONTINUATION_TABLE_SIZE, 0),
      continuation4History_(CONTINUATION_TABLE_SIZE, 0),
      pawnHistory_(PAWN_HISTORY_SIZE) {
    setHashSize(hashMegabytes);
}

void Engine::setHashSize(std::size_t hashMegabytes) {
    constexpr std::size_t BYTES_PER_MEGABYTE = 1024 * 1024;
    if (hashMegabytes > std::numeric_limits<std::size_t>::max() / BYTES_PER_MEGABYTE)
        throw std::overflow_error("Hash size in megabytes overflows size_t");

    const std::size_t bytes = std::max<std::size_t>(1, hashMegabytes) * BYTES_PER_MEGABYTE;
    const std::size_t requested = std::max<std::size_t>(1024, bytes / sizeof(TTEntry));
    const std::size_t count = std::bit_floor(requested);
    tt_.assign(count, TTEntry{});
    ttMask_ = tt_.size() - 1;
}

void Engine::clearHash() {
    std::fill(tt_.begin(), tt_.end(), TTEntry{});
    age_ = 0;
}

void Engine::newGame() {
    clearHash();
    killers_ = {};
    history_ = {};
    pieceHistory_ = {};
    captureHistory_ = {};
    std::fill(continuationHistory_.begin(), continuationHistory_.end(), 0);
    std::fill(continuation2History_.begin(), continuation2History_.end(), 0);
    std::fill(continuation4History_.begin(), continuation4History_.end(), 0);
    std::fill(pawnHistory_.begin(), pawnHistory_.end(), PawnHistoryBucket{});
    correctionHistory_ = {};
    lowPlyHistory_ = {};
    counterMoves_ = {};
    nodes_ = 0;
    nodeLimit_ = 0;
    startTime_ = {};
    deadline_ = {};
    resetStop();
}

void Engine::checkStop() {
    if (stop_.load(std::memory_order_relaxed)) throw SearchStopped{};
    if (nodeLimit_ && nodes_ >= nodeLimit_) throw SearchStopped{};
    if ((nodes_ & 1023ULL) == 0 && std::chrono::steady_clock::now() >= deadline_)
        throw SearchStopped{};
}

bool Engine::getDrawOrMateScore(Position& position, bool inCheck, int ply, int& score) const {
    if (!position.nullMoveDepth_ && position.halfmove_ >= FIFTY_MOVE_RULE_PLIES) {
        score = !inCheck || hasLegalMove(position) ? 0 : -MATE_SCORE + ply;
        return true;
    }
    if (position.isInsufficientMaterial() || position.repetitionCount() >= 3) {
        score = 0;
        return true;
    }
    return false;
}

int Engine::scoreFromTT(int score, int ply) const {
    return scoreToTT(score, -ply);
}
int Engine::scoreToTT(int score, int ply) const {
    if (score > MATE_SCORE_THRESHOLD) return score + ply;
    if (score < -MATE_SCORE_THRESHOLD) return score - ply;
    return score;
}

std::uint64_t Engine::transpositionKey(const Position& position) const {
    // The 50-move counter affects draw outcomes but is not part of repetition identity.
    const std::size_t rule50 = static_cast<std::size_t>(std::clamp(position.halfmove_, 0, FIFTY_MOVE_RULE_PLIES));
    return position.hash_ ^ Z.rule50[rule50];
}

const Engine::TTEntry* Engine::probeTT(std::uint64_t key) const {
    if (tt_.empty()) return nullptr;
    const TTEntry& entry = tt_[key & ttMask_];
    return entry.bound && entry.key == key ? &entry : nullptr;
}

void Engine::storeTT(std::uint64_t key, int depth, int score, Bound bound, const Move& move, int ply) {
    if (tt_.empty()) return;
    TTEntry& entry = tt_[key & ttMask_];
    if (entry.bound && entry.key != key && entry.age == age_ && entry.depth > depth + 2) return;
    if (entry.key == key && entry.depth > depth && bound != EXACT) return;
    entry.key = key;
    entry.move = move;
    entry.score = static_cast<std::int16_t>(std::clamp(scoreToTT(score, ply), -32760, 32760));
    entry.depth = static_cast<std::int8_t>(std::clamp(depth, -1, 127));
    entry.bound = bound;
    entry.age = age_;
}

int Engine::evaluate(const Position& position) const {
    int score = 0;
    int phase = 0;
    constexpr int phaseValue[6]{0, 1, 1, 2, 4, 0};
    // Calculate phase from both armies before scoring either king, avoiding color-order bias.
    for (int side = 0; side < 2; ++side)
        for (int type = PAWN; type <= KING; ++type)
            phase += phaseValue[type] * std::popcount(position.pieces_[side][type]);

    for (int side = 0; side < 2; ++side) {
        const int sign = side == WHITE ? 1 : -1;
        for (int type = PAWN; type <= KING; ++type) {
            Bitboard pieces = position.pieces_[side][type];
            while (pieces) {
                const int square = popLsb(pieces);
                const int file = fileOf(square);
                const int rank = rankOf(square);
                const int relativeRank = side == WHITE ? rank : 7 - rank;
                const int centerDistance = std::abs(file * 2 - 7) + std::abs(rank * 2 - 7);
                score += sign * VALUE[type];
                switch (type) {
                    case PAWN:
                        score += sign * (relativeRank * 8 + (3 - std::abs(3 - file)) * 2);
                        break;
                    case KNIGHT:
                        score += sign * (28 - centerDistance * 4);
                        break;
                    case BISHOP:
                        score += sign * (18 - centerDistance * 2);
                        break;
                    case ROOK:
                        if (relativeRank == 6) score += sign * 18;
                        break;
                    case QUEEN:
                        score += sign * (8 - centerDistance);
                        break;
                    case KING:
                        // The king seeks shelter in the middlegame and activity in the endgame.
                        score += sign * (phase > 12 ? -centerDistance * 3 : 22 - centerDistance * 5);
                        break;
                }
            }
        }
        if (std::popcount(position.pieces_[side][BISHOP]) >= 2) score += sign * 28;
    }
    // Pawn structure: isolated pawns are targets; passed pawns gain value as they advance.
    constexpr std::array<int, 8> PASSED_PAWN_BONUS{0, 0, 8, 16, 28, 45, 70, 110};
    constexpr Bitboard FILE_A = 0x0101010101010101ULL;
    for (int side = WHITE; side <= BLACK; ++side) {
        const int sign = side == WHITE ? 1 : -1;
        const Bitboard ownPawns = position.pieces_[side][PAWN];
        const Bitboard enemyPawns = position.pieces_[side ^ 1][PAWN];
        Bitboard pawns = ownPawns;
        while (pawns) {
            const int square = popLsb(pawns);
            const int file = fileOf(square);
            const int rank = rankOf(square);
            const int relativeRank = side == WHITE ? rank : 7 - rank;

            const Bitboard adjacentFiles =
                (file > 0 ? FILE_A << (file - 1) : 0)
                | (file < 7 ? FILE_A << (file + 1) : 0);
            if (!(ownPawns & adjacentFiles)) score -= sign * 12;

            bool passed = true;
            Bitboard enemy = enemyPawns;
            while (enemy) {
                const int enemySquare = popLsb(enemy);
                if (std::abs(file - fileOf(enemySquare)) <= 1
                    && (side == WHITE ? rankOf(enemySquare) > rank
                                      : rankOf(enemySquare) < rank)) {
                    passed = false;
                    break;
                }
            }
            if (passed) {
                score += sign * PASSED_PAWN_BONUS[relativeRank];
                if (pawnAttacks(square, side ^ 1) & ownPawns) score += sign * 8;
            }
        }
    }

    // Doubled pawns remain a separate penalty because they can also be isolated or passed.
    for (int file = 0; file < 8; ++file) {
        const Bitboard fileMask = FILE_A << file;
        for (int side = WHITE; side <= BLACK; ++side) {
            const int count = std::popcount(position.pieces_[side][PAWN] & fileMask);
            if (count > 1) score += (side == WHITE ? -1 : 1) * (count - 1) * 12;
        }
    }
    return position.side_ == WHITE ? score : -score;
}

void Engine::updateHistoryValue(std::int16_t& value, int bonus) {
    // עדכון Gravity: ההשפעה של הצלחה/כישלון נחלשת כשהערך כבר קיצוני.
    constexpr int limit = 16000;
    bonus = std::clamp(bonus, -4096, 4096);
    const int current = value;
    const int next = current + bonus - current * std::abs(bonus) / limit;
    value = static_cast<std::int16_t>(std::clamp(next, -limit, limit));
}

int Engine::continuationContext(bool previousInCheck, bool previousCapture) {
    return (previousInCheck ? 2 : 0) | (previousCapture ? 1 : 0);
}

void Engine::preparePawnHistory(const Position& position) {
    const std::uint64_t key = position.pawnHash_;
    PawnHistoryBucket& bucket = pawnHistory_[key & PAWN_HISTORY_MASK];
    if (bucket.key != key) {
        bucket.key = key;
        bucket.values.fill(0);
        correctionHistory_[WHITE][key & PAWN_HISTORY_MASK] = 0;
        correctionHistory_[BLACK][key & PAWN_HISTORY_MASK] = 0;
    }
}

int Engine::correctedEvaluation(const Position& position, int rawEvaluation) {
    const std::size_t index = position.pawnHash_ & PAWN_HISTORY_MASK;
    preparePawnHistory(position);
    // תיקון קטן בלבד; אין לאפשר להיסטוריה להחליף את ההערכה או לקבוע מט.
    return std::clamp(rawEvaluation + correctionHistory_[position.side_][index] / 8,
                      -MATE_SCORE_THRESHOLD, MATE_SCORE_THRESHOLD);
}

void Engine::updateCorrectionHistory(const Position& position, int rawEvaluation,
                                     int searchScore, int depth) {
    const std::size_t index = position.pawnHash_ & PAWN_HISTORY_MASK;
    preparePawnHistory(position);
    const int difference = searchScore - rawEvaluation;
    const int bonus = std::clamp(difference * std::max(1, depth) / 32, -64, 64);
    std::int16_t& value = correctionHistory_[position.side_][index];
    const int updated = static_cast<int>(value) + bonus
                      - static_cast<int>(value) * std::abs(bonus) / 1024;
    value = static_cast<std::int16_t>(std::clamp(updated, -1024, 1024));
}

void Engine::updateQuietHistory(const Position& position, const Move& move,
                                const SearchHistoryContext& previous, int ply, int bonus) {
    const int side = position.side_;
    const int movingPiece = position.board_[move.from];
    if (!isValidPieceCode(movingPiece)) return;
    updateHistoryValue(history_[side][move.from][move.to], bonus);
    updateHistoryValue(pieceHistory_[movingPiece - 1][move.to], bonus);

    const std::size_t pawnIndex = position.pawnHash_ & PAWN_HISTORY_MASK;
    preparePawnHistory(position);
    updateHistoryValue(pawnHistory_[pawnIndex].values[pieceMoveHistoryIndex(movingPiece, move.to)], bonus);

    if (ply >= 0 && ply < LOW_PLY_HISTORY_SIZE)
        updateHistoryValue(lowPlyHistory_[ply][side][move.from][move.to], bonus);

    // Each continuation table learns which move tends to work after an earlier move.
    // Distances 1, 2 and 4 are deliberately separate, as in modern alpha-beta engines.
    for (const int distance : CONTINUATION_DISTANCES) {
        const PreviousMoveContext& context = previous[distance];
        const int previousPiece = context.pieceCode;
        if (context.move.isNull() || !isValidPieceCode(previousPiece)) continue;
        const std::size_t index = continuationHistoryIndex(previousPiece, context.move.to, movingPiece, move.to);
        if (distance == 0) {
            const int kind = continuationContext(context.inCheck, context.capture);
            updateHistoryValue(continuationHistory_[static_cast<std::size_t>(kind) * CONTINUATION_TABLE_SIZE + index], bonus);
            if (bonus > 0) counterMoves_[previousPiece - 1][context.move.to] = move;
        } else if (distance == 1) {
            updateHistoryValue(continuation2History_[index], bonus);
        } else {
            updateHistoryValue(continuation4History_[index], bonus);
        }
    }
}
void Engine::updateCaptureHistory(const Position& position, const Move& move, int bonus) {
    const int movingPiece = position.board_[move.from];
    const int victimPiece = capturedPieceCode(position.side_, position.board_[move.to], move);
    if (!isValidPieceCode(movingPiece) || !isValidPieceCode(victimPiece)) return;
    const int attacked = position.isSquareAttacked(move.to, position.side_ ^ 1) ? 1 : 0;
    updateHistoryValue(captureHistory_[movingPiece - 1][move.to][attacked][codeType(victimPiece)], bonus);
}

int Engine::quietHistoryScore(int side, const Move& move, int movingPiece,
                                 const SearchHistoryContext& previous) const {
    if (!isValidPieceCode(movingPiece)) return 0;

    int score = history_[side][move.from][move.to] + pieceHistory_[movingPiece - 1][move.to];
    for (const int distance : CONTINUATION_DISTANCES) {
        const PreviousMoveContext& context = previous[distance];
        if (context.move.isNull() || !isValidPieceCode(context.pieceCode)) continue;
        const std::size_t index = continuationHistoryIndex(context.pieceCode, context.move.to, movingPiece, move.to);
        if (distance == 0)
            score += continuationHistory_[static_cast<std::size_t>(continuationContext(context.inCheck, context.capture)) * CONTINUATION_TABLE_SIZE + index];
        else if (distance == 1)
            score += continuation2History_[index];
        else
            score += continuation4History_[index];
    }
    return score;
}

int Engine::moveScore(const Position& position, const Move& move, const Move& ttMove,
                      const SearchHistoryContext& previous, int ply) const {
    if (move == ttMove && !ttMove.isNull()) return 2'000'000;

    const int movingPiece = position.board_[move.from];
    const int victimCode = capturedPieceCode(position.side_, position.board_[move.to], move);
    if (move.promotion) {
        const int promotionScore = 1'500'000 + VALUE[move.promotion - 1] * 10;
        return promotionScore + (victimCode ? staticExchangeEvaluation(position, move) * 8 : 0);
    }
    if (victimCode) {
        const int see = staticExchangeEvaluation(position, move);
        const int attacked = position.isSquareAttacked(move.to, position.side_ ^ 1) ? 1 : 0;
        const int captureHistory = isValidPieceCode(movingPiece)
            ? captureHistory_[movingPiece - 1][move.to][attacked][codeType(victimCode)] : 0;
        // The learned move prior cannot promote a losing capture above quiet moves.
        return see >= 0 ? 1'000'000 + see * 32 + VALUE[codeType(victimCode)] + captureHistory
                        : -100'000 + see * 32 + VALUE[codeType(victimCode)] + captureHistory;
    }
    if (ply < MAX_PLY) {
        if (killers_[ply][0] == move) return 900'000;
        if (killers_[ply][1] == move) return 800'000;
    }
    const PreviousMoveContext& last = previous[0];
    if (!last.move.isNull() && isValidPieceCode(last.pieceCode)
        && counterMoves_[last.pieceCode - 1][last.move.to] == move)
        return 750'000;
    if (!isValidPieceCode(movingPiece)) return 0;

    int score = quietHistoryScore(position.side_, move, movingPiece, previous);
    const PawnHistoryBucket& pawnBucket = pawnHistory_[position.pawnHash_ & PAWN_HISTORY_MASK];
    if (pawnBucket.key == position.pawnHash_)
        score += pawnBucket.values[pieceMoveHistoryIndex(movingPiece, move.to)];
    if (ply < LOW_PLY_HISTORY_SIZE) score += lowPlyHistory_[ply][position.side_][move.from][move.to];
    return score;
}

void Engine::orderMoves(const Position& position, std::vector<Move>& moves, const Move& ttMove,
                        const SearchHistoryContext& previous, int ply) {
    struct ScoredMove { int score; std::size_t order; Move move; };
    // A stack buffer avoids one heap allocation in each search node.
    std::array<ScoredMove, 256> scored{};
    if (moves.size() > scored.size()) {
        std::stable_sort(moves.begin(), moves.end(), [&](const Move& a, const Move& b) {
            return moveScore(position, a, ttMove, previous, ply)
                 > moveScore(position, b, ttMove, previous, ply);
        });
        return;
    }
    for (std::size_t i = 0; i < moves.size(); ++i)
        scored[i] = {moveScore(position, moves[i], ttMove, previous, ply), i, moves[i]};
    std::sort(scored.begin(), scored.begin() + static_cast<std::ptrdiff_t>(moves.size()),
        [](const ScoredMove& a, const ScoredMove& b) {
            return a.score != b.score ? a.score > b.score : a.order < b.order;
        });
    for (std::size_t i = 0; i < moves.size(); ++i) moves[i] = scored[i].move;
}
int Engine::quiescence(Position& position, int alpha, int beta, int ply, int qPly) {
    ++nodes_;
    checkStop();
    const bool check = position.inCheck(position.side_);
    int drawOrMateScore;
    if (getDrawOrMateScore(position, check, ply, drawOrMateScore)) return drawOrMateScore;
    // A quiescence-depth cap may stop quiet positions, but never a checked side:
    // evaluating while in check would let the search stand pat without making an evasion.
    if (ply >= MAX_PLY - 1 || (qPly >= MAX_QUIESCENCE_PLY && !check)) {
        if (!hasLegalMove(position)) return check ? -MATE_SCORE + ply : 0;
        return evaluate(position);
    }

    int best = check ? -INF_SCORE : correctedEvaluation(position, evaluate(position));
    if (!check) {
        // Quiescence stand-pat is not legal in stalemate: no legal move means draw.
        if (best >= beta) return hasLegalMove(position) ? beta : 0;
        if (best > alpha) alpha = best;
    }
    auto moves = position.pseudoMoves(!check);
    orderMoves(position, moves, Move{}, SearchHistoryContext{}, ply);
    int legalCount = 0;
    for (const Move& move : moves) {
        const int see = (!check && !move.promotion)
            ? staticExchangeEvaluation(position, move) : 0;
        int score;
        {
            MoveGuard guard(position, move);
            if (position.inCheck(position.side_ ^ 1)) continue;
            ++legalCount;
            const bool givesCheck = position.inCheck(position.side_);
            // Conservative SEE pruning: keep promotions and checking captures even when SEE is negative.
            if (!check && !move.promotion && !givesCheck && see < -80 - 16 * qPly) continue;
            score = -quiescence(position, -beta, -alpha, ply + 1, qPly + 1);
        }
        if (score > best) best = score;
        if (score > alpha) alpha = score;
        if (alpha >= beta) break;
    }
    if (check && legalCount == 0) return -MATE_SCORE + ply;
    if (!check && legalCount == 0 && !hasLegalMove(position)) return 0;
    return best;
}

int Engine::negamax(Position& position, int depth, int alpha, int beta, int ply, bool allowNull,
                    int checkExtensionBudget, const SearchHistoryContext& previous) {
    ++nodes_;
    checkStop();
    const int originalAlpha = alpha;
    const bool check = position.inCheck(position.side_);
    int drawOrMateScore;
    if (getDrawOrMateScore(position, check, ply, drawOrMateScore)) return drawOrMateScore;
    if (ply >= MAX_PLY - 1) {
        if (!hasLegalMove(position)) return check ? -MATE_SCORE + ply : 0;
        return evaluate(position);
    }
    // Allow one check extension in a consecutive checking sequence, then reset after a quiet node.
    int childExtensionBudget = check ? checkExtensionBudget : 1;
    if (check && depth > 0 && childExtensionBudget > 0) {
        ++depth;
        --childExtensionBudget;
    }
    if (depth <= 0) return quiescence(position, alpha, beta, ply, 0);

    const std::uint64_t key = transpositionKey(position);
    const TTEntry* tt = probeTT(key);
    Move ttMove{};
    if (tt) {
        ttMove = tt->move;
        const int ttScore = scoreFromTT(tt->score, ply);
        if (tt->depth >= depth) {
            if (tt->bound == EXACT) return ttScore;
            if (tt->bound == LOWER && ttScore >= beta) return ttScore;
            if (tt->bound == UPPER && ttScore <= alpha) return ttScore;
        }
    }

    const bool pvNode = beta - alpha > 1;
    const int rawStaticEval = check ? 0 : evaluate(position);
    const int staticEval = check ? -INF_SCORE : correctedEvaluation(position, rawStaticEval);

    // Reverse Futility Pruning: אם ההערכה כבר גבוהה בהרבה מהסף, חיפוש מלא מיותר.
    if (!check && !pvNode && depth <= 5 && beta < MATE_SCORE_THRESHOLD) {
        const int margin = 92 * depth;
        if (staticEval - margin >= beta) return staticEval - margin;
    }

    // Razoring: בעומק קטן, אם ההערכה רחוקה מתחת ל-alpha, בדיקת שקט קובעת אם אפשר לחתוך.
    if (!check && !pvNode && depth <= 3 && staticEval + 135 * depth <= alpha) {
        const int razorScore = quiescence(position, alpha, beta, ply, 0);
        if (razorScore <= alpha) return razorScore;
    }

    // Null-move pruning is disabled in check and in pawn-only / low-material endings.
    const int nonPawn = std::popcount(position.occupancy_[position.side_] & ~position.pieces_[position.side_][PAWN] & ~position.pieces_[position.side_][KING]);
    if (allowNull && !check && depth >= 3 && nonPawn >= 2 && beta < MATE_SCORE_THRESHOLD) {
        int score;
        {
            NullMoveGuard guard(position);
            const int reduction = 2 + depth / 5;
            score = -negamax(position, depth - 1 - reduction, -beta, -beta + 1,
                             ply + 1, false, 0, SearchHistoryContext{});
        }
        if (score >= beta) return beta;
    }

    auto moves = position.pseudoMoves(false);
    orderMoves(position, moves, ttMove, previous, ply);
    int legalCount = 0;
    int bestScore = -INF_SCORE;
    Move bestMove{};
    // שומרים את המהלכים השקטים שנבדקו קודם בצומת הזה.
    // אם מהלך מאוחר גורם לחיתוך בטא, נחזק אותו ונחליש מעט את החלופות שנכשלו.
    std::array<Move, 256> triedQuiets{};
    std::size_t triedQuietCount = 0;
    std::array<Move, 256> triedCaptures{};
    std::size_t triedCaptureCount = 0;
    for (const Move& move : moves) {
        const bool capture = (move.flags & FLAG_CAPTURE) != 0;
        const bool quiet = !capture && !move.promotion;
        int score;
        {
            MoveGuard guard(position, move);
            if (position.inCheck(position.side_ ^ 1)) continue;
            ++legalCount;
            const bool givesCheck = position.inCheck(position.side_);
            const int movingPiece = position.board_[move.to];
            const int historyScore = quiet
                ? quietHistoryScore(position.side_ ^ 1, move, movingPiece, previous)
                : 0;
            // Save the current move in the rolling context before descending.
            SearchHistoryContext childHistory = previous;
            for (std::size_t i = childHistory.size() - 1; i > 0; --i)
                childHistory[i] = previous[i - 1];
            childHistory[0] = {move, static_cast<std::uint8_t>(movingPiece), check, capture};
            // Late Move Pruning: מהלכים שקטים מאוחרים עם היסטוריה שלילית נחתכים רק בצמתים לא-PV.
            if (!pvNode && !check && depth <= 4 && quiet && !givesCheck && move != ttMove
                && legalCount > 4 + depth * depth && historyScore < -5000) continue;

            int reduction = 0;
            if (legalCount >= 4 && depth >= 3 && quiet && !check && !givesCheck && move != ttMove && ply > 0) {
                // LMR: מהלכים מאוחרים נבדקים בעומק מופחת; ההיסטוריה מתאימה את גודל ההפחתה.
                // מהלך עם היסטוריה חיובית נבדק עמוק יותר, ומהלך עם היסטוריה שלילית — עמוק פחות.
                reduction = 1 + (depth >= 4 && legalCount >= 6 ? 1 : 0)
                              + (depth >= 7 && legalCount >= 12 ? 1 : 0);
                if (historyScore >= 18000) --reduction;
                else if (historyScore <= -18000) ++reduction;
                if (beta - alpha > 1 && reduction > 1) --reduction;
                reduction = std::clamp(reduction, 1, depth - 2);
            }
            if (legalCount == 1)
                score = -negamax(position, depth - 1, -beta, -alpha, ply + 1, true,
                                 childExtensionBudget, childHistory);
            else {
                score = -negamax(position, depth - 1 - reduction, -alpha - 1, -alpha,
                                 ply + 1, true, childExtensionBudget, childHistory);
                if (reduction && score > alpha)
                    score = -negamax(position, depth - 1, -alpha - 1, -alpha, ply + 1,
                                     true, childExtensionBudget, childHistory);
                if (score > alpha && score < beta)
                    score = -negamax(position, depth - 1, -beta, -alpha, ply + 1,
                                     true, childExtensionBudget, childHistory);
            }
        }

        if (score > bestScore) { bestScore = score; bestMove = move; }
        if (score > alpha) alpha = score;
        if (alpha >= beta) {
            const int bonus = std::min(4096, depth * depth * 32);
            const int malus = -bonus / 2;
            if (quiet) {
                if (ply < MAX_PLY && !(killers_[ply][0] == move)) {
                    killers_[ply][1] = killers_[ply][0];
                    killers_[ply][0] = move;
                }
                // המהלך השקט שגרם לחיתוך מקבל חיזוק בכל סוגי ההיסטוריה.
                updateQuietHistory(position, move, previous, ply, bonus);
                // מהלכים שקטים שנבדקו לפניו ולא הצליחו מקבלים קנס בכל אותן טבלאות.
                for (std::size_t i = 0; i < triedQuietCount; ++i)
                    updateQuietHistory(position, triedQuiets[i], previous, ply, malus);
            } else if (capture) {
                // היסטוריית הכאות לומדת אילו צירופי כלי/יעד/כלי נאכל מובילים לחיתוך.
                updateCaptureHistory(position, move, bonus);
                for (std::size_t i = 0; i < triedCaptureCount; ++i)
                    updateCaptureHistory(position, triedCaptures[i], malus);
            }
            break;
        }
        if (quiet && triedQuietCount < triedQuiets.size())
            triedQuiets[triedQuietCount++] = move;
        else if (capture && triedCaptureCount < triedCaptures.size())
            triedCaptures[triedCaptureCount++] = move;
    }
    if (legalCount == 0) return check ? -MATE_SCORE + ply : 0;
    const Bound bound = bestScore <= originalAlpha ? UPPER : (bestScore >= beta ? LOWER : EXACT);
    if (!check && bound == EXACT && depth >= 2 && std::abs(bestScore) < MATE_SCORE_THRESHOLD)
        updateCorrectionHistory(position, rawStaticEval, bestScore, depth);
    storeTT(key, depth, bestScore, bound, bestMove, ply);
    return bestScore;
}

int Engine::searchRoot(Position& position, std::vector<Move>& moves, int depth, int alpha, int beta, Move& bestMove) {
    const int originalAlpha = alpha;
    int bestScore = -INF_SCORE;
    const bool rootInCheck = position.inCheck(position.side_);
    const TTEntry* tt = probeTT(transpositionKey(position));
    const Move ttMove = tt ? tt->move : Move{};
    orderMoves(position, moves, ttMove, SearchHistoryContext{}, 0);
    for (std::size_t index = 0; index < moves.size(); ++index) {
        const Move move = moves[index];
        int score;
        {
            MoveGuard guard(position, move);
            SearchHistoryContext childHistory{};
            const bool rootCapture = (move.flags & FLAG_CAPTURE) != 0;
            childHistory[0] = {move, static_cast<std::uint8_t>(position.board_[move.to]), rootInCheck, rootCapture};
            if (index == 0)
                score = -negamax(position, depth - 1, -beta, -alpha, 1, true, 1, childHistory);
            else {
                score = -negamax(position, depth - 1, -alpha - 1, -alpha, 1, true, 1, childHistory);
                if (score > alpha && score < beta)
                    score = -negamax(position, depth - 1, -beta, -alpha, 1, true, 1, childHistory);
            }
        }
        if (score > bestScore) { bestScore = score; bestMove = move; }
        if (score > alpha) alpha = score;
        if (alpha >= beta) break;
    }
    storeTT(transpositionKey(position), depth, bestScore,
            bestScore <= originalAlpha ? UPPER : (bestScore >= beta ? LOWER : EXACT), bestMove, 0);
    return bestScore;
}

SearchResult Engine::search(Position position, const SearchLimits& limits) {
    nodes_ = 0;
    nodeLimit_ = limits.nodeLimit;
    startTime_ = std::chrono::steady_clock::now();
    deadline_ = limits.moveTimeMs > 0 ? startTime_ + std::chrono::milliseconds(limits.moveTimeMs) : std::chrono::steady_clock::time_point::max();
    ++age_;
    SearchResult result;
    auto rootMoves = position.legalMoves();
    if (rootMoves.empty() || position.halfmove_ >= FIFTY_MOVE_RULE_PLIES || position.isInsufficientMaterial() || position.repetitionCount() >= 3) {
        result.score = rootMoves.empty() && position.inCheck(position.side_) ? -MATE_SCORE : 0;
        return result;
    }
    result.bestMove = rootMoves.front();
    result.hasMove = true;
    int previousScore = 0;
    const int maxDepth = std::clamp(limits.depth, 1, 64);
    try {
        for (int depth = 1; depth <= maxDepth; ++depth) {
            int window = 35;
            int alpha = depth >= 4 ? std::max(-INF_SCORE, previousScore - window) : -INF_SCORE;
            int beta = depth >= 4 ? std::min(INF_SCORE, previousScore + window) : INF_SCORE;
            Move currentBest = result.bestMove;
            int score;
            while (true) {
                score = searchRoot(position, rootMoves, depth, alpha, beta, currentBest);
                if (score <= alpha && alpha > -INF_SCORE) {
                    window *= 2;
                    alpha = std::max(-INF_SCORE, alpha - window);
                    continue;
                }
                if (score >= beta && beta < INF_SCORE) {
                    window *= 2;
                    beta = std::min(INF_SCORE, beta + window);
                    continue;
                }
                break;
            }
            result.bestMove = currentBest;
            result.score = score;
            result.depth = depth;
            previousScore = score;
            if (std::abs(score) >= MATE_SCORE_THRESHOLD) break;
        }
    } catch (const SearchStopped&) {
        // A stop/time/node limit keeps the last fully completed iteration.
    }
    result.nodes = nodes_;
    result.timeMs = static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - startTime_).count());
    return result;
}

std::uint64_t Engine::perft(Position& position, int depth) {
    if (depth <= 0) return 1;
    if (depth > MAX_PERFT_DEPTH)
        throw std::invalid_argument("Perft depth exceeds the supported maximum");
    std::uint64_t nodes = 0;
    auto moves = position.pseudoMoves(false);
    for (const Move& move : moves) {
        MoveGuard guard(position, move);
        if (!position.inCheck(position.side_ ^ 1))
            nodes += depth == 1 ? 1 : perft(position, depth - 1);
    }
    return nodes;
}

} // namespace v32
