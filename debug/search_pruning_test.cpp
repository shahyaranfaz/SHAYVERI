// Exercise the internal null-window search without adding a public engine API.
#include "../src/search.cpp"
#include "zobrist.h"

#include <algorithm>
#include <cstdlib>
#include <random>
#include <vector>

using namespace SHAYVERI;

// Deferred updates must reproduce a full refresh for every kind of move.
static bool deferred_accumulators_match_refresh(StackInfo *ss) {
    for (const char *fen : {
             "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1",
             "r3k2r/8/8/8/8/8/8/R3K2R b KQkq - 0 1",
             "n1n1k3/PPP5/8/3pP3/8/8/8/4K3 w - d6 0 1"}) {
        Board board;
        if (!set_from_fen(board, fen)) return false;
        const MoveList first_moves = generate_legal_moves(board);
        for (int f = 0; f < first_moves.count; ++f) {
            const Move first = first_moves.moves[f];
            ss->pending_undo = nullptr;
            ss->acc.refresh(board);
            Undo u1;
            make_legal_move(board, first, u1);
            defer_accumulator(ss + 1, first, u1);
            ensure_accumulator(ss + 1, board);
            const MoveList second_moves = generate_legal_moves(board);
            for (int s = 0; s < second_moves.count; ++s) {
                const Move second = second_moves.moves[s];
                Undo u2;
                make_legal_move(board, second, u2);
                defer_accumulator(ss + 2, second, u2);
                ensure_accumulator(ss + 2, board);
                NNUE::Accumulator fresh;
                fresh.refresh(board);
                const bool same = (ss + 2)->pending_undo == nullptr
                    && std::memcmp(fresh.vals, (ss + 2)->acc.vals, sizeof(fresh.vals)) == 0;
                unmake_move(board, second, u2);
                if (!same) return false;
            }
            unmake_move(board, first, u1);
        }
    }
    return true;
}

// Quiescence must publish its bound without displacing a deeper result.
static bool qsearch_stores_result(SearchContext &context, TranspositionTable &table,
                                  StackInfo *ss) {
    Board board;
    if (!set_from_fen(board, "4k3/8/8/3q4/4P3/8/8/4K3 w - - 0 1")) return false;
    U64 repetition[MAX_PLY * 2]{PositionRules::repetition_key(board)};
    const auto run = [&] {
        SearchThreadState thread;
        ss->pending_undo = nullptr;
        ss->acc.refresh(board);
        return qsearch(context, thread, board, -INF, INF, qs_start_depth, 0, ss,
                       repetition, 1, nullptr);
    };
    table.clear();
    const int score = run();
    const TTEntry *entry = table.probe(board.hash);
    if (!entry || entry->depth != 0 || entry->flag != TT_EXACT || entry->score != score
        || !entry->has_eval || move_to_uci(entry->best) != "e4d5")
        return false;

    table.clear();
    table.store(board.hash, 9, INF - 1000, TT_UPPER, MOVE_NONE);
    run();
    entry = table.probe(board.hash);
    return entry && entry->depth == 9;
}

// A fail-low must report how far below alpha the position really is.
static bool fail_low_scores_are_soft(SearchContext &context, TranspositionTable &table,
                                     SearchHeuristics &history, StackInfo *ss) {
    Board board;
    if (!set_from_fen(board, "4k3/8/8/8/8/8/8/R3K3 b - - 0 1")) return false;
    ss->acc.refresh(board);
    U64 repetition[MAX_PLY * 2]{};
    repetition[0] = PositionRules::repetition_key(board);
    constexpr int ALPHA = 5000;
    for (int depth : {0, 8}) {
        table.clear();
        history.clear();
        SearchThreadState thread;
        const int score = negamax(context, thread, board, depth, ALPHA, ALPHA + 1,
                                  0, history, repetition, 1, false, false, ss);
        const TTEntry *entry = table.probe(board.hash);
        if (score >= ALPHA || !entry || entry->flag != TT_UPPER || entry->score != score)
            return false;
    }
    return true;
}

