#include <algorithm>
#include <chrono>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <random>
#include <string>
#include <vector>

#include "flashkv/db.hpp"

namespace {

using Clock = std::chrono::steady_clock;

struct BenchResult {
    std::string label;
    double ops_per_sec{0.0};
    double p50_us{0.0};
    double p95_us{0.0};
    double p99_us{0.0};
};

BenchResult Summarize(const std::string& label,
                      std::vector<double>& latencies_us,
                      double total_seconds) {
    std::sort(latencies_us.begin(), latencies_us.end());
    auto pct = [&](double p) -> double {
        if (latencies_us.empty()) return 0.0;
        const std::size_t idx = std::min(
            latencies_us.size() - 1,
            static_cast<std::size_t>(p * static_cast<double>(latencies_us.size() - 1)));
        return latencies_us[idx];
    };
    return BenchResult{
        label,
        total_seconds > 0.0 ? static_cast<double>(latencies_us.size()) / total_seconds : 0.0,
        pct(0.50),
        pct(0.95),
        pct(0.99)};
}

void PrintRow(const BenchResult& r) {
    std::cout << std::left << std::setw(26) << r.label
              << std::right << std::setw(12) << std::fixed << std::setprecision(0) << r.ops_per_sec
              << " ops/s  | P50: " << std::setw(7) << std::setprecision(1) << r.p50_us
              << " us | P95: " << std::setw(7) << r.p95_us
              << " us | P99: " << std::setw(7) << r.p99_us << " us\n";
}

std::string PadKey(std::size_t i) {
    std::string s = std::to_string(i);
    if (s.size() < 8) s = std::string(8 - s.size(), '0') + s;
    return "key_" + s;
}

void RunSuite(const std::string& suite_name,
              flashkv::CachePolicy cache_policy,
              flashkv::CompactionPolicy compaction_policy,
              std::size_t num_keys) {
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / ("flashkv_bench_" + suite_name);
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);

    flashkv::EngineOptions opts;
    opts.SetDataDir(dir.string())
        .SetMemTableSize(128 * 1024)
        .SetCacheCapacity(2048)
        .SetCachePolicy(cache_policy)
        .SetCompactionPolicy(compaction_policy)
        .SetSyncMode(flashkv::SyncMode::kBuffered)
        .SetL0Threshold(4)
        .SetSizeTieredThreshold(4)
        .SetBackgroundCompaction(false);

    auto db_res = flashkv::FlashKVDB::Open(opts);
    if (!db_res.ok()) {
        std::cerr << "Failed to open bench DB: " << db_res.status.ToString() << "\n";
        return;
    }
    auto& db = *db_res.value;

    const std::string val(128, 'v');
    std::mt19937_64 rng(42);
    std::vector<std::size_t> shuffled(num_keys);
    for (std::size_t i = 0; i < num_keys; ++i) shuffled[i] = i;
    std::shuffle(shuffled.begin(), shuffled.end(), rng);

    std::cout << "\n=== " << suite_name << " (" << num_keys << " ops) ===\n";

    // 1. Sequential Writes
    {
        std::vector<double> lats;
        lats.reserve(num_keys);
        const auto start = Clock::now();
        for (std::size_t i = 0; i < num_keys; ++i) {
            const auto t0 = Clock::now();
            db.Put(PadKey(i), val);
            const auto t1 = Clock::now();
            lats.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
        }
        const double total_s = std::chrono::duration<double>(Clock::now() - start).count();
        PrintRow(Summarize("Sequential Writes", lats, total_s));
    }

    db.Flush();

    // 2. Random Writes
    {
        std::vector<double> lats;
        lats.reserve(num_keys);
        const auto start = Clock::now();
        for (std::size_t idx : shuffled) {
            const auto t0 = Clock::now();
            db.Put(PadKey(idx), val);
            const auto t1 = Clock::now();
            lats.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
        }
        const double total_s = std::chrono::duration<double>(Clock::now() - start).count();
        PrintRow(Summarize("Random Writes", lats, total_s));
    }

    db.Flush();
    db.Compact();

    // 3. Random Reads (Existing Keys, skewed 80/20 hotset to compare LRU vs LFU)
    {
        std::vector<double> lats;
        lats.reserve(num_keys);
        std::uniform_int_distribution<std::size_t> coin(0, 9);
        std::uniform_int_distribution<std::size_t> hot(0, std::max<std::size_t>(num_keys / 10, 1) - 1);
        std::uniform_int_distribution<std::size_t> cold(0, num_keys - 1);
        const auto start = Clock::now();
        for (std::size_t i = 0; i < num_keys; ++i) {
            const std::size_t k = (coin(rng) < 8) ? hot(rng) : cold(rng);
            const auto t0 = Clock::now();
            (void)db.Get(PadKey(k));
            const auto t1 = Clock::now();
            lats.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
        }
        const double total_s = std::chrono::duration<double>(Clock::now() - start).count();
        PrintRow(Summarize("Random Reads (Existing)", lats, total_s));
    }

    // 4. Random Reads (Missing Keys -> Bloom Filter short-circuit)
    {
        std::vector<double> lats;
        lats.reserve(num_keys);
        const auto start = Clock::now();
        for (std::size_t i = 0; i < num_keys; ++i) {
            const auto t0 = Clock::now();
            (void)db.Get("missing_" + std::to_string(i));
            const auto t1 = Clock::now();
            lats.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
        }
        const double total_s = std::chrono::duration<double>(Clock::now() - start).count();
        PrintRow(Summarize("Random Reads (Missing)", lats, total_s));
    }

    // 5. Range Scans (window = 50 keys)
    {
        const std::size_t scan_ops = std::min<std::size_t>(num_keys / 10, 500);
        std::vector<double> lats;
        lats.reserve(scan_ops);
        std::uniform_int_distribution<std::size_t> start_dist(0, num_keys > 60 ? num_keys - 60 : 0);
        const auto start = Clock::now();
        for (std::size_t i = 0; i < scan_ops; ++i) {
            const std::size_t s = start_dist(rng);
            const auto t0 = Clock::now();
            (void)db.Scan(PadKey(s), PadKey(s + 50), 50);
            const auto t1 = Clock::now();
            lats.push_back(std::chrono::duration<double, std::micro>(t1 - t0).count());
        }
        const double total_s = std::chrono::duration<double>(Clock::now() - start).count();
        PrintRow(Summarize("Range Scans (50 keys)", lats, total_s));
    }

    const auto st = db.Stats();
    std::cout << "  Cache hit rate: " << std::fixed << std::setprecision(2)
              << (st.CacheHitRate() * 100.0) << "% | Bloom rejections: " << st.bloom_rejections
              << " | Bloom FP: " << st.bloom_false_positives
              << " | Write Amp: " << st.WriteAmplification() << "x\n";

    db.Close();
    std::filesystem::remove_all(dir, ec);
}

}  // namespace

int main(int argc, char* argv[]) {
    std::size_t num_keys = 10000;
    if (argc > 1) {
        num_keys = std::stoull(argv[1]);
    }

    std::cout << "FlashKV Benchmark Harness (keys per phase: " << num_keys << ")\n";
    RunSuite("LRU_Leveled", flashkv::CachePolicy::kLRU, flashkv::CompactionPolicy::kLeveled, num_keys);
    RunSuite("LFU_Leveled", flashkv::CachePolicy::kLFU, flashkv::CompactionPolicy::kLeveled, num_keys);
    RunSuite("LRU_SizeTiered", flashkv::CachePolicy::kLRU, flashkv::CompactionPolicy::kSizeTiered, num_keys);
    return 0;
}
