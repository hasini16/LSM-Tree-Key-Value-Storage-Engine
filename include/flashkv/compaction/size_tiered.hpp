#pragma once

#include <cstddef>

#include "flashkv/compaction/compaction_strategy.hpp"

namespace flashkv::compaction {

// Size-Tiered Compaction: merges SSTables of similar size when bucket count >= threshold.
class SizeTieredCompaction final : public ICompactionStrategy {
public:
    explicit SizeTieredCompaction(std::size_t min_threshold = 4);

    CompactionPlan PickCompaction(const std::vector<sstable::SSTableMeta>& tables,
                                  bool force_compact = false) const override;

private:
    std::size_t min_threshold_{4};
};

}  // namespace flashkv::compaction
