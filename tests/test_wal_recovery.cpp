#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>

#include "flashkv/wal/wal_manager.hpp"

using flashkv::SyncMode;
using flashkv::wal::OpType;
using flashkv::wal::WALManager;
using flashkv::wal::WALRecord;

TEST(WALRecoveryTest, NormalReplayAndTornTailTruncation) {
    const auto dir = std::filesystem::temp_directory_path() / "flashkv_test_wal_recovery";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);

    {
        WALManager wal(dir, SyncMode::kSyncAlways);
        ASSERT_TRUE(wal.Open(1).ok());
        ASSERT_TRUE(wal.Append({1, OpType::kPut, "alpha", "one"}).ok());
        ASSERT_TRUE(wal.Append({2, OpType::kPut, "beta", "two"}).ok());
        ASSERT_TRUE(wal.Append({3, OpType::kDelete, "alpha", ""}).ok());
        wal.Close();
    }

    // Normal replay
    {
        auto rec = WALManager::Recover(dir);
        ASSERT_TRUE(rec.status.ok());
        ASSERT_EQ(rec.records.size(), 3u);
        EXPECT_EQ(rec.max_seq_num, 3u);
        EXPECT_EQ(rec.truncated_bytes, 0u);
    }

    // Simulate power loss mid-write by chopping the last 5 bytes off the WAL file
    const auto wal_file = dir / "000001.wal";
    const auto orig_size = std::filesystem::file_size(wal_file);
    std::filesystem::resize_file(wal_file, orig_size - 5);

    {
        auto rec = WALManager::Recover(dir);
        ASSERT_TRUE(rec.status.ok());
        ASSERT_EQ(rec.records.size(), 2u);
        EXPECT_EQ(rec.records[0].key, "alpha");
        EXPECT_EQ(rec.records[1].key, "beta");
        EXPECT_EQ(rec.max_seq_num, 2u);
        EXPECT_GT(rec.truncated_bytes, 0u);
    }

    std::filesystem::remove_all(dir, ec);
}
