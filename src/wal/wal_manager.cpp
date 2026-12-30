#include "flashkv/wal/wal_manager.hpp"

#include <algorithm>
#include <fstream>
#include <iomanip>
#include <sstream>

#include <unistd.h>

namespace flashkv::wal {

namespace {

std::filesystem::path MakeWalPath(const std::filesystem::path& dir, uint64_t wal_id) {
    std::ostringstream oss;
    oss << std::setw(6) << std::setfill('0') << wal_id << ".wal";
    return dir / oss.str();
}

bool ParseWalId(const std::filesystem::path& path, uint64_t* out_id) {
    if (path.extension() != ".wal") return false;
    const std::string stem = path.stem().string();
    if (stem.empty()) return false;
    try {
        std::size_t pos = 0;
        const uint64_t id = std::stoull(stem, &pos);
        if (pos != stem.size()) return false;
        *out_id = id;
        return true;
    } catch (...) {
        return false;
    }
}

}  // namespace

WALManager::WALManager(std::filesystem::path data_dir, SyncMode sync_mode)
    : data_dir_(std::move(data_dir)), sync_mode_(sync_mode) {}

WALManager::~WALManager() {
    Close();
}

std::filesystem::path WALManager::SegmentPath(uint64_t wal_id) const {
    return MakeWalPath(data_dir_, wal_id);
}

Status WALManager::Open(uint64_t wal_id) {
    Close();
    std::error_code ec;
    std::filesystem::create_directories(data_dir_, ec);
    if (ec) {
        return Status::IOError("failed to create WAL directory: " + ec.message());
    }
    const auto path = SegmentPath(wal_id);
    file_ = std::fopen(path.c_str(), "ab");
    if (!file_) {
        return Status::IOError("failed to open WAL file: " + path.string());
    }
    current_wal_id_ = wal_id;
    return Status::Ok();
}

Status WALManager::Append(const WALRecord& record) {
    if (!file_) {
        return Status::IOError("WAL file is not open");
    }
    const std::string encoded = record.Encode();
    if (std::fwrite(encoded.data(), 1, encoded.size(), file_) != encoded.size()) {
        return Status::IOError("failed to write WAL record");
    }
    if (sync_mode_ == SyncMode::kSyncAlways) {
        return Sync();
    }
    if (std::fflush(file_) != 0) {
        return Status::IOError("failed to flush WAL buffer");
    }
    return Status::Ok();
}

Status WALManager::Sync() {
    if (!file_) return Status::Ok();
    if (std::fflush(file_) != 0) {
        return Status::IOError("failed to flush WAL stream");
    }
    const int fd = ::fileno(file_);
    if (fd >= 0 && ::fsync(fd) != 0) {
        return Status::IOError("fsync failed on WAL segment");
    }
    return Status::Ok();
}

Status WALManager::Rotate(uint64_t new_wal_id) {
    Status st = Sync();
    if (!st.ok()) return st;
    return Open(new_wal_id);
}

Status WALManager::RemoveSegment(uint64_t wal_id) {
    std::error_code ec;
    std::filesystem::remove(SegmentPath(wal_id), ec);
    if (ec) {
        return Status::IOError("failed to remove WAL segment: " + ec.message());
    }
    return Status::Ok();
}

void WALManager::RemoveSegmentsBefore(uint64_t wal_id) {
    std::error_code ec;
    if (!std::filesystem::exists(data_dir_, ec)) return;
    for (const auto& entry : std::filesystem::directory_iterator(data_dir_, ec)) {
        if (!entry.is_regular_file()) continue;
        uint64_t id = 0;
        if (ParseWalId(entry.path(), &id) && id < wal_id) {
            std::error_code rm_ec;
            std::filesystem::remove(entry.path(), rm_ec);
        }
    }
}

void WALManager::Close() {
    if (file_) {
        std::fflush(file_);
        std::fclose(file_);
        file_ = nullptr;
    }
}

WALManager::RecoveryResult WALManager::Recover(const std::filesystem::path& data_dir) {
    RecoveryResult result;
    result.status = Status::Ok();

    std::error_code ec;
    if (!std::filesystem::exists(data_dir, ec)) {
        return result;
    }

    std::vector<std::pair<uint64_t, std::filesystem::path>> segments;
    for (const auto& entry : std::filesystem::directory_iterator(data_dir, ec)) {
        if (!entry.is_regular_file()) continue;
        uint64_t id = 0;
        if (ParseWalId(entry.path(), &id)) {
            segments.emplace_back(id, entry.path());
        }
    }
    if (ec) {
        result.status = Status::IOError("failed to scan WAL directory: " + ec.message());
        return result;
    }

    std::sort(segments.begin(), segments.end(),
              [](const auto& a, const auto& b) { return a.first < b.first; });

    for (const auto& [wal_id, path] : segments) {
        result.max_wal_id = std::max(result.max_wal_id, wal_id);
        std::ifstream ifs(path, std::ios::binary | std::ios::ate);
        if (!ifs) {
            result.status = Status::IOError("failed to open WAL for recovery: " + path.string());
            return result;
        }
        const std::streamsize file_size = ifs.tellg();
        if (file_size <= 0) continue;

        std::string buffer(static_cast<std::size_t>(file_size), '\0');
        ifs.seekg(0, std::ios::beg);
        if (!ifs.read(buffer.data(), file_size)) {
            result.status = Status::IOError("failed to read WAL file: " + path.string());
            return result;
        }
        ifs.close();

        std::size_t offset = 0;
        while (offset < buffer.size()) {
            WALRecord rec;
            std::size_t consumed = 0;
            const auto decode_st = WALRecord::Decode(buffer, offset, &rec, &consumed);
            if (decode_st != WALRecord::DecodeStatus::kOk) {
                // Cleanly truncate torn or corrupted tail record to simulate crash recovery.
                const std::size_t dropped = buffer.size() - offset;
                result.truncated_bytes += dropped;
                std::error_code trunc_ec;
                std::filesystem::resize_file(path, offset, trunc_ec);
                break;
            }
            result.max_seq_num = std::max(result.max_seq_num, rec.seq_num);
            result.records.push_back(std::move(rec));
            offset += consumed;
        }
    }

    return result;
}

}  // namespace flashkv::wal
