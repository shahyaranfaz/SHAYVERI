// Browser front end for the engine. It replaces src/uci.cpp in the WebAssembly
// build: the page's worker calls these functions instead of writing UCI, and
// everything runs on that one worker thread.

#include "attacks.h"
#include "board.h"
#include "make.h"
#include "move_gen.h"
#include "move_io.h"
#include "nnue.h"
#include "opening_book.h"
#include "position_rules.h"
#include "search.h"
#include "tt.h"
#include "zobrist.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <emscripten/emscripten.h>
#include <sstream>
#include <string>
#include <vector>

using namespace SHAYVERI;

namespace {

constexpr SIZE_T HASH_MB = 32;

SearchContext context{TT};
SearchWorker worker;
std::string reply;

// Nodes per millisecond of the last search. It turns a time budget into the
// node limit that stops a search partway through an iteration, because no
// second thread is available to watch the clock.
double nodes_per_ms = 150.0;

struct Game {
    Board board;
    std::vector<U64> keys;
    std::vector<std::string> san;
    std::string last_move;
};

const char *finish(const std::ostringstream &out) {
    reply = out.str();
    return reply.c_str();
}

std::string square_name(Square s) {
    return {static_cast<char>('a' + get_file(s)), static_cast<char>('1' + get_rank(s))};
}

std::string to_san(Board &board, Move move) {
    static constexpr char LETTERS[] = " PNBRQK";
    const Square from = move_from(move);
    const Square to = move_to(move);
    const PieceType type = get_type(board.get_piece(from));
    const bool capture = board.get_piece(to) != NONE_PIECE || is_ep_move(move);

    std::string san;
    if (type == KING && std::abs(from - to) == 2) {
        san = to > from ? "O-O" : "O-O-O";
    } else if (type == PAWN) {
        if (capture) san = square_name(from).substr(0, 1) + "x";
        san += square_name(to);
        if (is_promo(move)) san += std::string("=") + LETTERS[move_promo(move)];
    } else {
        san = LETTERS[type];
        bool ambiguous = false;
        bool same_file = false;
        bool same_rank = false;
        const MoveList legal = generate_legal_moves(board);
        for (int i = 0; i < legal.count; ++i) {
            const Square other = move_from(legal.moves[i]);
            if (other == from || move_to(legal.moves[i]) != to || board.get_piece(other) != board.get_piece(from))
                continue;
            ambiguous = true;
            same_file |= get_file(other) == get_file(from);
            same_rank |= get_rank(other) == get_rank(from);
        }
        if (ambiguous) {
            const std::string origin = square_name(from);
            if (!same_file)
                san += origin[0];
            else if (!same_rank)
                san += origin[1];
            else
                san += origin;
        }
        if (capture) san += "x";
        san += square_name(to);
    }

    Undo undo;
    make_legal_move(board, move, undo);
    if (PositionRules::is_in_check(board)) san += generate_legal_moves(board).count == 0 ? "#" : "+";
    unmake_move(board, move, undo);
    return san;
}

// Replays a space-separated list of UCI moves from the starting position.
// An illegal move ends the replay, so the caller sees the last valid position.
Game replay(const char *moves, bool with_san) {
    Game game;
    set_startpos(game.board);
    game.keys.push_back(PositionRules::repetition_key(game.board));

    std::istringstream input(moves);
    std::string text;
    while (input >> text) {
        const Move move = uci_to_move(game.board, text);
        if (move == MOVE_NONE) break;
        if (with_san) game.san.push_back(to_san(game.board, move));
        Undo undo;
        make_legal_move(game.board, move, undo);
        game.keys.push_back(PositionRules::repetition_key(game.board));
        game.last_move = text;
    }
    return game;
}

const char *game_status(Game &game, int legal_count) {
    if (legal_count == 0) return PositionRules::is_in_check(game.board) ? "checkmate" : "stalemate";
    if (PositionRules::has_insufficient_material(game.board)) return "material";
    if (game.board.half_move >= 100) return "fifty";
    if (PositionRules::is_threefold_repetition(game.keys, game.keys.back())) return "repetition";
    return "playing";
}

int static_eval(const Board &board, Colour perspective) {
    NNUE::Accumulator accumulator;
    accumulator.refresh(board);
    return NNUE::evaluate(perspective, __builtin_popcountll(board.occupied), accumulator);
}

int output_bucket(const Board &board) {
    return NNUE::output_bucket_count() == 1 ? 0 : NNUE::material_bucket(__builtin_popcountll(board.occupied));
}

double to_centipawns(double output) {
    return output * NNUE::OUTPUT_SCALE / (NNUE::L1_SCALE * NNUE::L1_SCALE);
}

double output_constant(const Board &board) {
    return NNUE::output_bias[output_bucket(board)];
}

struct Neuron {
    int total;   // Sum of the weights of the pieces on the board
    int output;  // The total after SCReLU, 0-255
    int weight;  // Output weight for the side to move
    double push; // Effect on the evaluation, in centipawns for White
};

Neuron read_neuron(const Board &board, const NNUE::Accumulator &accumulator, int view, int index) {
    Neuron neuron{};
    neuron.total = accumulator.vals[view][index];
    const int clipped = std::clamp(neuron.total, 0, NNUE::L1_SCALE);
    neuron.output = clipped * clipped / NNUE::L1_SCALE;
    const int offset = view == static_cast<int>(board.side_to_move) ? 0 : NNUE::MAX_HIDDEN_SIZE;
    neuron.weight = NNUE::output_weights[output_bucket(board)][offset + index];
    neuron.push = to_centipawns(static_cast<double>(neuron.output) * neuron.weight);
    if (board.side_to_move == BLACK) neuron.push = -neuron.push;
    return neuron;
}

} // namespace

