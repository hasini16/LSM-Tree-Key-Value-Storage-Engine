#pragma once

#include <cstdint>
#include <vector>

#include "flashkv/sstable/sstable_builder.hpp"

namespace flashkv::compaction {

struct CompactionPlan {
    std::vector<uint64_t> input_table_ids;
    uint32_t output_level{1};
    bool drop_tombstones{false};

    bool empty() const noexcept { return input_table_ids.size() < 2 && !drop_tombstones; }
    bool valid() const noexcept { return !input_table_ids.empty(); }
};

// Strategy Pattern interface for LSM-Tree compaction algorithms.
class ICompactionStrategy {
public:
    virtual ~ICompactionStrategy() = default;

    // Selects a set of SSTables to compact, or an empty plan if none needed.
    virtual CompactionPlan PickCompaction(const std::vector<sstable::SSTableMeta>& tables,
                                          bool force_compact = false) const = 0;
};

}  // namespace flashkv::compaction
