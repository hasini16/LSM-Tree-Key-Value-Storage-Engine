#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <string_view>
#include <vector>

#include "flashkv/storage_engine.hpp"

namespace flashkv::ds {

// From-scratch probabilistic SkipList ordered by (key ASC, seq_num DESC).
// Owns all nodes via std::unique_ptr pool (zero raw owning new/delete).
template <typename Comparator = std::less<std::string_view>>
class SkipList final : public IMemTable {
private:
    struct Node {
        Entry entry;
        std::vector<Node*> forward;

        Node(Entry e, int level) : entry(std::move(e)), forward(level, nullptr) {}
    };

public:
    class Iterator final : public ISortedIterator {
    public:
        explicit Iterator(const Node* start) : curr_(start) {}

        bool Valid() const noexcept override { return curr_ != nullptr; }
        const Entry& Current() const override { return curr_->entry; }
        void Next() override {
            if (curr_) curr_ = curr_->forward[0];
        }

    private:
        const Node* curr_{nullptr};
    };

    explicit SkipList(int max_level = 16,
                      double probability = 0.5,
                      Comparator comp = Comparator{})
        : max_level_(std::max(max_level, 2)),
          probability_(std::clamp(probability, 0.1, 0.9)),
          comp_(std::move(comp)),
          rng_(0xC0FFEE123456789ULL),
          dist_(0.0, 1.0) {
        auto head = std::make_unique<Node>(Entry{}, max_level_);
        head_ = head.get();
        owned_nodes_.push_back(std::move(head));
    }

    SkipList(const SkipList&) = delete;
    SkipList& operator=(const SkipList&) = delete;
    SkipList(SkipList&&) = default;
    SkipList& operator=(SkipList&&) = default;

    void Insert(std::string_view key,
                std::string_view value,
                uint64_t seq_num,
                bool is_tombstone) override {
        Entry incoming{std::string(key), std::string(value), seq_num, is_tombstone};
        std::vector<Node*> update(max_level_, nullptr);
        Node* curr = head_;

        for (int i = current_level_ - 1; i >= 0; --i) {
            while (curr->forward[i] && ComesBefore(curr->forward[i]->entry, incoming)) {
                curr = curr->forward[i];
            }
            update[i] = curr;
        }

        curr = curr->forward[0];
        if (curr && !comp_(curr->entry.key, key) && !comp_(key, curr->entry.key) &&
            curr->entry.seq_num == seq_num) {
            // Replace identical (key, seq_num) in place
            memory_usage_ = memory_usage_ - curr->entry.value.size() + value.size();
            curr->entry.value = std::move(incoming.value);
            curr->entry.is_tombstone = is_tombstone;
            return;
        }

        const int lvl = RandomLevel();
        if (lvl > current_level_) {
            for (int i = current_level_; i < lvl; ++i) {
                update[i] = head_;
            }
            current_level_ = lvl;
        }

        const std::size_t node_bytes =
            sizeof(Node) + sizeof(Node*) * lvl + incoming.key.size() + incoming.value.size();
        auto node_owner = std::make_unique<Node>(std::move(incoming), lvl);
        Node* node = node_owner.get();
        owned_nodes_.push_back(std::move(node_owner));

        for (int i = 0; i < lvl; ++i) {
            node->forward[i] = update[i]->forward[i];
            update[i]->forward[i] = node;
        }

        ++size_;
        memory_usage_ += node_bytes;
    }

    // Returns the newest version (highest seq_num) for `key`, including tombstones.
    bool Get(std::string_view key, Entry* out) const override {
        const Node* curr = SeekGreaterOrEqual(key);
        if (!curr || comp_(curr->entry.key, key) || comp_(key, curr->entry.key)) {
            return false;
        }
        if (out) *out = curr->entry;
        return true;
    }

    // Alias matching common SkipList API naming.
    bool Find(std::string_view key, Entry* out) const { return Get(key, out); }

    std::vector<Entry> RangeScan(std::string_view start_key, std::string_view end_key) const {
        std::vector<Entry> result;
        const Node* curr = start_key.empty() ? head_->forward[0] : SeekGreaterOrEqual(start_key);
        while (curr) {
            if (!end_key.empty() && comp_(end_key, curr->entry.key)) {
                break;
            }
            result.push_back(curr->entry);
            curr = curr->forward[0];
        }
        return result;
    }

    std::vector<Entry> AllEntries() const override {
        std::vector<Entry> result;
        result.reserve(size_);
        for (const Node* curr = head_->forward[0]; curr; curr = curr->forward[0]) {
            result.push_back(curr->entry);
        }
        return result;
    }

    std::unique_ptr<ISortedIterator> NewIterator() const {
        return std::make_unique<Iterator>(head_->forward[0]);
    }

    std::size_t ApproximateMemoryUsage() const noexcept override { return memory_usage_; }
    std::size_t Size() const noexcept override { return size_; }
    bool Empty() const noexcept override { return size_ == 0; }

private:
    bool ComesBefore(const Entry& a, const Entry& b) const {
        if (comp_(a.key, b.key)) return true;
        if (comp_(b.key, a.key)) return false;
        return a.seq_num > b.seq_num;  // newest version first
    }

    const Node* SeekGreaterOrEqual(std::string_view key) const {
        const Node* curr = head_;
        for (int i = current_level_ - 1; i >= 0; --i) {
            while (curr->forward[i] && comp_(curr->forward[i]->entry.key, key)) {
                curr = curr->forward[i];
            }
        }
        return curr->forward[0];
    }

    int RandomLevel() {
        int lvl = 1;
        while (lvl < max_level_ && dist_(rng_) < probability_) {
            ++lvl;
        }
        return lvl;
    }

    int max_level_;
    double probability_;
    int current_level_{1};
    Comparator comp_;
    std::mt19937_64 rng_;
    std::uniform_real_distribution<double> dist_;
    std::vector<std::unique_ptr<Node>> owned_nodes_;
    Node* head_{nullptr};
    std::size_t size_{0};
    std::size_t memory_usage_{0};
};

// Convenience in-memory vector-backed sorted iterator for snapshots & tests.
class VectorSortedIterator final : public ISortedIterator {
public:
    explicit VectorSortedIterator(std::vector<Entry> entries)
        : entries_(std::move(entries)), index_(0) {}

    bool Valid() const noexcept override { return index_ < entries_.size(); }
    const Entry& Current() const override { return entries_[index_]; }
    void Next() override {
        if (index_ < entries_.size()) ++index_;
    }

private:
    std::vector<Entry> entries_;
    std::size_t index_{0};
};

}  // namespace flashkv::ds