extern "C" {

// Loads the network that the page has written to the in-memory file system.
// Returns an empty string on success.
EMSCRIPTEN_KEEPALIVE const char *sv_init(const char *net_path) {
    Zobrist::init();
    init_attacks();
    reply.clear();
    if (!NNUE::load(net_path, reply)) return reply.c_str();
    TT.resize(HASH_MB);
    return "";
}

EMSCRIPTEN_KEEPALIVE void sv_new_game() {
    TT.clear();
    context.clear_histories();
    worker.clear_histories();
}

EMSCRIPTEN_KEEPALIVE const char *sv_state(const char *moves) {
    Game game = replay(moves, true);
    const MoveList legal = generate_legal_moves(game.board);

    std::ostringstream out;
    out << "{\"fen\":\"" << get_board_fen(game.board) << "\",\"turn\":\""
        << (game.board.side_to_move == WHITE ? 'w' : 'b') << "\",\"check\":"
        << (PositionRules::is_in_check(game.board) ? "true" : "false") << ",\"status\":\""
        << game_status(game, legal.count) << "\",\"legal\":[";
    for (int i = 0; i < legal.count; ++i)
        out << (i ? "," : "") << '"' << move_to_uci(legal.moves[i]) << '"';
    out << "],\"san\":[";
    for (std::size_t i = 0; i < game.san.size(); ++i)
        out << (i ? "," : "") << '"' << game.san[i] << '"';
    out << "]}";
    return finish(out);
}

// Searches for about think_ms and prints a UCI info line per finished depth.
EMSCRIPTEN_KEEPALIVE const char *sv_go(const char *moves, int think_ms, int use_book) {
    Game game = replay(moves, false);
    std::ostringstream out;

    if (use_book) {
        if (const BookEntry *entry = probe_book(game.board.hash)) {
            if (const Move move = uci_to_move(game.board, entry->move); move != MOVE_NONE) {
                out << "{\"move\":\"" << move_to_uci(move) << "\",\"book\":true}";
                return finish(out);
            }
        }
    }

    context.stop = false;
    context.nodes = 0;
    context.tb_hits = 0;
    context.node_limit = static_cast<U64>(std::max(1.0, nodes_per_ms * think_ms));
    TT.new_search();

    const double start = emscripten_get_now();
    const SearchResult result = search(context, worker, game.board, 64,
                                       SearchRequest{
                                           .repetition = game.keys,
                                           .on_iteration =
                                               [&](int, Move, int, U64 nodes, I64, double) {
                                                   const double elapsed = emscripten_get_now() - start;
                                                   const double left = think_ms - elapsed;
                                                   // The next depth rarely finishes in the last third of the budget.
                                                   if (left < think_ms * 0.35) {
                                                       context.stop = true;
                                                       return;
                                                   }
                                                   if (elapsed < 20) return;
                                                   nodes_per_ms = static_cast<double>(nodes) / elapsed;
                                                   context.node_limit =
                                                       nodes + static_cast<U64>(nodes_per_ms * left) + 1;
                                               },
                                           .emit_info = true,
                                           .retain_history = true,
                                       });
    const double elapsed = std::max(1.0, emscripten_get_now() - start);
    if (elapsed >= 20) nodes_per_ms = static_cast<double>(result.nodes) / elapsed;
    context.node_limit = 0;

    Move best = result.best_move;
    if (best == MOVE_NONE) best = find_first_legal_move(game.board);
    out << "{\"move\":\"" << move_to_uci(best) << "\",\"book\":false,\"nodes\":" << result.nodes
        << ",\"ms\":" << static_cast<int>(elapsed) << "}";
    return finish(out);
}

// What the network makes of a position, in centipawns for White: the whole
// evaluation, how much it changes when each piece except a king is removed, and
// the constant part. "control" is how many more white pieces than black ones
// attack each square, from a1 to h8.
EMSCRIPTEN_KEEPALIVE const char *sv_trace(const char *moves) {
    Game game = replay(moves, false);
    const Board &board = game.board;
    const int sign = board.side_to_move == WHITE ? 1 : -1;
    const int total = sign * static_eval(board, board.side_to_move);

    std::ostringstream out;
    out << "{\"eval\":" << total << ",\"constant\":" << sign * to_centipawns(output_constant(board))
        << ",\"whiteBucket\":"
        << NNUE::king_bucket_index(king_square(board, WHITE), WHITE, NNUE::king_bucket_count()) << ",\"blackBucket\":"
        << NNUE::king_bucket_index(king_square(board, BLACK), BLACK, NNUE::king_bucket_count()) << ",\"control\":[";
    for (Square s = 0; s < 64; ++s) {
        const U64 attackers = attackers_to(board, s, board.occupied);
        out << (s ? "," : "")
            << __builtin_popcountll(attackers & board.occupancies[WHITE]) -
                   __builtin_popcountll(attackers & board.occupancies[BLACK]);
    }
    out << "],\"pieces\":{";
    bool first = true;
    for (Square s = 0; s < 64; ++s) {
        const Piece piece = board.get_piece(s);
        if (piece == NONE_PIECE || get_type(piece) == KING) continue;
        Board without = board;
        without.bit_boards[piece] &= ~bb_square(s);
        without.recompute_all();
        out << (first ? "" : ",") << '"' << square_name(s)
            << "\":" << total - sign * static_eval(without, board.side_to_move);
        first = false;
    }
    out << "}}";
    return finish(out);
}

// How far each hidden neuron moves the evaluation, in centipawns for White: 512
// from White's view, then 512 from Black's. With the constant they add up to it.
EMSCRIPTEN_KEEPALIVE const float *sv_pushes(const char *moves) {
    static std::array<float, NNUE::MAX_HIDDEN_SIZE * 2> pushes{};
    const Game game = replay(moves, false);
    NNUE::Accumulator accumulator;
    accumulator.refresh(game.board);
    for (int view = 0; view < 2; ++view)
        for (int i = 0; i < NNUE::MAX_HIDDEN_SIZE; ++i)
            pushes[static_cast<std::size_t>(view * NNUE::MAX_HIDDEN_SIZE + i)] =
                static_cast<float>(read_neuron(game.board, accumulator, view, i).push);
    return pushes.data();
}

// One neuron worked through, with its input weights for the king's current
// bucket: white pawn to king, then black, each from a1 to h8.
EMSCRIPTEN_KEEPALIVE const char *sv_neuron(const char *moves, int index) {
    const Game game = replay(moves, false);
    const Board &board = game.board;
    const int view = index / NNUE::MAX_HIDDEN_SIZE;
    const int neuron = index % NNUE::MAX_HIDDEN_SIZE;
    NNUE::Accumulator accumulator;
    accumulator.refresh(board);
    const Neuron value = read_neuron(board, accumulator, view, neuron);

    std::ostringstream out;
    out << "{\"index\":" << index << ",\"start\":" << NNUE::feature_bias[neuron] << ",\"total\":" << value.total
        << ",\"output\":" << value.output << ",\"weight\":" << value.weight << ",\"push\":" << value.push
        << ",\"inputs\":[";
    const Square king = king_square(board, view == 0 ? WHITE : BLACK);
    for (int colour = 0; colour < 2; ++colour)
        for (int type = 0; type < 6; ++type)
            for (Square s = 0; s < 64; ++s)
                out << (colour + type + s ? "," : "")
                    << NNUE::feature_weights[NNUE::feature_index(type, colour, s, view, king)][neuron];
    out << "]}";
    return finish(out);
}

// The same workload as the UCI "bench" command. Its node count must match the
// native engine's, which shows that both play the same moves.
EMSCRIPTEN_KEEPALIVE int sv_bench() {
    static constexpr const char *FENS[] = {
        "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1",
        "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
        "8/2p5/3p4/KP5r/1R3p1k/8/4P1P1/8 w - - 0 1",
        "4rrk1/pp1n3p/3q2pQ/2p1pb2/2PP4/2P3N1/P2B2PP/4RRK1 b - - 5 20",
    };
    TT.resize(64);
    sv_new_game();
    context.stop = false;
    context.node_limit = 0;
    U64 total = 0;
    SearchWorker bench_worker;
    for (const char *fen : FENS) {
        Board board;
        set_from_fen(board, fen);
        context.nodes = 0;
        total += search(context, bench_worker, board, 10, SearchRequest{.retain_history = true}).nodes;
    }
    TT.resize(HASH_MB);
    sv_new_game();
    return static_cast<int>(total);
}

} // extern "C"
