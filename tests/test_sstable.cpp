#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "flashkv/sstable/sstable_builder.hpp"
#include "flashkv/sstable/sstable_reader.hpp"

using flashkv::Entry;
using flashkv::sstable::SSTableBuilder;
using flashkv::sstable::SSTableMeta;
using flashkv::sstable::SSTableReader;

TEST(SSTableTest, BuildReadRoundtripAndCorruptionDetection) {
    const auto dir = std::filesystem::temp_directory_path() / "flashkv_test_sstable";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    const auto sst_path = dir / "000001.sst";

    std::vector<Entry> entries;
    for (int i = 0; i < 200; ++i) {
        std::string key = "k_" + std::string(4 - std::to_string(i).size(), '0') + std::to_string(i);
        entries.push_back(Entry{key, "val_" + std::to_string(i), static_cast<uint64_t>(i + 1), false});
    }

    SSTableBuilder builder(/*sparse_index_interval=*/8, /*bloom_fp_rate=*/0.01);
    SSTableMeta meta;
    ASSERT_TRUE(builder.Build(sst_path, 1, 0, entries, &meta).ok());
    EXPECT_EQ(meta.entry_count, 200u);

    auto reader_res = SSTableReader::Open(meta);
    ASSERT_TRUE(reader_res.ok());
    auto reader = reader_res.value;

    for (const auto& e : entries) {
        Entry out;
        ASSERT_TRUE(reader->Get(e.key, &out));
        EXPECT_EQ(out.value, e.value);
        EXPECT_EQ(out.seq_num, e.seq_num);
    }

    Entry missing;
    EXPECT_FALSE(reader->Get("does_not_exist", &missing));

    // Flip one byte inside the data area and verify CRC32 catches corruption
    {
        std::fstream fs(sst_path, std::ios::binary | std::ios::in | std::ios::out);
        ASSERT_TRUE(fs.is_open());
        fs.seekg(5, std::ios::beg);
        char b = 0;
        fs.read(&b, 1);
        b ^= 0x5A;
        fs.seekp(5, std::ios::beg);
        fs.write(&b, 1);
    }
    auto corrupt_res = SSTableReader::Open(meta);
    EXPECT_FALSE(corrupt_res.ok());

    std::filesystem::remove_all(dir, ec);
}
