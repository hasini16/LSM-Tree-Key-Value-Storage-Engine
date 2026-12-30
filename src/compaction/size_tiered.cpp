#include "flashkv/compaction/size_tiered.hpp"

#include <algorithm>

namespace flashkv::compaction {

SizeTieredCompaction::SizeTieredCompaction(std::size_t min_threshold)
    : min_threshold_(std::max<std::size_t>(min_threshold, 2)) {}

CompactionPlan SizeTieredCompaction::PickCompaction(
    const std::vector<sstable::SSTableMeta>& tables,
    bool force_compact) const {
    CompactionPlan plan;
    if (tables.empty()) return plan;

    if (force_compact) {
        for (const auto& t : tables) {
            plan.input_table_ids.push_back(t.id);
        }
        plan.output_level = 1;
        plan.drop_tombstones = true;
        return plan;
    }

    if (tables.size() < min_threshold_) return plan;

    std::vector<sstable::SSTableMeta> sorted = tables;
    std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
        return a.file_size_bytes < b.file_size_bytes;
    });

    // Find a contiguous tier of similarly sized SSTables (ratio <= 2x).
    std::size_t start = 0;
    while (start < sorted.size()) {
        std::size_t end = start + 1;
        const uint64_t base = std::max<uint64_t>(sorted[start].file_size_bytes, 1);
        while (end < sorted.size() && sorted[end].file_size_bytes <= base * 2) {
            ++end;
        }
        if (end - start >= min_threshold_) {
            for (std::size_t i = start; i < end; ++i) {
                plan.input_table_ids.push_back(sorted[i].id);
            }
            plan.output_level = 1;
            // Safe to drop tombstones only if all active SSTables are in this compaction.
            plan.drop_tombstones = (plan.input_table_ids.size() == tables.size());
            return plan;
        }
        start = end;
    }

    return plan;
}

}  // namespace flashkv::compaction
