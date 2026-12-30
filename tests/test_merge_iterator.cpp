#include <gtest/gtest.h>

#include <memory>
#include <vector>

#include "flashkv/ds/merge_iterator.hpp"
#include "flashkv/ds/skip_list.hpp"

using flashkv::Entry;
using flashkv::ISortedIterator;
using flashkv::ds::MergeIterator;
using flashkv::ds::VectorSortedIterator;

TEST(MergeIteratorTest, MultiStreamDedupAndTombstoneSuppression) {
    std::vector<Entry> s1 = {
        {"a", "old_a", 1, false},
        {"b", "val_b", 2, false},
        {"d", "old_d", 1, false},
    };
    std::vector<Entry> s2 = {
        {"a", "new_a", 5, false},
        {"c", "val_c", 4, false},
        {"d", "", 6, true},  // Tombstone shadows old_d
    };
    std::vector<Entry> s3 = {
        {"b", "newest_b", 10, false},
        {"e", "val_e", 3, false},
    };

    std::vector<std::unique_ptr<ISortedIterator>> sources;
    sources.push_back(std::make_unique<VectorSortedIterator>(std::move(s1)));
    sources.push_back(std::make_unique<VectorSortedIterator>(std::move(s2)));
    sources.push_back(std::make_unique<VectorSortedIterator>(std::move(s3)));

    MergeIterator it(std::move(sources), /*drop_tombstones=*/true);
    std::vector<Entry> merged;
    while (it.Valid()) {
        merged.push_back(it.Current());
        it.Next();
    }

    ASSERT_EQ(merged.size(), 4u);
    EXPECT_EQ(merged[0].key, "a");
    EXPECT_EQ(merged[0].value, "new_a");
    EXPECT_EQ(merged[1].key, "b");
    EXPECT_EQ(merged[1].value, "newest_b");
    EXPECT_EQ(merged[2].key, "c");
    EXPECT_EQ(merged[2].value, "val_c");
    EXPECT_EQ(merged[3].key, "e");
    EXPECT_EQ(merged[3].value, "val_e");
}
