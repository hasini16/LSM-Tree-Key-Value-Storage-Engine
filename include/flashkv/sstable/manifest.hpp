#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

#include "flashkv/sstable/sstable_builder.hpp"
#include "flashkv/types.hpp"

namespace flashkv::sstable {

// Tracks active SSTables per level and the next SSTable/WAL IDs.
// Persisted atomically via write-temp-then-rename.
class Manifest {
public:
    explicit Manifest(std::filesystem::path data_dir);

    Status Load();
    Status Save() const;

    void AddTable(SSTableMeta meta);
    void RemoveTables(const std::vector<uint64_t>& ids);

    const std::vector<SSTableMeta>& Tables() const noexcept { return tables_; }
    uint64_t NextTableId() noexcept { return ++next_table_id_; }
    uint64_t CurrentNextTableId() const noexcept { return next_table_id_; }

private:
    std::filesystem::path ManifestPath() const;

    std::filesystem::path data_dir_;
    uint64_t next_table_id_{0};
    std::vector<SSTableMeta> tables_;
};

}  // namespace flashkv::sstable
