#include <gtest/gtest.h>

#include <filesystem>
#include <string>

#include "flashkv/db.hpp"

using flashkv::CompactionPolicy;
using flashkv::EngineOptions;
using flashkv::FlashKVDB;

namespace {

void VerifyCompaction(CompactionPolicy policy, const std::string& suffix) {
    const auto dir = std::filesystem::temp_directory_path() / ("flashkv_test_compact_" + suffix);
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);

    EngineOptions opts;
    opts.SetDataDir(dir.string())
        .SetMemTableSize(1024)
        .SetCompactionPolicy(policy)
        .SetL0Threshold(3)
        .SetSizeTieredThreshold(3)
        .SetBackgroundCompaction(false);

    auto db_res = FlashKVDB::Open(opts);
    ASSERT_TRUE(db_res.ok());
    auto& db = *db_res.value;

    for (int round = 0; round < 5; ++round) {
        for (int i = 0; i < 30; ++i) {
            ASSERT_TRUE(db.Put("k" + std::to_string(i), "v_" + std::to_string(round)).ok());
        }
        ASSERT_TRUE(db.Flush().ok());
    }

    // Delete even keys and flush
    for (int i = 0; i < 30; i += 2) {
        ASSERT_TRUE(db.Delete("k" + std::to_string(i)).ok());
    }
    ASSERT_TRUE(db.Flush().ok());

    const std::size_t before = db.Stats().sstable_count;
    ASSERT_GT(before, 1u);

    ASSERT_TRUE(db.Compact().ok());
    const std::size_t after = db.Stats().sstable_count;
    EXPECT_LE(after, 1u);

    for (int i = 0; i < 30; ++i) {
        auto res = db.Get("k" + std::to_string(i));
        if (i % 2 == 0) {
            EXPECT_FALSE(res.ok());
        } else {
            ASSERT_TRUE(res.ok());
            EXPECT_EQ(res.value, "v_4");
        }
    }

    db.Close();
    std::filesystem::remove_all(dir, ec);
}

}  // namespace

TEST(CompactionTest, SizeTieredCompactionMergesAndReclaimsTombstones) {
    VerifyCompaction(CompactionPolicy::kSizeTiered, "size_tiered");
}

TEST(CompactionTest, LeveledCompactionMergesAndReclaimsTombstones) {
    VerifyCompaction(CompactionPolicy::kLeveled, "leveled");
}
