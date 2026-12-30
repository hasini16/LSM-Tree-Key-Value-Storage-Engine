#include <gtest/gtest.h>

#include <string>

#include "flashkv/ds/bloom_filter.hpp"

using flashkv::ds::BloomFilter;

TEST(BloomFilterTest, ZeroFalseNegativesAndTargetFPRate) {
    constexpr std::size_t kItems = 10000;
    BloomFilter bf(kItems, 0.01);

    for (std::size_t i = 0; i < kItems; ++i) {
        bf.Add("key_" + std::to_string(i));
    }

    // Strict 0% false negatives guarantee
    for (std::size_t i = 0; i < kItems; ++i) {
        EXPECT_TRUE(bf.MightContain("key_" + std::to_string(i)));
    }

    // Empirical false positive rate should stay close to 1% (allow generous 3% ceiling)
    std::size_t fps = 0;
    for (std::size_t i = kItems; i < kItems * 2; ++i) {
        if (bf.MightContain("missing_" + std::to_string(i))) {
            ++fps;
        }
    }
    const double fp_rate = static_cast<double>(fps) / static_cast<double>(kItems);
    EXPECT_LT(fp_rate, 0.03);
}

TEST(BloomFilterTest, BinarySerializationRoundtrip) {
    BloomFilter original(500, 0.01);
    for (int i = 0; i < 500; ++i) {
        original.Add("item_" + std::to_string(i));
    }

    const std::string blob = original.Serialize();
    BloomFilter restored(1, 0.1);
    ASSERT_TRUE(BloomFilter::Deserialize(blob, &restored));
    EXPECT_EQ(original.BitCount(), restored.BitCount());
    EXPECT_EQ(original.HashCount(), restored.HashCount());

    for (int i = 0; i < 500; ++i) {
        EXPECT_TRUE(restored.MightContain("item_" + std::to_string(i)));
    }
    EXPECT_FALSE(BloomFilter::Deserialize("bad", &restored));
}
