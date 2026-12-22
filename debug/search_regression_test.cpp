#include "attacks.h"
#include "board.h"
#include "make.h"
#include "move_gen.h"
#include "move_io.h"
#include "nnue.h"
#include "position_rules.h"
#include "search.h"
#include "tt.h"
#include "tune.h"
#include "types.h"
#include "zobrist.h"

#include <atomic>
#include <cstdlib>
#include <iostream>
#include <thread>
#include <vector>

using namespace SHAYVERI;

namespace {

TranspositionTable test_tt;
SearchContext test_context{test_tt};
SearchWorker test_worker;

void expect(bool condition, const char* message) {
    if (condition)
        return;
    std::cerr << "[FAIL] Search regression suite: " << message << "\n";
    std::exit(1);
}

Board board_from_fen(const char* fen) {
    Board board;
    expect(set_from_fen(board, fen), "failed to parse search regression FEN");
    return board;
}

void reset_search_state() {
    test_tt.clear();
    test_context.clear_histories();
    test_context.stop = false;
    test_context.nodes = 0;
    test_context.node_limit = 0;
}

void test_terminal_positions() {
    reset_search_state();
    Board mate = board_from_fen("7k/6Q1/6K1/8/8/8/8/8 b - - 0 1");
    SearchResult result =
        search(test_context, test_worker, mate, 2, SearchRequest{});
    expect(result.best_move == MOVE_NONE, "checkmate returned a root move");
    expect(result.score == -Tune::MATE_SCORE, "checkmate returned the wrong score");

    reset_search_state();
    Board mate_at_fifty = board_from_fen("7k/6Q1/6K1/8/8/8/8/8 b - - 100 1");
    result = search(
        test_context, test_worker, mate_at_fifty, 2, SearchRequest{});
    expect(result.score == -Tune::MATE_SCORE,
           "fifty-move handling overrode checkmate at the root");

    reset_search_state();
    Board stalemate = board_from_fen("7k/5Q2/7K/8/8/8/8/8 b - - 0 1");
    result = search(
        test_context, test_worker, stalemate, 2, SearchRequest{});
    expect(result.best_move == MOVE_NONE, "stalemate returned a root move");
    expect(result.score == 0, "stalemate returned a non-draw score");
}

void test_draw_rules() {
    reset_search_state();
    Board fifty_move = board_from_fen("7k/8/8/8/8/8/R7/K7 w - - 100 1");
    SearchResult result =
        search(test_context, test_worker, fifty_move, 2, SearchRequest{});
    expect(result.score == 0, "fifty-move position returned a non-draw score");

    reset_search_state();
    Board insufficient = board_from_fen("7k/8/8/8/8/8/8/K7 w - - 0 1");
    result = search(
        test_context, test_worker, insufficient, 2, SearchRequest{});
    expect(result.score == 0, "insufficient material returned a non-draw score");

    reset_search_state();
    Board repetition = board_from_fen(
        "7k/8/8/8/8/8/Q5N1/6K1 w - - 4 3");
    const Move repeated_move = uci_to_move(repetition, "g2f4");
    expect(repeated_move != MOVE_NONE, "failed to parse repetition test move");
    const std::vector<Move> repeated_moves{repeated_move};
    SearchResult baseline = search(
        test_context, test_worker, repetition, 1,
        SearchRequest{.root_moves = repeated_moves});
    expect(baseline.score != 0, "repetition baseline unexpectedly scored as a draw");

    Board repeated_child = repetition;
    Undo undo;
    expect(make_move(repeated_child, repeated_move, undo),
           "failed to build repetition child position");
    const U64 history[] = {repetition.hash, repeated_child.hash, repetition.hash};

    reset_search_state();
    result = search(
        test_context, test_worker, repetition, 1,
        SearchRequest{
            .repetition = history,
            .root_moves = repeated_moves,
        });
    expect(result.score == 0, "repeated position returned a non-draw score");
}

void test_checked_qsearch() {
    reset_search_state();
    Board mate = board_from_fen("7k/6Q1/6K1/8/8/8/8/8 b - - 0 1");
    expect(qsearch_score(test_context, test_worker, mate) == -Tune::MATE_SCORE,
           "qsearch did not recognize checkmate");

    reset_search_state();
    Board evasion = board_from_fen("7k/8/8/8/8/8/7r/7K w - - 0 1");
    expect(qsearch_score(test_context, test_worker, evasion)
               > -Tune::MATE_SCORE + Tune::MAX_PLY,
           "qsearch treated a position with a legal evasion as mate");
}

void test_en_passant_repetition_history() {
    Board board;
    expect(set_startpos(board), "failed to initialize EP repetition test");
    Undo undo;
    expect(make_move(board, uci_to_move(board, "e2e4"), undo), "failed to play e4");
    const U64 initial_hash = board.hash;
    std::vector<U64> history{PositionRules::repetition_key(board)};
    for (int cycle = 0; cycle < 2; ++cycle) {
        for (const char *text : {"g8f6", "g1f3", "f6g8", "f3g1"}) {
            expect(make_move(board, uci_to_move(board, text), undo),
                   "failed to play repetition cycle");
            history.push_back(PositionRules::repetition_key(board));
        }
    }
    expect(board.hash != initial_hash, "legacy opening-book hash unexpectedly changed");
    expect(PositionRules::is_threefold_repetition(history, PositionRules::repetition_key(board)),
           "uncapturable EP square hid the first repetition occurrence");
}

void test_searchmoves_and_node_limit() {
    reset_search_state();
    Board board;
    expect(set_startpos(board), "failed to initialize start position");
    const Move forced = uci_to_move(board, "e2e4");
    expect(forced != MOVE_NONE, "failed to parse forced root move");
    const std::vector<Move> forced_moves{forced};
    SearchResult result = search(
        test_context, test_worker, board, 2,
        SearchRequest{.root_moves = forced_moves});
    expect(result.best_move == forced, "searchmoves restriction was not respected");

    reset_search_state();
    expect(set_startpos(board), "failed to reset start position");
    result = search_nodes(
        test_context, test_worker, board, 500, SearchRequest{});
    expect(result.nodes == 500, "fixed-node search missed its exact node limit");
    expect(result.best_move != MOVE_NONE, "fixed-node search returned no move");
    Board after = board;
    Undo undo;
    expect(make_move(after, result.best_move, undo),
           "fixed-node search returned an illegal move");
}

void test_search_preserves_root_board() {
    reset_search_state();
    Board board = board_from_fen(
        "r3k2r/p1ppqpb1/bn2pnp1/2pP4/1p2P3/2N2N2/PPQBBPPP/R3K2R w KQkq - 0 1");
    const std::string before_fen = get_board_fen(board);
    const U64 before_hash = board.hash;
    const U64 before_pawn_hash = board.pawn_hash;

    const SearchResult result =
        search(test_context, test_worker, board, 5, SearchRequest{});
    expect(result.best_move != MOVE_NONE, "middlegame search returned no move");
    expect(get_board_fen(board) == before_fen,
           "search did not restore the root board state");
    expect(board.hash == before_hash, "search did not restore the root hash");
    expect(board.pawn_hash == before_pawn_hash,
           "search did not restore the root pawn hash");
}

void test_iteration_callback() {
    reset_search_state();
    Board board;
    expect(set_startpos(board), "failed to initialize callback start position");

    std::vector<int> callback_depths;
    std::vector<Move> callback_moves;
    std::vector<double> node_fractions;
    IterCallback callback = [&](int depth, Move best_move, int, U64, I64,
                                double best_move_node_fraction) {
        callback_depths.push_back(depth);
        callback_moves.push_back(best_move);
        node_fractions.push_back(best_move_node_fraction);
    };

    const SearchResult result = search(
        test_context, test_worker, board, 4,
        SearchRequest{
            .on_iteration = callback,
            .emit_info = true,
            .retain_history = true,
        });
    expect(result.depth == 4 && callback_depths.size() == 4,
           "iteration callback did not report every completed depth");
    for (int i = 0; i < 4; ++i) {
        expect(callback_depths[i] == i + 1,
               "iteration callback depths are not sequential");
        expect(node_fractions[i] > 0.0 && node_fractions[i] <= 1.0,
               "best-root-move node fraction is outside (0, 1]");
    }
    expect(callback_moves.back() == result.best_move,
           "final callback best move differs from the search result");
    expect(result.nodes > 0, "search callback test visited no nodes");
}

// A move proven better in an unfinished iteration must survive the stop, so some
// node budget has to end on a move that no completed iteration selected.
void test_interrupted_iteration_keeps_better_move() {
    bool kept_partial_result = false;
    for (const char *fen : {
             "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
             "4rrk1/pp1n3p/3q2pQ/2p1pb2/2PP4/2P3N1/P2B2PP/4RRK1 b - - 5 20"}) {
        for (U64 nodes = 200; nodes <= 20000 && !kept_partial_result; nodes += 200) {
            reset_search_state();
            Board board = board_from_fen(fen);
            Move completed = MOVE_NONE;
            const SearchResult result = search_nodes(
                test_context, test_worker, board, nodes,
                SearchRequest{.on_iteration = [&](int, Move move, int, U64, I64, double) {
                    completed = move;
                }});
            if (completed == MOVE_NONE) continue;
            expect(is_legal_move(board, result.best_move),
                   "interrupted search returned an illegal move");
            kept_partial_result = result.best_move != completed;
        }
    }
    expect(kept_partial_result,
           "interrupted iterations always discarded their better move");
}

void test_thread_result_selection() {
    const Move a = create_move(12, 28);
    const Move b = create_move(11, 27);
    const auto pick = [](std::vector<SearchResult> results) {
        return SearchDetail::select_thread_result(results);
    };
    const auto result = [](Move move, int score, int depth) {
        return SearchResult{.best_move = move, .score = score, .depth = depth};
    };
    expect(pick({result(a, 20, 12)}) == 0, "single thread was not selected");
    expect(pick({result(a, 20, 12), result(a, 20, 12)}) == 0,
           "an equal helper displaced the main thread");
    expect(pick({result(a, 20, 12), result(b, 22, 13), result(b, 21, 13)}) == 1,
           "agreeing deeper helpers did not outvote the main thread");
    expect(pick({result(a, 20, 14), result(a, 18, 13), result(b, 25, 12)}) == 0,
           "one shallow optimistic helper outvoted the majority");
    expect(pick({result(a, 20, 12), result(b, Tune::MATE_SCORE - 5, 9)}) == 1,
           "a proven win was ignored");
    expect(pick({result(a, -Tune::MATE_SCORE + 4, 12), result(b, -300, 11)}) == 1,
           "a proven loss was preferred over a playable move");
    expect(pick({result(a, Tune::TB_SCORE, 0), result(b, 50, 20)}) == 0,
           "an exact tablebase root answer was outvoted");
    expect(pick({result(MOVE_NONE, 0, 0), result(b, 10, 3)}) == 1,
           "an empty main result was kept over a helper's move");
}

// Helpers keep their histories between moves, and clearing restores a fresh state.
void test_worker_history_retention() {
    Board board = board_from_fen(
        "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1");
    const SearchRequest request{.retain_worker_history = true};
    SearchWorker worker;
    const auto nodes = [&] {
        reset_search_state();
        return search(test_context, worker, board, 8, request).nodes;
    };
    const U64 fresh = nodes();
    expect(nodes() != fresh, "worker histories were not retained");
    worker.clear_histories();
    expect(nodes() == fresh, "cleared worker histories still affected the search");
}

void test_concurrent_context_isolation() {
    TranspositionTable first_tt;
    TranspositionTable second_tt;
    first_tt.resize(4);
    second_tt.resize(4);
    SearchContext first_context{first_tt};
    SearchContext second_context{second_tt};
    SearchWorker first_worker;
    SearchWorker second_worker;

    Board first_board;
    Board second_board;
    expect(set_startpos(first_board), "failed to initialize first context board");
    expect(set_startpos(second_board), "failed to initialize second context board");

    std::atomic<int> ready{0};
    std::atomic<bool> start{false};
    SearchResult first_result;
    SearchResult second_result;

    std::thread first([&] {
        ready.fetch_add(1, std::memory_order_release);
        while (!start.load(std::memory_order_acquire)) {
        }
        IterCallback stop_after_first_iteration =
            [&](int, Move, int, U64, I64, double) {
                first_context.stop.store(true, std::memory_order_relaxed);
            };
        first_result = search(
            first_context, first_worker, first_board, 6,
            SearchRequest{
                .on_iteration = stop_after_first_iteration,
                .root_bias = 1,
            });
    });

    std::thread second([&] {
        ready.fetch_add(1, std::memory_order_release);
        while (!start.load(std::memory_order_acquire)) {
        }
        second_result = search(
            second_context, second_worker, second_board, 4,
            SearchRequest{.root_bias = 2});
    });

    while (ready.load(std::memory_order_acquire) != 2) {
    }
    start.store(true, std::memory_order_release);
    first.join();
    second.join();

    expect(first_context.stop.load(std::memory_order_relaxed),
           "first context did not publish its requested stop");
    expect(!second_context.stop.load(std::memory_order_relaxed),
           "first context stop leaked into the second context");
    expect(first_result.depth == 1,
           "first context did not stop after its first iteration");
    expect(second_result.depth == 4,
           "second context did not finish independently");
    expect(first_result.best_move != MOVE_NONE
               && second_result.best_move != MOVE_NONE,
           "concurrent context search returned no move");
    constexpr U64 first_sentinel = 0x13579BDF2468ACE1ULL;
    constexpr U64 second_sentinel = 0x2468ACE113579BDFULL;
    first_context.table.store(
        first_sentinel, 1, 11, TT_EXACT, first_result.best_move);
    second_context.table.store(
        second_sentinel, 1, 22, TT_EXACT, second_result.best_move);
    expect(first_tt.probe(first_sentinel) != nullptr,
           "first context did not write to its own TT");
    expect(first_tt.probe(second_sentinel) == nullptr,
           "second context TT write leaked into the first TT");
    expect(second_tt.probe(second_sentinel) != nullptr,
           "second context did not write to its own TT");
    expect(second_tt.probe(first_sentinel) == nullptr,
           "first context TT write leaked into the second TT");

    first_tt.clear();
    expect(second_tt.probe(second_sentinel) != nullptr,
           "clearing the first context altered the second TT");
}

void test_singular_search_decisions() {
    using SearchDetail::classify_singular_search;

    const int singular_beta = 100;
    const int beta = 150;
    const int saved_multicut = Tune::se_multicut;
    const int saved_negative = Tune::se_negative_extensions;
    const int saved_negative_tt = Tune::se_negative_tt_extension;
    const int saved_negative_cut = Tune::se_negative_cutnode_extension;
    const int saved_double = Tune::se_double_extensions;
    const int saved_double_margin = Tune::se_double_margin;
    const int saved_double_amount = Tune::se_double_extension;
    const int saved_triple = Tune::se_triple_extensions;
    const int saved_triple_margin = Tune::se_triple_margin;
    const int saved_triple_amount = Tune::se_triple_extension;

    Tune::se_multicut = 1;
    Tune::se_negative_extensions = 1;
    Tune::se_negative_tt_extension = -3;
    Tune::se_negative_cutnode_extension = -1;
    Tune::se_double_extensions = 1;
    Tune::se_double_margin = 100;
    Tune::se_double_extension = 2;
    Tune::se_triple_extensions = 1;
    Tune::se_triple_margin = 200;
    Tune::se_triple_extension = 3;

    expect(classify_singular_search(-101, singular_beta, beta, 180, false).extension
               == Tune::se_triple_extension,
           "deep singular fail-low did not select the triple extension");
    expect(classify_singular_search(-1, singular_beta, beta, 180, false).extension
               == Tune::se_double_extension,
           "singular fail-low did not select the double extension");
    expect(classify_singular_search(99, singular_beta, beta, 180, false).extension
               == Tune::se_extension,
           "shallow singular fail-low did not select the base extension");

    const auto multicut = classify_singular_search(150, singular_beta, beta, 180, false);
    expect(multicut.multicut && multicut.extension == 0,
           "excluded-move fail-high did not select multicut");
    expect(!classify_singular_search(
                Tune::MATE_SCORE - 1, singular_beta, beta, 180, false).multicut,
           "mate-range excluded-move score incorrectly selected multicut");

    expect(classify_singular_search(120, singular_beta, beta, 180, false).extension
               == Tune::se_negative_tt_extension,
           "TT fail-high did not select its negative extension");
    expect(classify_singular_search(120, singular_beta, beta, 140, true).extension
               == Tune::se_negative_cutnode_extension,
           "cut node did not select its negative extension");

    Tune::se_double_extensions = 0;
    Tune::se_triple_extensions = 1;
    Tune::se_triple_margin = 50;
    expect(classify_singular_search(40, singular_beta, beta, 180, false).extension
               == Tune::se_triple_extension,
           "disabled double extensions constrained the triple margin");
    Tune::se_double_extensions = 1;
    Tune::se_triple_extensions = 1;
    Tune::se_triple_margin = 200;

    Tune::se_multicut = 0;
    Tune::se_negative_extensions = 0;
    Tune::se_double_extensions = 0;
    Tune::se_triple_extensions = 0;

    expect(!classify_singular_search(150, singular_beta, beta, 180, false).multicut,
           "disabled multicut still produced a cutoff");
    expect(classify_singular_search(120, singular_beta, beta, 180, true).extension == 0,
           "disabled negative extensions still reduced the TT move");
    expect(classify_singular_search(-101, singular_beta, beta, 180, false).extension
               == Tune::se_extension,
           "disabled large extensions did not fall back to the base extension");

    Tune::se_multicut = saved_multicut;
    Tune::se_negative_extensions = saved_negative;
    Tune::se_negative_tt_extension = saved_negative_tt;
    Tune::se_negative_cutnode_extension = saved_negative_cut;
    Tune::se_double_extensions = saved_double;
    Tune::se_double_margin = saved_double_margin;
    Tune::se_double_extension = saved_double_amount;
    Tune::se_triple_extensions = saved_triple;
    Tune::se_triple_margin = saved_triple_margin;
    Tune::se_triple_extension = saved_triple_amount;
}

void test_bounded_history_storage() {
    using SearchDetail::clamp_history_value;
    using SearchDetail::gravity_history_update;

    expect(gravity_history_update(1000, 500, 16384) == 1470,
           "representable history update changed value");
    expect(gravity_history_update(-32768, 4500, 1024) == 32767,
           "positive history overflow did not saturate");
    expect(gravity_history_update(32767, 4500, 1024) == -32768,
           "negative history overflow did not saturate");
    expect(clamp_history_value(32768) == 32767,
           "positive correction history did not saturate");
    expect(clamp_history_value(-32769) == -32768,
           "negative correction history did not saturate");
}

} // namespace

