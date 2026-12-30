#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace flashkv {

enum class StatusCode : uint8_t {
    kOk = 0,
    kNotFound,
    kCorruption,
    kIOError,
    kInvalidArgument,
    kAlreadyClosed
};

struct Status {
    StatusCode code{StatusCode::kOk};
    std::string message;

    static Status Ok() { return {}; }
    static Status NotFound(std::string msg = "key not found") {
        return {StatusCode::kNotFound, std::move(msg)};
    }
    static Status Corruption(std::string msg) {
        return {StatusCode::kCorruption, std::move(msg)};
    }
    static Status IOError(std::string msg) {
        return {StatusCode::kIOError, std::move(msg)};
    }
    static Status InvalidArgument(std::string msg) {
        return {StatusCode::kInvalidArgument, std::move(msg)};
    }
    static Status AlreadyClosed(std::string msg = "database is closed") {
        return {StatusCode::kAlreadyClosed, std::move(msg)};
    }

    bool ok() const noexcept { return code == StatusCode::kOk; }
    bool is_not_found() const noexcept { return code == StatusCode::kNotFound; }
    explicit operator bool() const noexcept { return ok(); }

    std::string ToString() const {
        if (ok()) return "OK";
        return message.empty() ? "ERROR" : message;
    }
};

template <typename T>
struct Result {
    Status status;
    T value{};

    static Result<T> Ok(T val) { return {Status::Ok(), std::move(val)}; }
    static Result<T> Error(Status st) { return {std::move(st), T{}}; }

    bool ok() const noexcept { return status.ok(); }
    explicit operator bool() const noexcept { return ok(); }
};

struct KeyValue {
    std::string key;
    std::string value;
    bool operator==(const KeyValue&) const = default;
};

struct VersionedKey {
    std::string key;
    uint64_t seq_num{0};
    bool is_tombstone{false};
};

struct Entry {
    std::string key;
    std::string value;
    uint64_t seq_num{0};
    bool is_tombstone{false};
};

enum class SyncMode : uint8_t {
    kSyncAlways = 0,
    kBuffered = 1
};

enum class CachePolicy : uint8_t {
    kLRU = 0,
    kLFU = 1
};

enum class CompactionPolicy : uint8_t {
    kSizeTiered = 0,
    kLeveled = 1
};

struct EngineOptions {
    std::string data_dir{"./flashkv_data"};
    std::size_t memtable_size_bytes{1024 * 1024};      // 1 MiB default
    std::size_t sparse_index_interval{16};             // every 16th key
    double bloom_false_positive_rate{0.01};            // 1% FP target
    std::size_t cache_capacity{4096};                  // max cached entries
    CachePolicy cache_policy{CachePolicy::kLRU};
    CompactionPolicy compaction_policy{CompactionPolicy::kLeveled};
    SyncMode sync_mode{SyncMode::kBuffered};
    std::size_t l0_compaction_threshold{4};
    std::size_t size_tiered_threshold{4};
    std::size_t leveled_base_bytes{2 * 1024 * 1024};   // L1 budget: 2 MiB
    std::size_t leveled_multiplier{10};
    bool enable_background_compaction{true};

    // Fluent Builder helpers
    EngineOptions& SetDataDir(std::string dir) { data_dir = std::move(dir); return *this; }
    EngineOptions& SetMemTableSize(std::size_t bytes) { memtable_size_bytes = bytes; return *this; }
    EngineOptions& SetSparseIndexInterval(std::size_t n) { sparse_index_interval = n; return *this; }
    EngineOptions& SetBloomFPRate(double fp) { bloom_false_positive_rate = fp; return *this; }
    EngineOptions& SetCacheCapacity(std::size_t cap) { cache_capacity = cap; return *this; }
    EngineOptions& SetCachePolicy(CachePolicy p) { cache_policy = p; return *this; }
    EngineOptions& SetCompactionPolicy(CompactionPolicy p) { compaction_policy = p; return *this; }
    EngineOptions& SetSyncMode(SyncMode m) { sync_mode = m; return *this; }
    EngineOptions& SetL0Threshold(std::size_t t) { l0_compaction_threshold = t; return *this; }
    EngineOptions& SetSizeTieredThreshold(std::size_t t) { size_tiered_threshold = t; return *this; }
    EngineOptions& SetLeveledBaseBytes(std::size_t b) { leveled_base_bytes = b; return *this; }
    EngineOptions& SetBackgroundCompaction(bool on) { enable_background_compaction = on; return *this; }
};

struct EngineStats {
    uint64_t puts{0};
    uint64_t deletes{0};
    uint64_t gets{0};
    uint64_t scans{0};
    uint64_t cache_hits{0};
    uint64_t cache_misses{0};
    uint64_t bloom_rejections{0};
    uint64_t bloom_false_positives{0};
    uint64_t flushes{0};
    uint64_t compactions{0};
    uint64_t bytes_written_user{0};
    uint64_t bytes_written_disk{0};
    std::size_t sstable_count{0};
    std::size_t memtable_bytes{0};
    std::size_t memtable_entries{0};

    double CacheHitRate() const noexcept {
        uint64_t total = cache_hits + cache_misses;
        return total == 0 ? 0.0 : static_cast<double>(cache_hits) / static_cast<double>(total);
    }

    double WriteAmplification() const noexcept {
        return bytes_written_user == 0
                   ? 0.0
                   : static_cast<double>(bytes_written_disk) / static_cast<double>(bytes_written_user);
    }
};

// Little-endian fixed-width encoding helpers (zero struct padding on disk)
namespace codec {

inline void AppendU8(std::string& dst, uint8_t v) {
    dst.push_back(static_cast<char>(v));
}

inline void AppendU32LE(std::string& dst, uint32_t v) {
    for (int i = 0; i < 4; ++i) {
        dst.push_back(static_cast<char>((v >> (i * 8)) & 0xFFu));
    }
}

inline void AppendU64LE(std::string& dst, uint64_t v) {
    for (int i = 0; i < 8; ++i) {
        dst.push_back(static_cast<char>((v >> (i * 8)) & 0xFFu));
    }
}

inline uint8_t ReadU8(const char* src) noexcept {
    return static_cast<uint8_t>(static_cast<unsigned char>(src[0]));
}

inline uint32_t ReadU32LE(const char* src) noexcept {
    uint32_t v = 0;
    for (int i = 0; i < 4; ++i) {
        v |= static_cast<uint32_t>(static_cast<unsigned char>(src[i])) << (i * 8);
    }
    return v;
}

inline uint64_t ReadU64LE(const char* src) noexcept {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) {
        v |= static_cast<uint64_t>(static_cast<unsigned char>(src[i])) << (i * 8);
    }
    return v;
}

}  // namespace codec

}  // namespace flashkv
