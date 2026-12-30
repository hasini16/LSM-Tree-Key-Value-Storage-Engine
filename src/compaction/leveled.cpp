#include "flashkv/compaction/leveled.hpp"

#include <algorithm>
#include <map>
#include <string>

namespace flashkv::compaction {

LeveledCompaction::LeveledCompaction(std::size_t l0_threshold,
                                     std::size_t base_level_bytes,
                                     std::size_t level_multiplier)
    : l0_threshold_(std::max<std::size_t>(l0_threshold, 2)),
      base_level_bytes_(std::max<std::size_t>(base_level_bytes, 1024)),
      level_multiplier_(std::max<std::size_t>(level_multiplier, 2)) {}

bool LeveledCompaction::Overlaps(const sstable::SSTableMeta& a,
                                 const sstable::SSTableMeta& b) {
    return OverlapsRange(a, b.min_key, b.max_key);
}

bool LeveledCompaction::OverlapsRange(const sstable::SSTableMeta& t,
                                      const std::string& min_k,
                                      const std::string& max_k) {
    return !(t.max_key < min_k || t.min_key > max_k);
}

std::size_t LeveledCompaction::LevelBudget(uint32_t level) const {
    std::size_t budget = base_level_bytes_;
    for (uint32_t i = 1; i < level; ++i) {
        budget *= level_multiplier_;
    }
    return budget;
}

CompactionPlan LeveledCompaction::PickCompaction(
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

    std::map<uint32_t, std::vector<sstable::SSTableMeta>> levels;
    uint32_t max_level = 0;
    for (const auto& t : tables) {
        levels[t.level].push_back(t);
        max_level = std::max(max_level, t.level);
    }

    auto has_deeper_overlap = [&](uint32_t target_level,
                                  const std::string& min_k,
                                  const std::string& max_k) -> bool {
        for (const auto& t : tables) {
            if (t.level > target_level && OverlapsRange(t, min_k, max_k)) {
                return true;
            }
        }
        return false;
    };

    // Priority 1: L0 count >= threshold -> compact L0 + overlapping L1
    auto l0_it = levels.find(0);
    if (l0_it != levels.end() && l0_it->second.size() >= l0_threshold_) {
        std::string min_k = l0_it->second.front().min_key;
        std::string max_k = l0_it->second.front().max_key;
        for (const auto& t : l0_it->second) {
            plan.input_table_ids.push_back(t.id);
            min_k = std::min(min_k, t.min_key);
            max_k = std::max(max_k, t.max_key);
        }
        auto l1_it = levels.find(1);
        if (l1_it != levels.end()) {
            for (const auto& t : l1_it->second) {
                if (OverlapsRange(t, min_k, max_k)) {
                    plan.input_table_ids.push_back(t.id);
                    min_k = std::min(min_k, t.min_key);
                    max_k = std::max(max_k, t.max_key);
                }
            }
        }
        plan.output_level = 1;
        plan.drop_tombstones = !has_deeper_overlap(1, min_k, max_k);
        return plan;
    }

    // Priority 2: Level >= 1 exceeding size budget -> compact largest table into L+1
    for (uint32_t lvl = 1; lvl <= max_level; ++lvl) {
        auto it = levels.find(lvl);
        if (it == levels.end()) continue;
        std::size_t total_bytes = 0;
        const sstable::SSTableMeta* candidate = nullptr;
        for (const auto& t : it->second) {
            total_bytes += static_cast<std::size_t>(t.file_size_bytes);
            if (!candidate || t.file_size_bytes > candidate->file_size_bytes) {
                candidate = &t;
            }
        }
        if (total_bytes > LevelBudget(lvl) && candidate) {
            std::string min_k = candidate->min_key;
            std::string max_k = candidate->max_key;
            plan.input_table_ids.push_back(candidate->id);

            auto next_it = levels.find(lvl + 1);
            if (next_it != levels.end()) {
                for (const auto& t : next_it->second) {
                    if (OverlapsRange(t, min_k, max_k)) {
                        plan.input_table_ids.push_back(t.id);
                        min_k = std::min(min_k, t.min_key);
                        max_k = std::max(max_k, t.max_key);
                    }
                }
            }
            plan.output_level = lvl + 1;
            plan.drop_tombstones = !has_deeper_overlap(lvl + 1, min_k, max_k);
            return plan;
        }
    }

    return plan;
}

}  // namespace flashkv::compaction
