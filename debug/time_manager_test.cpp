#include "time_manager.h"
#include "tune.h"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <thread>

using namespace SHAYVERI;

namespace {

void expect_near(double actual, double expected, const char* label) {
    if (std::abs(actual - expected) <= 1e-9)
        return;
    std::cerr << "[FAIL] Time manager suite: " << label
              << ": expected " << expected << ", got " << actual << "\n";
    std::exit(1);
}

void expect_true(bool condition, const char* label) {
    if (condition)
        return;
    std::cerr << "[FAIL] Time manager suite: " << label << "\n";
    std::exit(1);
}

void neutralize_existing_scalers() {
    Tune::time_stable_first_iterations = 100;
    Tune::time_stable_second_iterations = 100;
    Tune::time_stable_first_scale = 1.0;
    Tune::time_stable_second_scale = 1.0;
    Tune::time_best_change_scale = 1.0;
    Tune::time_eval_drop_first_scale = 1.0;
    Tune::time_eval_drop_second_scale = 1.0;
}

TimeControl infinite_time_control() {
    TimeControl tc;
    tc.infinite = true;
    return tc;
}

void test_exhausted_clock() {
    TimeManager fallback;
    fallback.init(TimeControl{});
    expect_true(fallback.hard_ms() == Tune::time_no_clock_ms,
                "bare go lost its no-clock fallback");
    for (Colour side : {WHITE, BLACK}) {
        for (int remaining : {0, -3}) {
            TimeControl tc;
            tc.side = side;
            tc.clock_provided = true;
            tc.wtime = side == WHITE ? remaining : 30'000;
            tc.btime = side == BLACK ? remaining : 30'000;
            TimeManager manager;
            manager.init(tc);
            expect_true(manager.soft_ms() == 1 && manager.hard_ms() == 1,
                        "exhausted clock received the no-clock fallback");
        }
    }
}

void test_repeating_control_boundary() {
    for (Colour side : {WHITE, BLACK}) {
        TimeControl tc;
        tc.side = side;
        tc.move_overhead = 10;
        TimeManager manager;
        auto clock = [&](int remaining, int moves) {
            tc.wtime = side == WHITE ? remaining : 1;
            tc.btime = side == BLACK ? remaining : 1;
            tc.moves_to_go = moves;
            manager.init(tc);
        };
        clock(4'000, 2); // Before move 39: two moves remain in the period.
        expect_true(manager.soft_ms() == 2'000 && manager.hard_ms() == 3'270,
                    "move-39 allocation ignored moves-to-go or active color");
        clock(3'000, 1); // Before move 40: last move before the clock reset.
        expect_true(manager.soft_ms() == 2'450 && manager.hard_ms() == 2'450,
                    "move-40 allocation escaped its safe clock ceiling");
        manager.on_iter(8, 1, -500, 0.75);
        clock(18'000, 40); // Move 41: GUI supplies the renewed bank and period.
        expect_true(manager.soft_ms() == 450 && manager.hard_ms() == 1'800,
                    "new period retained the previous movestogo=1 allocation");
        expect_near(manager.last_scale(), 1.0, "new period retained adaptive state");
    }
}

void test_node_share_scaling() {
    neutralize_existing_scalers();

    TimeManager manager;
    manager.init(infinite_time_control());
    manager.on_iter(6, 1, 0, 0.75);
    expect_near(manager.last_scale(), 0.80, "node-share scale");

    manager.init(infinite_time_control());
    manager.on_iter(6, 1, 0, 1.0);
    expect_near(manager.last_scale(), 0.75, "node-share minimum");
}

void test_deep_eval_stability_scaling() {
    neutralize_existing_scalers();
    Tune::time_eval_stability_min_depth = 8;
    Tune::time_eval_stability_window = 4;
    Tune::time_eval_stability_max_range = 20;
    Tune::time_eval_stability_scale = 0.90;

    TimeManager manager;
    manager.init(infinite_time_control());
    manager.on_iter(5, 1, 10, 0.0);
    manager.on_iter(6, 1, 14, 0.0);
    manager.on_iter(7, 1, 8, 0.0);
    manager.on_iter(8, 1, 11, 0.0);
    expect_near(manager.last_scale(), 0.90, "stable eval window");

    manager.on_iter(9, 1, 100, 0.0);
    expect_near(manager.last_scale(), 1.0, "unstable eval window");
}

void test_adaptive_scalers_compose() {
    neutralize_existing_scalers();
    Tune::time_eval_stability_min_depth = 8;
    Tune::time_eval_stability_window = 4;
    Tune::time_eval_stability_max_range = 20;
    Tune::time_eval_stability_scale = 0.90;

    TimeManager manager;
    manager.init(infinite_time_control());
    manager.on_iter(5, 1, 10, 0.75);
    manager.on_iter(6, 1, 12, 0.75);
    manager.on_iter(7, 1, 8, 0.75);
    manager.on_iter(8, 1, 11, 0.75);
    expect_near(manager.last_scale(), 0.72, "combined adaptive scale");
}

void test_fixed_movetime_reserves_overhead() {
    TimeControl tc;
    tc.movetime = 50;
    tc.move_overhead = 10;
    tc.min_think_ms = 500;

    TimeManager manager;
    manager.init(tc);
    expect_true(manager.soft_ms() == 40, "movetime soft limit ignored overhead");
    expect_true(manager.hard_ms() == 40, "movetime hard limit ignored overhead");
}

void test_fixed_movetime_disables_adaptive_scaling() {
    Tune::time_node_min_depth = 1;
    Tune::time_node_base_scale = 0.50;
    Tune::time_node_share_slope = 0.25;
    Tune::time_node_min_scale = 0.25;
    Tune::time_node_max_scale = 0.50;

    TimeControl tc;
    tc.movetime = 1'000;
    tc.move_overhead = 0;

    TimeManager manager;
    manager.init(tc);
    expect_true(!manager.on_iter(8, 1, 0, 1.0),
                "adaptive scaling ended fixed movetime early");
    expect_near(manager.last_scale(), 1.0,
                "fixed movetime applied an adaptive scale");
}

void test_forced_move_stops_early() {
    TimeControl tc;
    tc.wtime = 900'000;
    tc.moves_to_go = 40;
    tc.forced_move = true;

    TimeManager manager;
    manager.init(tc);
    expect_true(!manager.on_iter(Tune::time_forced_move_depth - 1, 1, 0, 0.0),
                "forced move stopped before its minimum depth");
    expect_true(manager.on_iter(Tune::time_forced_move_depth, 1, 0, 0.0),
                "forced move kept thinking");

    tc.min_think_ms = 500;
    manager.init(tc);
    expect_true(!manager.on_iter(30, 1, 0, 0.0), "forced move ignored the minimum time");

    for (bool infinite : {true, false}) {
        TimeControl fixed;
        fixed.forced_move = true;
        fixed.infinite = infinite;
        fixed.movetime = infinite ? 0 : 60'000;
        manager.init(fixed);
        expect_true(!manager.on_iter(30, 1, 0, 0.0),
                    "forced move shortened an infinite or movetime search");
    }
}

void test_explicit_moves_to_go() {
    TimeControl tc;
    tc.side = WHITE;
    tc.wtime = 1'000;
    tc.winc = 0;
    tc.moves_to_go = 10;
    tc.move_overhead = 0;

    TimeManager manager;
    manager.init(tc);
    expect_true(manager.soft_ms() == 100, "movestogo soft allocation is incorrect");
    expect_true(manager.hard_ms() == 400, "movestogo hard allocation is incorrect");
}

void test_black_clock_selection() {
    TimeControl tc;
    tc.side = BLACK;
    tc.wtime = 10'000;
    tc.btime = 20;
    tc.binc = 1;
    tc.move_overhead = 10;

    TimeManager manager;
    manager.init(tc);
    expect_true(manager.soft_ms() == 5, "time manager did not select Black's clock");
    expect_true(manager.hard_ms() == 6, "Black hard limit escaped its safe ceiling");
}

void test_safe_clock_ceiling_overrides_minimums() {
    TimeControl tc;
    tc.side = WHITE;
    tc.wtime = 20;
    tc.winc = 1;
    tc.move_overhead = 10;
    tc.min_think_ms = 500;

    TimeManager manager;
    manager.init(tc);

    // floor(20 * 0.82) - 10 = 6 ms. Increment avoids the separate
    // no-increment emergency path so this isolates the final clock ceiling.
    expect_true(manager.soft_ms() == 6, "soft limit escaped safe clock ceiling");
    expect_true(manager.hard_ms() == 6, "hard limit escaped safe clock ceiling");

    std::this_thread::sleep_for(std::chrono::milliseconds(8));
    expect_true(manager.on_iter(1, 1, 0, 0.0),
                "minimum thinking time escaped the hard limit in on_iter");
    expect_true(manager.soft_ms() <= manager.hard_ms(), "soft limit exceeds hard limit");
}

void test_no_increment_emergency() {
    Tune::time_no_inc_emergency_ms = 250;
    Tune::time_no_inc_emergency_max_ms = 10;

    TimeControl tc;
    tc.side = WHITE;
    tc.wtime = 200;
    tc.winc = 0;
    tc.move_overhead = 10;
    tc.min_think_ms = 500;

    TimeManager manager;
    manager.init(tc);
    expect_true(manager.soft_ms() == 10, "no-increment emergency soft cap failed");
    expect_true(manager.hard_ms() == 10, "no-increment emergency hard cap failed");
}

void test_no_increment_clock_survival() {
    Tune::time_no_inc_emergency_ms = 250;
    Tune::time_no_inc_emergency_max_ms = 10;

    int remaining = 1'000;
    int allocations = 0;
    while (remaining > 10) {
        TimeControl tc;
        tc.side = WHITE;
        tc.wtime = remaining;
        tc.winc = 0;
        tc.move_overhead = 10;
        tc.min_think_ms = 0;

        TimeManager manager;
        manager.init(tc);
        expect_true(manager.hard_ms() >= 1, "non-positive hard limit");
        expect_true(manager.hard_ms() + tc.move_overhead <= remaining,
                    "no-increment allocation consumes the reserved clock");

        remaining -= static_cast<int>(manager.hard_ms()) + tc.move_overhead;
        ++allocations;
    }
    expect_true(allocations >= 10, "no-increment survival simulation ended too early");
}

} // namespace

int main() {
    test_exhausted_clock();
    test_repeating_control_boundary();
    test_node_share_scaling();
    test_deep_eval_stability_scaling();
    test_adaptive_scalers_compose();
    test_fixed_movetime_reserves_overhead();
    test_fixed_movetime_disables_adaptive_scaling();
    test_forced_move_stops_early();
    test_explicit_moves_to_go();
    test_black_clock_selection();
    test_safe_clock_ceiling_overrides_minimums();
    test_no_increment_emergency();
    test_no_increment_clock_survival();
    std::cout << "[PASS] Time manager suite\n";
    return 0;
}
