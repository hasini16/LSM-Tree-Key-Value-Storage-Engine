#include <gtest/gtest.h>

#include <filesystem>
#include <map>
#include <random>
#include <string>
#include <vector>

#include "flashkv/db.hpp"

using flashkv::CachePolicy;
using flashkv::CompactionPolicy;
using flashkv::EngineOptions;
using flashkv::FlashKVDB;

TEST(DifferentialFuzzTest, FiftyThousandRandomOpsMatchStdMapOracle) {
    const auto dir = std::filesystem::temp_directory_path() / "flashkv_test_diff_fuzz";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);

    auto make_opts = [&]() {
        EngineOptions opts;
        opts.SetDataDir(dir.string())
            .SetMemTableSize(8 * 1024)
            .SetCacheCapacity(256)
            .SetCachePolicy(CachePolicy::kLRU)
            .SetCompactionPolicy(CompactionPolicy::kLeveled)
            .SetL0Threshold(4)
            .SetBackgroundCompaction(false);
        return opts;
    };

    auto db_res = FlashKVDB::Open(make_opts());
    ASSERT_TRUE(db_res.ok());
    auto db = std::move(db_res.value);

    std::map<std::string, std::string> oracle;
    std::mt19937_64 rng(0xF1A54C0DEULL);
    std::uniform_int_distribution<int> op_dist(0, 999);
    std::uniform_int_distribution<int> key_dist(0, 499);
    std::uniform_int_distribution<int> val_dist(0, 99999);

    auto make_key = [](int k) {
        std::string s = std::to_string(k);
        if (s.size() < 4) s = std::string(4 - s.size(), '0') + s;
        return "key_" + s;
    };

    constexpr int kTotalOps = 50000;
    for (int i = 0; i < kTotalOps; ++i) {
        const int op = op_dist(rng);
        const std::string key = make_key(key_dist(rng));

        if (op < 450) {
            // Put
            const std::string val = "val_" + std::to_string(val_dist(rng));
            ASSERT_TRUE(db->Put(key, val).ok());
            oracle[key] = val;
        } else if (op < 650) {
            // Delete
            ASSERT_TRUE(db->Delete(key).ok());
            oracle.erase(key);
        } else if (op < 920) {
            // Get
            const auto res = db->Get(key);
            const auto oit = oracle.find(key);
            if (oit == oracle.end()) {
                EXPECT_FALSE(res.ok()) << "op=" << i << " key=" << key;
            } else {
                ASSERT_TRUE(res.ok()) << "op=" << i << " key=" << key;
                EXPECT_EQ(res.value, oit->second) << "op=" << i << " key=" << key;
            }
        } else if (op < 975) {
            // Scan
            int k1 = key_dist(rng);
            int k2 = key_dist(rng);
            if (k1 > k2) std::swap(k1, k2);
            const std::string start_k = make_key(k1);
            const std::string end_k = make_key(k2);
            const std::size_t limit = 25;

            const auto actual = db->Scan(start_k, end_k, limit);
            std::vector<flashkv::KeyValue> expected;
            for (auto it = oracle.lower_bound(start_k);
                 it != oracle.end() && it->first <= end_k && expected.size() < limit;
                 ++it) {
                expected.push_back({it->first, it->second});
            }
            ASSERT_EQ(actual, expected) << "op=" << i << " range=[" << start_k << "," << end_k << "]";
        } else if (op < 988) {
            ASSERT_TRUE(db->Flush().ok());
        } else if (op < 996) {
            ASSERT_TRUE(db->Compact().ok());
        } else {
            // Simulated close + reopen (recovery check)
            ASSERT_TRUE(db->Close().ok());
            auto reopened = FlashKVDB::Open(make_opts());
            ASSERT_TRUE(reopened.ok());
            db = std::move(reopened.value);
        }
    }

    // Final full comparison
    for (int k = 0; k < 500; ++k) {
        const std::string key = make_key(k);
        const auto res = db->Get(key);
        const auto oit = oracle.find(key);
        if (oit == oracle.end()) {
            EXPECT_FALSE(res.ok());
        } else {
            ASSERT_TRUE(res.ok());
            EXPECT_EQ(res.value, oit->second);
        }
    }

    db->Close();
    std::filesystem::remove_all(dir, ec);
}
