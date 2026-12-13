#include "scheduler.hpp"

#include <chrono>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <random>
#include <string>
#include <vector>

namespace {

using namespace pbl2;

// Random task generator matching team experiment spec (Dec 12):
// - Period: random from {5, 10, 20, 40}
// - Runtime: random integer in [1, floor(0.30 * period)]
// - Level: random from {"High", "Mid", "Low"}
std::vector<Task> generateRandomTasks(int n, uint32_t seed) {
    static const int kPeriods[4] = {5, 10, 20, 40};
    static const char* kLevels[3] = {"High", "Mid", "Low"};

    std::mt19937 rng(seed);
    std::uniform_int_distribution<int> p_dist(0, 3);
    std::uniform_int_distribution<int> l_dist(0, 2);

    std::vector<Task> tasks;
    tasks.reserve(static_cast<size_t>(n));
    for (int i = 0; i < n; ++i) {
        int T = kPeriods[p_dist(rng)];
        int max_c = std::max(1, (T * 3) / 10);  // ~30% of period: 1, 3, 6, 12
        std::uniform_int_distribution<int> c_dist(1, max_c);
        int C = c_dist(rng);
        tasks.push_back({"T" + std::to_string(i + 1), C, T, kLevels[l_dist(rng)]});
    }
    return tasks;
}

void printPlanSummary(
    const std::string& title,
    const Plan& plan,
    const LowerBoundResult& lb,
    const CheckResult& chk,
    const HeuristicStats& st,
    double time_ms) {
    std::cout << "=== " << title << " ===\n";
    for (const auto& c : plan.cores) {
        std::cout << "Core " << c.id;
        if (!c.level.empty()) std::cout << " [" << c.level << "]";
        std::cout << " (util=" << std::fixed << std::setprecision(2) << c.util() << "): ";
        for (size_t i = 0; i < c.tasks.size(); ++i) {
            if (i > 0) std::cout << ", ";
            const auto& t = c.tasks[i];
            std::cout << t.id << "(C=" << t.runtime << ",T=" << t.period
                      << ",s=" << c.offsets[i] << ")";
        }
        std::cout << "\n";
    }
    std::cout << "Cores used      : " << plan.coreCount() << "\n"
              << "Lower bound     : " << lb.lower_bound
              << " (util=" << lb.util_bound
              << ", clique=" << lb.clique_bound
              << (lb.clique_exact ? "" : " cutoff") << ")\n"
              << "Gap to bound    : " << (plan.coreCount() - lb.lower_bound) << "\n"
              << "Max core util   : " << std::fixed << std::setprecision(4) << plan.maxUtil() << "\n"
              << "Runtime         : " << std::fixed << std::setprecision(3) << time_ms << " ms\n"
              << "Stats           : quick=" << st.quick_fits
              << ", repack=" << st.repacked_fits
              << ", cutoffs=" << st.search_cutoffs
              << ", consolidated=" << st.cores_eliminated
              << ", balance_moves=" << st.balance_moves << "\n"
              << "checkPlan       : " << (chk.valid ? "PASS (0 collisions)" : "FAIL") << "\n";
    for (const auto& err : chk.errors) {
        std::cout << "  ERROR: " << err << "\n";
    }
}

void runScaleBenchmark(const std::string& csv_out_path) {
    std::ofstream csv(csv_out_path);
    csv << "experiment,n,seed,algorithm,cores,lower_bound,max_util,time_ms,valid,timeout\n";

    const std::vector<int> sizes = {50, 100, 200, 500};
    const int seeds_per_size = 10;

    std::cout << "=== Experiment 3: Heuristic at Scale (FFD + Consolidate + Balance) ===\n";
    std::cout << std::left
              << std::setw(6) << "n"
              << std::setw(12) << "avg_cores"
              << std::setw(10) << "avg_lb"
              << std::setw(12) << "avg_ratio"
              << std::setw(10) << "max_gap"
              << std::setw(10) << "exact_lb"
              << std::setw(12) << "avg_ms"
              << "valid\n";
    std::cout << std::string(78, '-') << "\n";

    HeuristicOptions opts;
    for (int n : sizes) {
        double sum_cores = 0, sum_lb = 0, sum_ratio = 0, sum_ms = 0;
        int max_gap = 0, exact_lb_cnt = 0, valid_cnt = 0;

        for (int seed = 1; seed <= seeds_per_size; ++seed) {
            auto tasks = generateRandomTasks(n, static_cast<uint32_t>(1000 + seed));
            auto t0 = std::chrono::steady_clock::now();
            Plan plan = heuristic(tasks, opts);
            auto t1 = std::chrono::steady_clock::now();
            double time_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

            auto lb = lowerBound(tasks);
            auto chk = checkPlan(tasks, plan);
            int gap = plan.coreCount() - lb.lower_bound;
            double ratio = static_cast<double>(plan.coreCount()) / lb.lower_bound;

            sum_cores += plan.coreCount();
            sum_lb += lb.lower_bound;
            sum_ratio += ratio;
            sum_ms += time_ms;
            if (gap > max_gap) max_gap = gap;
            if (gap == 0) exact_lb_cnt++;
            if (chk.valid && chk.collision_count == 0) valid_cnt++;

            csv << "exp3_scale," << n << "," << seed << ",heuristic,"
                << plan.coreCount() << "," << lb.lower_bound << ","
                << std::fixed << std::setprecision(4) << plan.maxUtil() << ","
                << std::fixed << std::setprecision(3) << time_ms << ","
                << (chk.valid ? 1 : 0) << ",0\n";
        }

        std::cout << std::left
                  << std::setw(6) << n
                  << std::setw(12) << std::fixed << std::setprecision(2) << (sum_cores / seeds_per_size)
                  << std::setw(10) << std::fixed << std::setprecision(2) << (sum_lb / seeds_per_size)
                  << std::setw(12) << std::fixed << std::setprecision(4) << (sum_ratio / seeds_per_size)
                  << std::setw(10) << max_gap
                  << std::setw(10) << (std::to_string(exact_lb_cnt) + "/" + std::to_string(seeds_per_size))
                  << std::setw(12) << std::fixed << std::setprecision(3) << (sum_ms / seeds_per_size)
                  << valid_cnt << "/" << seeds_per_size << "\n";
    }
    std::cout << "\nSaved CSV to " << csv_out_path << "\n";
}

}  // namespace

