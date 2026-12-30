#pragma once

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

#include "flashkv/types.hpp"
#include "flashkv/wal/wal_record.hpp"

namespace flashkv::wal {

// Manages Write-Ahead Log files: append, fsync, rotation, and crash recovery.
class WALManager {
public:
    WALManager(std::filesystem::path data_dir, SyncMode sync_mode);
    ~WALManager();

    WALManager(const WALManager&) = delete;
    WALManager& operator=(const WALManager&) = delete;

    // Opens a fresh WAL segment with the given id.
    Status Open(uint64_t wal_id);
    Status Append(const WALRecord& record);
    Status Sync();
    Status Rotate(uint64_t new_wal_id);
    Status RemoveSegment(uint64_t wal_id);
    void RemoveSegmentsBefore(uint64_t wal_id);
    void Close();

    uint64_t CurrentWalId() const noexcept { return current_wal_id_; }
    std::filesystem::path SegmentPath(uint64_t wal_id) const;

    // Replays all surviving *.wal segments in ascending ID order.
    // On torn/corrupted tail record, truncates cleanly to the last valid offset.
    struct RecoveryResult {
        Status status;
        std::vector<WALRecord> records;
        uint64_t max_seq_num{0};
        uint64_t max_wal_id{0};
        std::size_t truncated_bytes{0};
    };

    static RecoveryResult Recover(const std::filesystem::path& data_dir);

private:
    std::filesystem::path data_dir_;
    SyncMode sync_mode_{SyncMode::kBuffered};
    uint64_t current_wal_id_{0};
    FILE* file_{nullptr};
};

}  // namespace flashkv::wal
