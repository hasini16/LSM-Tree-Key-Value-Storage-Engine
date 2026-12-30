#pragma once

#include <cstddef>

#include "flashkv/compaction/compaction_strategy.hpp"

namespace flashkv::compaction {

// Leveled Compaction: L0 -> L1 -> L2 ... with exponentially growing size budgets.
// Resolves overlapping ranges and drops tombstones when compacting at the bottommost level.
class LeveledCompaction final : public ICompactionStrategy {
public:
    LeveledCompaction(std::size_t l0_threshold = 4,
                      std::size_t base_level_bytes = 2 * 1024 * 1024,
                      std::size_t level_multiplier = 10);

    CompactionPlan PickCompaction(const std::vector<sstable::SSTableMeta>& tables,
                                  bool force_compact = false) const override;

private:
    static bool Overlaps(const sstable::SSTableMeta& a, const sstable::SSTableMeta& b);
    static bool OverlapsRange(const sstable::SSTableMeta& t,
                              const std::string& min_k,
                              const std::string& max_k);
    std::size_t LevelBudget(uint32_t level) const;

    std::size_t l0_threshold_{4};
    std::size_t base_level_bytes_{2 * 1024 * 1024};
    std::size_t level_multiplier_{10};
};

}  // namespace flashkv::compaction
