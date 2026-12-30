#pragma once

#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>

#include "flashkv/cache/eviction_policy.hpp"

namespace flashkv::cache {

// O(1) LFU cache using frequency buckets + custom doubly linked lists.
// Ties within the same frequency bucket are evicted in LRU order.
class LFUCache final : public IEvictionPolicy {
private:
    struct Node {
        std::string key;
        std::string value;
        std::size_t freq{1};
        Node* prev{nullptr};
        Node* next{nullptr};
    };

    struct Bucket {
        Node* head{nullptr};
        Node* tail{nullptr};

        bool Empty() const noexcept { return head == nullptr; }

        void PushFront(Node* node) noexcept {
            node->prev = nullptr;
            node->next = head;
            if (head) {
                head->prev = node;
            } else {
                tail = node;
            }
            head = node;
        }

        void Unlink(Node* node) noexcept {
            if (node->prev) {
                node->prev->next = node->next;
            } else {
                head = node->next;
            }
            if (node->next) {
                node->next->prev = node->prev;
            } else {
                tail = node->prev;
            }
            node->prev = nullptr;
            node->next = nullptr;
        }
    };

public:
    explicit LFUCache(std::size_t capacity) : capacity_(capacity) {}

    bool Get(std::string_view key, std::string* value) override {
        std::lock_guard<std::mutex> lock(mu_);
        if (capacity_ == 0) return false;
        auto it = map_.find(std::string(key));
        if (it == map_.end()) return false;
        Touch(it->second.get());
        if (value) *value = it->second->value;
        return true;
    }

    void Put(std::string_view key, std::string_view value) override {
        std::lock_guard<std::mutex> lock(mu_);
        if (capacity_ == 0) return;

        std::string k(key);
        auto it = map_.find(k);
        if (it != map_.end()) {
            it->second->value = std::string(value);
            Touch(it->second.get());
            return;
        }

        if (map_.size() >= capacity_) {
            EvictMin();
        }

        auto node = std::make_unique<Node>();
        node->key = k;
        node->value = std::string(value);
        node->freq = 1;
        buckets_[1].PushFront(node.get());
        min_freq_ = 1;
        map_.emplace(std::move(k), std::move(node));
    }

    void Erase(std::string_view key) override {
        std::lock_guard<std::mutex> lock(mu_);
        auto it = map_.find(std::string(key));
        if (it == map_.end()) return;
        Node* node = it->second.get();
        auto bit = buckets_.find(node->freq);
        if (bit != buckets_.end()) {
            bit->second.Unlink(node);
            if (bit->second.Empty()) {
                buckets_.erase(bit);
            }
        }
        map_.erase(it);
    }

    void Clear() override {
        std::lock_guard<std::mutex> lock(mu_);
        map_.clear();
        buckets_.clear();
        min_freq_ = 0;
    }

    std::size_t Size() const noexcept override {
        std::lock_guard<std::mutex> lock(mu_);
        return map_.size();
    }

    std::size_t Capacity() const noexcept override { return capacity_; }

private:
    void Touch(Node* node) {
        const std::size_t old_freq = node->freq;
        auto bit = buckets_.find(old_freq);
        if (bit != buckets_.end()) {
            bit->second.Unlink(node);
            if (bit->second.Empty()) {
                buckets_.erase(bit);
                if (min_freq_ == old_freq) {
                    min_freq_ = old_freq + 1;
                }
            }
        }
        node->freq = old_freq + 1;
        buckets_[node->freq].PushFront(node);
    }

    void EvictMin() {
        auto bit = buckets_.find(min_freq_);
        if (bit == buckets_.end() || bit->second.Empty()) {
            return;
        }
        Node* victim = bit->second.tail;
        bit->second.Unlink(victim);
        if (bit->second.Empty()) {
            buckets_.erase(bit);
        }
        map_.erase(victim->key);
    }

    std::size_t capacity_{0};
    std::size_t min_freq_{0};
    mutable std::mutex mu_;
    std::unordered_map<std::string, std::unique_ptr<Node>> map_;
    std::unordered_map<std::size_t, Bucket> buckets_;
};

}  // namespace flashkv::cache
