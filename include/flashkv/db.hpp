#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "flashkv/cache/eviction_policy.hpp"
#include "flashkv/compaction/compaction_strategy.hpp"
#include "flashkv/ds/skip_list.hpp"
#include "flashkv/sstable/manifest.hpp"
#include "flashkv/sstable/sstable_builder.hpp"
#include "flashkv/sstable/sstable_reader.hpp"
#include "flashkv/storage_engine.hpp"
#include "flashkv/wal/wal_manager.hpp"

namespace flashkv {

// Production-grade Embedded LSM-Tree Key-Value Storage Engine facade.
class FlashKVDB final : public IStorageEngine {
public:
    ~FlashKVDB() override;

    FlashKVDB(const FlashKVDB&) = delete;
    FlashKVDB& operator=(const FlashKVDB&) = delete;

    // Factory method to open or recover a FlashKV database.
    static Result<std::unique_ptr<FlashKVDB>> Open(EngineOptions options);

    Status Put(std::string_view key, std::string_view value) override;
    Status Delete(std::string_view key) override;
    Result<std::string> Get(std::string_view key) override;
    std::vector<KeyValue> Scan(std::string_view start_key,
                               std::string_view end_key,
                               std::size_t limit) override;
    Status Flush() override;
    Status Compact() override;
    EngineStats Stats() const override;

    Status Close();

private:
    explicit FlashKVDB(EngineOptions options);

    Status Init();
    Status WriteInternal(std::string_view key, std::string_view value, bool is_tombstone);
    Status FlushLocked();
    Status RunCompaction(bool force_compact);
    void BackgroundCompactionLoop(std::stop_token stop_token);
    std::filesystem::path SSTablePath(uint64_t id) const;
    void SortReadersLocked();

    EngineOptions options_;
    std::filesystem::path data_dir_;

    mutable std::shared_mutex rw_mu_;
    std::mutex compaction_mu_;
    std::condition_variable_any compaction_cv_;
    bool compaction_requested_{false};
    bool closed_{false};

    std::atomic<uint64_t> seq_num_{0};
    uint64_t current_wal_id_{0};

    std::unique_ptr<ds::SkipList<>> memtable_;
    std::unique_ptr<ds::SkipList<>> imm_memtable_;
    std::unique_ptr<cache::IEvictionPolicy> cache_;
    std::unique_ptr<compaction::ICompactionStrategy> compaction_strategy_;
    std::unique_ptr<wal::WALManager> wal_;
    sstable::Manifest manifest_;
    sstable::SSTableBuilder sstable_builder_;
    std::vector<std::shared_ptr<sstable::SSTableReader>> readers_;

    // Thread-safe counters
    std::atomic<uint64_t> puts_{0};
    std::atomic<uint64_t> deletes_{0};
    std::atomic<uint64_t> gets_{0};
    std::atomic<uint64_t> scans_{0};
    std::atomic<uint64_t> cache_hits_{0};
    std::atomic<uint64_t> cache_misses_{0};
    std::atomic<uint64_t> bloom_rejections_{0};
    std::atomic<uint64_t> bloom_false_positives_{0};
    std::atomic<uint64_t> flushes_{0};
    std::atomic<uint64_t> compactions_{0};
    std::atomic<uint64_t> bytes_written_user_{0};
    std::atomic<uint64_t> bytes_written_disk_{0};

    std::jthread compaction_thread_;
};

}  // namespace flashkv
