#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "flashkv/ds/skip_list.hpp"

using flashkv::Entry;
using flashkv::ds::SkipList;

TEST(SkipListTest, InsertAndFindOrdered) {
    SkipList<> list;
    list.Insert("delta", "4", 1, false);
    list.Insert("alpha", "1", 2, false);
    list.Insert("charlie", "3", 3, false);
    list.Insert("bravo", "2", 4, false);

    EXPECT_EQ(list.Size(), 4u);
    Entry out;
    ASSERT_TRUE(list.Find("alpha", &out));
    EXPECT_EQ(out.value, "1");
    ASSERT_TRUE(list.Find("delta", &out));
    EXPECT_EQ(out.value, "4");
    EXPECT_FALSE(list.Find("zulu", &out));
}

TEST(SkipListTest, SequenceNumberVersioningAndTombstone) {
    SkipList<> list;
    list.Insert("k1", "old", 1, false);
    list.Insert("k1", "new", 5, false);

    Entry out;
    ASSERT_TRUE(list.Get("k1", &out));
    EXPECT_EQ(out.value, "new");
    EXPECT_EQ(out.seq_num, 5u);
    EXPECT_FALSE(out.is_tombstone);

    // Tombstone with higher seq_num shadows earlier value
    list.Insert("k1", "", 9, true);
    ASSERT_TRUE(list.Get("k1", &out));
    EXPECT_TRUE(out.is_tombstone);
    EXPECT_EQ(out.seq_num, 9u);
}

TEST(SkipListTest, RangeScanAndEmptyBounds) {
    SkipList<> list;
    for (int i = 0; i < 10; ++i) {
        list.Insert("k" + std::to_string(i), "v" + std::to_string(i),
                    static_cast<uint64_t>(i + 1), false);
    }

    auto slice = list.RangeScan("k3", "k6");
    ASSERT_EQ(slice.size(), 4u);
    EXPECT_EQ(slice.front().key, "k3");
    EXPECT_EQ(slice.back().key, "k6");

    auto all = list.RangeScan("", "");
    EXPECT_EQ(all.size(), 10u);
    EXPECT_GT(list.ApproximateMemoryUsage(), 0u);
}