// An evaluation-only TT entry is not a search result, whatever the depth asked.
static bool eval_only_entries_never_answer(SearchContext &context, TranspositionTable &table,
                                           SearchHeuristics &history, StackInfo *ss) {
    Board board;
    if (!set_from_fen(board, "4k3/8/8/8/8/8/8/R3K3 b - - 0 1")) return false;
    ss->acc.refresh(board);
    const int eval = evaluate_position(board, ss);
    if (eval >= 0) return false;
    U64 repetition[MAX_PLY * 2]{PositionRules::repetition_key(board)};
    for (int depth : {0, -1, -5}) {
        table.clear();
        table.store_eval(board.hash, eval);
        SearchThreadState thread;
        if (search_after_null(context, thread, board, depth, -1, 0, 1, history,
                              repetition, 0, false, ss) >= 0
            || thread.node_count != 1)
            return false;
    }
    return true;
}

// Ply two needs the root's evaluation to tell whether the position is improving.
static bool root_records_static_eval(SearchContext &context, TranspositionTable &table,
                                     SearchHeuristics &history, StackInfo *ss) {
    for (const auto &[fen, expected] : {
             std::pair{"4k3/8/8/8/8/8/8/R3K3 b - - 0 1", true},
             std::pair{"4k3/8/8/8/8/8/8/K3R3 b - - 0 1", false}}) {
        Board board;
        if (!set_from_fen(board, fen)) return false;
        table.clear();
        ss->has_static_eval = !expected;
        SearchThreadState thread;
        search_impl(context, thread, board, 1, SearchRequest{}, history, ss);
        if (ss->has_static_eval != expected || (expected && ss->static_eval >= 0)) return false;
    }
    return true;
}

// The staged picker must return each legal move once, the hash move first, and
// after skip_quiets() leave out exactly the quiet moves that do not give check.
static bool picker_returns_expected_moves(const SearchHeuristics &history, StackInfo *ss) {
    std::mt19937_64 rng(0x5069636B6572ULL);
    for (int game = 0; game < 200; ++game) {
        Board board;
        if (!set_from_fen(board, game % 2 == 0
                ? "r3k2r/p1ppqpb1/bn2pnp1/3PN3/1p2P3/2N2Q1p/PPPBBPPP/R3K2R w KQkq - 0 1"
                : "r3k2r/Pppp1ppp/1b3nbN/nP6/BBP1P3/q4N2/Pp1P2PP/R2Q1RK1 w kq - 0 1"))
            return false;
        for (int ply = 0; ply < 40; ++ply) {
            const MoveList legal = generate_legal_moves(board);
            if (legal.count == 0) break;
            const auto random_move = [&] {
                return legal.moves[rng() % static_cast<U64>(legal.count)];
            };
            const Move hash_move = rng() % 4 == 0 ? static_cast<Move>(rng() & 0x1FFFF)
                                                  : random_move();
            const Move excluded = rng() % 4 == 0 ? hash_move : MOVE_NONE;
            const U64 skip_after = rng() % 12;

            MovePicker picker(board, hash_move, excluded, 1, history, ss);
            std::vector<Move> returned;
            PickedMove picked;
            bool skipping = false;
            while (true) {
                if (!skipping && returned.size() == skip_after) {
                    picker.skip_quiets();
                    skipping = true;
                }
                if (!picker.next(picked)) break;
                if (skipping && picked.m != hash_move && !is_capture_or_promo(board, picked.m)
                    && !gives_check(board, picked.m))
                    return false;
                returned.push_back(picked.m);
            }

            bool missing_quiet = false;
            for (int i = 0; i < legal.count; ++i) {
                const Move move = legal.moves[i];
                const auto times = std::count(returned.begin(), returned.end(), move);
                const bool may_be_skipped = skipping && !is_capture_or_promo(board, move)
                    && !gives_check(board, move);
                if (move == excluded ? times != 0 : times > 1) return false;
                if (move == excluded || times == 1) continue;
                if (!may_be_skipped) return false;
                missing_quiet = true;
            }
            if (picker.skipped_quiet() != missing_quiet) return false;
            if (hash_move != excluded && is_legal_move(board, hash_move)
                && returned.front() != hash_move)
                return false;
            for (const Move move : returned)
                if (!is_legal_move(board, move)) return false;

            Undo undo;
            make_legal_move(board, random_move(), undo);
        }
    }
    return true;
}

