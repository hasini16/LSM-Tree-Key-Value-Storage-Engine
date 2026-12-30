#pragma once

#include <cstddef>
#include <string>
#include <string_view>

namespace flashkv::cache {

// Strategy Pattern interface for pluggable block/key-value eviction caches.
class IEvictionPolicy {
public:
    virtual ~IEvictionPolicy() = default;

    virtual bool Get(std::string_view key, std::string* value) = 0;
    virtual void Put(std::string_view key, std::string_view value) = 0;
    virtual void Erase(std::string_view key) = 0;
    virtual void Clear() = 0;
    virtual std::size_t Size() const noexcept = 0;
    virtual std::size_t Capacity() const noexcept = 0;
};

}  // namespace flashkv::cache