int main(int argc, char **argv) {
    std::cout << std::unitbuf;
    Zobrist::init();
    init_attacks();
    std::string net_error;
    const char *net_path = argc > 1 ? argv[1] : "SHAYVERI2_11_7.nnue";
    if (!SHAYVERI::NNUE::load(net_path, net_error)) {
        std::cerr << "[FAIL] Test network: " << net_error << "\n";
        return 1;
    }
    test_tt.resize(16);


    test_terminal_positions();
    std::cout << "[PASS] terminal positions\n";
    test_draw_rules();
    test_en_passant_repetition_history();
    std::cout << "[PASS] draw rules\n";
    test_checked_qsearch();
    std::cout << "[PASS] checked qsearch\n";
    test_searchmoves_and_node_limit();
    std::cout << "[PASS] searchmoves and node limit\n";
    test_search_preserves_root_board();
    std::cout << "[PASS] root board restoration\n";
    test_iteration_callback();
    std::cout << "[PASS] iteration callback\n";
    test_interrupted_iteration_keeps_better_move();
    std::cout << "[PASS] interrupted iteration result\n";
    test_thread_result_selection();
    std::cout << "[PASS] thread result selection\n";
    test_worker_history_retention();
    std::cout << "[PASS] worker history retention\n";
    test_concurrent_context_isolation();
    std::cout << "[PASS] concurrent context isolation\n";
    test_singular_search_decisions();
    std::cout << "[PASS] singular search decisions\n";
    test_bounded_history_storage();
    std::cout << "[PASS] bounded history storage\n";

    std::cout << "[PASS] Search regression suite\n";
    return 0;
}