int main(int argc, char** argv) {
    HeuristicOptions opts;
    bool json_only = false;
    bool run_bench = false;
    std::string csv_in;
    std::string json_out;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--bench") {
            run_bench = true;
        } else if (arg == "--json") {
            json_only = true;
        } else if (arg == "--no-consolidate") {
            opts.consolidate = false;
        } else if (arg == "--no-balance") {
            opts.balance_load = false;
        } else if (arg == "--order" && i + 1 < argc) {
            std::string v = argv[++i];
            if (v == "runtime") opts.order = SortOrder::RuntimeDesc;
            else if (v == "util") opts.order = SortOrder::UtilDesc;
            else if (v == "none") opts.order = SortOrder::InputOrder;
            else {
                std::cerr << "Unknown --order: " << v << "\n";
                return 1;
            }
        } else if (arg == "--fit" && i + 1 < argc) {
            std::string v = argv[++i];
            if (v == "first") opts.fit = FitPolicy::FirstFit;
            else if (v == "best") opts.fit = FitPolicy::BestFit;
            else {
                std::cerr << "Unknown --fit: " << v << "\n";
                return 1;
            }
        } else if (arg == "--csv" && i + 1 < argc) {
            csv_in = argv[++i];
        } else if (arg == "--json-out" && i + 1 < argc) {
            json_out = argv[++i];
        } else if (arg == "--case12") {
            csv_in.clear();
        } else if (arg == "-h" || arg == "--help") {
            std::cout
                << "Usage: ffd_scheduler [options]\n"
                << "  --case12            Run on built-in 12-task automotive case study (default)\n"
                << "  --csv <path>        Load tasks from CSV file\n"
                << "  --bench             Run Experiment 3 scale benchmark (n=50..500) -> heuristic_scale.csv\n"
                << "  --json              Print plan JSON to stdout\n"
                << "  --json-out <path>   Write visualizer-compatible JSON plan to file\n"
                << "  --order <runtime|util|none>  Task sort order (default: runtime)\n"
                << "  --fit <first|best>           Core fit policy (default: first)\n"
                << "  --no-consolidate    Disable empty-core consolidation pass\n"
                << "  --no-balance        Disable max-utilization load balancing pass\n";
            return 0;
        }
    }

    if (run_bench) {
        runScaleBenchmark("heuristic_scale.csv");
        return 0;
    }

    std::vector<Task> tasks = csv_in.empty() ? car12Tasks() : loadTasksCsv(csv_in);
    std::string title = csv_in.empty() ? "12-Task Automotive Case Study" : csv_in;

    HeuristicStats stats;
    auto t0 = std::chrono::steady_clock::now();
    Plan plan = heuristic(tasks, opts, &stats);
    auto t1 = std::chrono::steady_clock::now();
    double time_ms = std::chrono::duration<double, std::milli>(t1 - t0).count();

    auto lb = lowerBound(tasks);
    auto chk = checkPlan(tasks, plan);

    if (!json_out.empty()) {
        std::ofstream out(json_out);
        out << planToJson(plan);
    }

    if (json_only) {
        std::cout << planToJson(plan);
    } else {
        printPlanSummary(title, plan, lb, chk, stats, time_ms);
        if (!json_out.empty()) {
            std::cout << "Wrote JSON plan : " << json_out << "\n";
        }
    }
    return chk.valid ? 0 : 1;
}
