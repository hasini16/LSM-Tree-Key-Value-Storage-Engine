#pragma once

#include <cstddef>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>

#include "flashkv/cache/eviction_policy.hpp"

namespace flashkv::cache {

// O(1) LRU cache using a custom doubly linked list + hash map.
// All nodes are owned via unique_ptr in the map; list links are non-owning.
class LRUCache final : public IEvictionPolicy {
private:
    struct Node {
        std::string key;
        std::string value;
        Node* prev{nullptr};
        Node* next{nullptr};
    };

public:
    explicit LRUCache(std::size_t capacity) : capacity_(capacity) {}

    bool Get(std::string_view key, std::string* value) override {
        std::lock_guard<std::mutex> lock(mu_);
        if (capacity_ == 0) return false;
        auto it = map_.find(std::string(key));
        if (it == map_.end()) return false;
        MoveToFront(it->second.get());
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
            MoveToFront(it->second.get());
            return;
        }

        if (map_.size() >= capacity_) {
            EvictBack();
        }

        auto node = std::make_unique<Node>();
        node->key = k;
        node->value = std::string(value);
        Node* raw = node.get();
        PushFront(raw);
        map_.emplace(std::move(k), std::move(node));
    }

    void Erase(std::string_view key) override {
        std::lock_guard<std::mutex> lock(mu_);
        auto it = map_.find(std::string(key));
        if (it == map_.end()) return;
        Unlink(it->second.get());
        map_.erase(it);
    }

    void Clear() override {
        std::lock_guard<std::mutex> lock(mu_);
        map_.clear();
        head_ = nullptr;
        tail_ = nullptr;
    }

    std::size_t Size() const noexcept override {
        std::lock_guard<std::mutex> lock(mu_);
        return map_.size();
    }

    std::size_t Capacity() const noexcept override { return capacity_; }

private:
    void PushFront(Node* node) noexcept {
        node->prev = nullptr;
        node->next = head_;
        if (head_) {
            head_->prev = node;
        } else {
            tail_ = node;
        }
        head_ = node;
    }

    void Unlink(Node* node) noexcept {
        if (node->prev) {
            node->prev->next = node->next;
        } else {
            head_ = node->next;
        }
        if (node->next) {
            node->next->prev = node->prev;
        } else {
            tail_ = node->prev;
        }
        node->prev = nullptr;
        node->next = nullptr;
    }

    void MoveToFront(Node* node) noexcept {
        if (node == head_) return;
        Unlink(node);
        PushFront(node);
    }

    void EvictBack() {
        if (!tail_) return;
        Node* victim = tail_;
        Unlink(victim);
        map_.erase(victim->key);
    }

    std::size_t capacity_{0};
    mutable std::mutex mu_;
    std::unordered_map<std::string, std::unique_ptr<Node>> map_;
    Node* head_{nullptr};
    Node* tail_{nullptr};
};

}  // namespace flashkv::cache
