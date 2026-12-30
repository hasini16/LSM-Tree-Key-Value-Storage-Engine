#include <gtest/gtest.h>

#include <string>

#include "flashkv/cache/cache_factory.hpp"

using flashkv::CachePolicy;
using flashkv::cache::CacheFactory;

TEST(CacheTest, LRUEvictionOrderAndPromotion) {
    auto cache = CacheFactory::Create(CachePolicy::kLRU, 2);
    cache->Put("a", "1");
    cache->Put("b", "2");

    std::string val;
    ASSERT_TRUE(cache->Get("a", &val));  // Promotes "a" to MRU
    EXPECT_EQ(val, "1");

    cache->Put("c", "3");  // Evicts "b" (LRU)
    EXPECT_FALSE(cache->Get("b", &val));
    ASSERT_TRUE(cache->Get("a", &val));
    EXPECT_EQ(val, "1");
    ASSERT_TRUE(cache->Get("c", &val));
    EXPECT_EQ(val, "3");

    cache->Erase("a");
    EXPECT_EQ(cache->Size(), 1u);
}

TEST(CacheTest, LFUEvictionOrderByFrequency) {
    auto cache = CacheFactory::Create(CachePolicy::kLFU, 2);
    cache->Put("a", "1");
    cache->Put("b", "2");

    std::string val;
    ASSERT_TRUE(cache->Get("a", &val));  // freq(a) = 2
    ASSERT_TRUE(cache->Get("a", &val));  // freq(a) = 3
    // freq(b) = 1

    cache->Put("c", "3");  // Evicts "b" (lowest frequency)
    EXPECT_FALSE(cache->Get("b", &val));
    ASSERT_TRUE(cache->Get("a", &val));
    EXPECT_EQ(val, "1");
    ASSERT_TRUE(cache->Get("c", &val));
    EXPECT_EQ(val, "3");
}

TEST(CacheTest, ZeroCapacityAndClear) {
    auto zero = CacheFactory::Create(CachePolicy::kLRU, 0);
    zero->Put("x", "y");
    std::string val;
    EXPECT_FALSE(zero->Get("x", &val));
    EXPECT_EQ(zero->Size(), 0u);

    auto lfu = CacheFactory::Create(CachePolicy::kLFU, 100);
    for (int i = 0; i < 200; ++i) {
        lfu->Put("k" + std::to_string(i), "v" + std::to_string(i));
    }
    EXPECT_EQ(lfu->Size(), 100u);
    lfu->Clear();
    EXPECT_EQ(lfu->Size(), 0u);
}
