#include <gtest/gtest.h>

#include <atomic>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include "flashkv/db.hpp"

using flashkv::EngineOptions;
using flashkv::FlashKVDB;

TEST(ConcurrencyTest, MultiThreadedReadersWritersWithBackgroundCompaction) {
    const auto dir = std::filesystem::temp_directory_path() / "flashkv_test_concurrency";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);

    EngineOptions opts;
    opts.SetDataDir(dir.string())
        .SetMemTableSize(4 * 1024)
        .SetL0Threshold(3)
        .SetCacheCapacity(128)
        .SetBackgroundCompaction(true);

    auto db_res = FlashKVDB::Open(opts);
    ASSERT_TRUE(db_res.ok());
    auto& db = *db_res.value;

    constexpr int kWriters = 4;
    constexpr int kReaders = 4;
    constexpr int kKeysPerWriter = 300;
    std::atomic<bool> writers_done{false};
    std::atomic<uint64_t> write_errors{0};

    std::vector<std::thread> threads;
    for (int w = 0; w < kWriters; ++w) {
        threads.emplace_back([&, w]() {
            for (int i = 0; i < kKeysPerWriter; ++i) {
                const std::string key = "w" + std::to_string(w) + "_k" + std::to_string(i);
                const std::string val = "v_" + std::to_string(i);
                if (!db.Put(key, val).ok()) {
                    write_errors.fetch_add(1, std::memory_order_relaxed);
                }
            }
        });
    }

    for (int r = 0; r < kReaders; ++r) {
        threads.emplace_back([&, r]() {
            int i = 0;
            while (!writers_done.load(std::memory_order_acquire) || i < 100) {
                const std::string key = "w" + std::to_string(r % kWriters) +
                                        "_k" + std::to_string(i % kKeysPerWriter);
                (void)db.Get(key);
                if (i % 50 == 0) {
                    (void)db.Scan("w0_", "w4_", 20);
                }
                ++i;
            }
        });
    }

    for (int w = 0; w < kWriters; ++w) {
        threads[w].join();
    }
    writers_done.store(true, std::memory_order_release);
    for (std::size_t i = kWriters; i < threads.size(); ++i) {
        threads[i].join();
    }

    EXPECT_EQ(write_errors.load(), 0u);

    // Verify all written keys are intact
    for (int w = 0; w < kWriters; ++w) {
        for (int i = 0; i < kKeysPerWriter; ++i) {
            const std::string key = "w" + std::to_string(w) + "_k" + std::to_string(i);
            const auto res = db.Get(key);
            ASSERT_TRUE(res.ok()) << "missing key " << key;
            EXPECT_EQ(res.value, "v_" + std::to_string(i));
        }
    }

    db.Close();
    std::filesystem::remove_all(dir, ec);
}
