#pragma once

#include <cstddef>
#include <memory>

#include "flashkv/cache/eviction_policy.hpp"
#include "flashkv/cache/lfu_cache.hpp"
#include "flashkv/cache/lru_cache.hpp"
#include "flashkv/types.hpp"

namespace flashkv::cache {

// Factory Pattern for instantiating cache eviction strategies.
class CacheFactory {
public:
    static std::unique_ptr<IEvictionPolicy> Create(CachePolicy policy, std::size_t capacity) {
        switch (policy) {
            case CachePolicy::kLFU:
                return std::make_unique<LFUCache>(capacity);
            case CachePolicy::kLRU:
            default:
                return std::make_unique<LRUCache>(capacity);
        }
    }
};

}  // namespace flashkv::cache