// Every pawn has to reach the correction index, whatever its colour and square.
static bool correction_index_sees_every_pawn() {
    std::vector<int> indices;
    for (const Piece pawn : {WP, BP}) {
        for (Square square = 8; square < 56; ++square) {
            Board board;
            if (!set_from_fen(board, "4k3/8/8/8/8/8/8/4K3 w - - 0 1")) return false;
            board.pawn_hash = Zobrist::pieces[pawn][square];
            board.bit_boards[pawn] = bb_square(square);
            indices.push_back(correction_history_index(board));
        }
    }
    std::sort(indices.begin(), indices.end());
    const auto distinct = std::unique(indices.begin(), indices.end()) - indices.begin();
    return distinct >= 90; // A few of the 96 may collide in the table.
}

// Quiescence stands pat on the corrected evaluation, stores the raw one, and
// stays uncorrected when no histories are passed.
static bool qsearch_corrects_stand_pat(SearchContext &context, TranspositionTable &table,
                                       SearchHeuristics &history, StackInfo *ss) {
    Board board;
    if (!set_from_fen(board, "4k3/pp6/8/8/8/8/PP6/R3K3 w - - 0 1")) return false;
    U64 repetition[MAX_PLY * 2]{PositionRules::repetition_key(board)};
    ss->pending_undo = nullptr;
    ss->acc.refresh(board);
    const int raw = evaluate_position(board, ss);
    auto &entry = history.correction_history[WHITE][correction_history_index(board)];
    entry = static_cast<I16>(20 * corrhist_scale);
    bool ok = true;
    for (const SearchHeuristics *used : {static_cast<const SearchHeuristics *>(&history),
                                         static_cast<const SearchHeuristics *>(nullptr)}) {
        table.clear();
        SearchThreadState thread;
        const int score = qsearch(context, thread, board, -INF, INF, qs_start_depth, 0, ss,
                                  repetition, 1, used);
        const TTEntry *stored = table.probe(board.hash);
        ok = ok && score == raw + (used != nullptr ? 20 : 0)
            && stored && stored->has_eval && stored->eval == raw;
    }
    entry = 0;
    return ok;
}

