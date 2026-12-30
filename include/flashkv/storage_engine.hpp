#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

#include "flashkv/types.hpp"

namespace flashkv {

// Public abstract interface for FlashKV storage engines (DIP / Strategy friendly).
class IStorageEngine {
public:
    virtual ~IStorageEngine() = default;

    virtual Status Put(std::string_view key, std::string_view value) = 0;
    virtual Status Delete(std::string_view key) = 0;
    virtual Result<std::string> Get(std::string_view key) = 0;
    virtual std::vector<KeyValue> Scan(std::string_view start_key,
                                       std::string_view end_key,
                                       std::size_t limit) = 0;
    virtual Status Flush() = 0;
    virtual Status Compact() = 0;
    virtual EngineStats Stats() const = 0;
};

// Abstract MemTable interface so different ordered structures can be swapped.
class IMemTable {
public:
    virtual ~IMemTable() = default;

    virtual void Insert(std::string_view key,
                        std::string_view value,
                        uint64_t seq_num,
                        bool is_tombstone) = 0;
    virtual bool Get(std::string_view key, Entry* out) const = 0;
    virtual std::vector<Entry> AllEntries() const = 0;
    virtual std::size_t ApproximateMemoryUsage() const noexcept = 0;
    virtual std::size_t Size() const noexcept = 0;
    virtual bool Empty() const noexcept = 0;
};

// Abstract probabilistic filter interface (e.g., BloomFilter).
class IFilter {
public:
    virtual ~IFilter() = default;

    virtual void Add(std::string_view key) = 0;
    virtual bool MightContain(std::string_view key) const = 0;
    virtual std::string Serialize() const = 0;
};

// Uniform sorted iterator interface (Iterator Pattern).
class ISortedIterator {
public:
    virtual ~ISortedIterator() = default;

    virtual bool Valid() const noexcept = 0;
    virtual const Entry& Current() const = 0;
    virtual void Next() = 0;
};

}  // namespace flashkv
