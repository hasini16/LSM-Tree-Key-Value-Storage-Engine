#pragma once

#include <memory>
#include <queue>
#include <string>
#include <vector>

#include "flashkv/storage_engine.hpp"

namespace flashkv::ds {

// K-way Min-Heap merge iterator across multiple sorted ISortedIterator streams.
// Deduplicates identical keys by keeping the highest seq_num.
// When drop_tombstones is true, deleted keys are suppressed from output.
class MergeIterator final : public ISortedIterator {
public:
    explicit MergeIterator(std::vector<std::unique_ptr<ISortedIterator>> sources,
                           bool drop_tombstones = true)
        : sources_(std::move(sources)), drop_tombstones_(drop_tombstones) {
        for (std::size_t i = 0; i < sources_.size(); ++i) {
            if (sources_[i] && sources_[i]->Valid()) {
                heap_.push(HeapItem{sources_[i]->Current(), i});
            }
        }
        AdvanceToNextUnique();
    }

    bool Valid() const noexcept override { return valid_; }
    const Entry& Current() const override { return current_; }
    void Next() override { AdvanceToNextUnique(); }

private:
    struct HeapItem {
        Entry entry;
        std::size_t source_index;
    };

    // Min-heap comparator: smaller key first; for same key, HIGHER seq_num first.
    struct HeapCompare {
        bool operator()(const HeapItem& a, const HeapItem& b) const noexcept {
            if (a.entry.key != b.entry.key) {
                return a.entry.key > b.entry.key;
            }
            if (a.entry.seq_num != b.entry.seq_num) {
                return a.entry.seq_num < b.entry.seq_num;
            }
            return a.source_index > b.source_index;
        }
    };

    void PopAndRefill() {
        HeapItem top = heap_.top();
        heap_.pop();
        auto& src = sources_[top.source_index];
        src->Next();
        if (src->Valid()) {
            heap_.push(HeapItem{src->Current(), top.source_index});
        }
    }

    void AdvanceToNextUnique() {
        while (!heap_.empty()) {
            Entry best = heap_.top().entry;
            PopAndRefill();

            // Drain all older versions of the exact same key.
            while (!heap_.empty() && heap_.top().entry.key == best.key) {
                PopAndRefill();
            }

            if (drop_tombstones_ && best.is_tombstone) {
                continue;
            }

            current_ = std::move(best);
            valid_ = true;
            return;
        }
        valid_ = false;
    }

    std::vector<std::unique_ptr<ISortedIterator>> sources_;
    std::priority_queue<HeapItem, std::vector<HeapItem>, HeapCompare> heap_;
    bool drop_tombstones_{true};
    Entry current_;
    bool valid_{false};
};

}  // namespace flashkv::ds
