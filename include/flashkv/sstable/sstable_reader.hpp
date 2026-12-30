#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "flashkv/ds/bloom_filter.hpp"
#include "flashkv/sstable/sstable_builder.hpp"
#include "flashkv/storage_engine.hpp"

namespace flashkv::sstable {

// Reads an immutable SSTable: verifies Footer & CRC32 on open, caches Sparse Index
// & Bloom Filter in memory, and uses binary search + sequential scan for lookups.
class SSTableReader {
public:
    static Result<std::shared_ptr<SSTableReader>> Open(const SSTableMeta& meta);

    // Returns true if key exists in this SSTable (including tombstone).
    // Sets *bloom_fp = true if Bloom Filter returned true but key was absent.
    bool Get(std::string_view key, Entry* out, bool* bloom_fp = nullptr) const;
    bool MightContain(std::string_view key) const;
    std::vector<Entry> ReadAll() const;
    std::unique_ptr<ISortedIterator> NewIterator() const;

    const SSTableMeta& Meta() const noexcept { return meta_; }

private:
    SSTableReader(SSTableMeta meta,
                  ds::BloomFilter bloom,
                  std::vector<std::pair<std::string, uint64_t>> sparse_index,
                  uint64_t index_offset);

    bool ReadRecordAt(std::ifstream& ifs, uint64_t offset, Entry* out, uint64_t* next_offset) const;

    SSTableMeta meta_;
    ds::BloomFilter bloom_;
    std::vector<std::pair<std::string, uint64_t>> sparse_index_;
    uint64_t index_offset_{0};
};

}  // namespace flashkv::sstable