int main(int argc, char **argv) {
    Zobrist::init();
    init_attacks();
    std::string net_error;
    const char *net_path = argc > 1 ? argv[1] : "SHAYVERI2_11_7.nnue";
    if (!SHAYVERI::NNUE::load(net_path, net_error)) {
        std::cerr << "[FAIL] Test network: " << net_error << "\n";
        return 1;
    }

    TranspositionTable table;
    table.resize(1);
    SearchContext context(table);
    auto stack = std::make_unique<StackInfo[]>(MAX_PLY + 5);
    auto history = std::make_unique<SearchHeuristics>();

    for (int alpha : {-10, -500}) {
        table.clear();
        Board board;
        if (!set_from_fen(board, "5qqk/8/8/8/8/8/8/K7 w - - 0 1")
            || generate_legal_moves(board).count == 0)
            return EXIT_FAILURE;
        stack[2].acc.refresh(board);
        U64 repetition[MAX_PLY * 2]{};
        repetition[0] = board.hash;
        SearchThreadState thread;
        const int score = negamax(context, thread, board, 1, alpha, alpha + 1,
                                  0, *history, repetition, 1, false, false,
                                  stack.get() + 2);
        if (score > alpha) {
            std::cerr << "[FAIL] Pruned losing moves returned " << score
                      << " above alpha=" << alpha << '\n';
            return EXIT_FAILURE;
        }
        if (get_board_fen(board) != "5qqk/8/8/8/8/8/8/K7 w - - 0 1")
            return EXIT_FAILURE;
    }
    std::cout << "[PASS] All-pruned nodes preserve fail-low bounds\n";

    table.clear();
    history->clear();
    Board board;
    if (!set_from_fen(board, "7k/8/8/8/8/4B3/8/K5Q1 w - - 8 1"))
        return EXIT_FAILURE;
    U64 repetition[MAX_PLY * 2]{};
    repetition[0] = PositionRules::repetition_key(board);
    Undo undo;
    make_null_move(board, undo);
    make_legal_move(board, uci_to_move(board, "h8h7"), undo);
    repetition[1] = PositionRules::repetition_key(board);
    make_null_move(board, undo);
    const MoveList legal = generate_legal_moves(board);
    if (legal.count != 1 || move_to_uci(legal.moves[0]) != "h7h8")
        return EXIT_FAILURE;
    stack[2].acc.refresh(board);
    SearchThreadState thread;
    const std::string before = get_board_fen(board);
    const U64 before_key = repetition[0];
    const int score = search_after_null(context, thread, board, 1, -INF, INF,
                                        3, *history, repetition, 2, false,
                                        stack.get() + 2);
    if (get_board_fen(board) != before || repetition[0] != before_key)
        return EXIT_FAILURE;
    if (score >= 0) {
        std::cerr << "[FAIL] Null subtree treated an artificial cycle as a draw: "
                  << score << '\n';
        return EXIT_FAILURE;
    }
    std::cout << "[PASS] Null subtree does not claim repetition across passes\n";

    if (!deferred_accumulators_match_refresh(stack.get() + 2)) {
        std::cerr << "[FAIL] Deferred accumulator differs from a full refresh\n";
        return EXIT_FAILURE;
    }
    std::cout << "[PASS] Deferred accumulators match full refreshes\n";

    if (!qsearch_stores_result(context, table, stack.get() + 2)) {
        std::cerr << "[FAIL] Quiescence result storage\n";
        return EXIT_FAILURE;
    }
    std::cout << "[PASS] Quiescence stores results without displacing deeper ones\n";

    if (!fail_low_scores_are_soft(context, table, *history, stack.get() + 2)) {
        std::cerr << "[FAIL] Fail-low scores were clamped to alpha\n";
        return EXIT_FAILURE;
    }
    std::cout << "[PASS] Fail-low scores report the best value found\n";

    if (!eval_only_entries_never_answer(context, table, *history, stack.get() + 2)) {
        std::cerr << "[FAIL] An evaluation-only TT entry answered a search\n";
        return EXIT_FAILURE;
    }
    std::cout << "[PASS] Evaluation-only TT entries never answer a search\n";

    if (!root_records_static_eval(context, table, *history, stack.get() + 2)) {
        std::cerr << "[FAIL] Root static evaluation was not recorded\n";
        return EXIT_FAILURE;
    }
    std::cout << "[PASS] Root static evaluation is available to ply two\n";

    if (!picker_returns_expected_moves(*history, stack.get() + 2)) {
        std::cerr << "[FAIL] Staged picker lost, repeated or wrongly skipped a move\n";
        return EXIT_FAILURE;
    }
    std::cout << "[PASS] Staged picker returns every expected move once\n";

    if (!correction_index_sees_every_pawn()) {
        std::cerr << "[FAIL] Correction history ignores some pawns\n";
        return EXIT_FAILURE;
    }
    std::cout << "[PASS] Correction history sees every pawn\n";

    if (!qsearch_corrects_stand_pat(context, table, *history, stack.get() + 2)) {
        std::cerr << "[FAIL] Quiescence mishandled the evaluation correction\n";
        return EXIT_FAILURE;
    }
    std::cout << "[PASS] Quiescence corrects its stand-pat score\n";
}
