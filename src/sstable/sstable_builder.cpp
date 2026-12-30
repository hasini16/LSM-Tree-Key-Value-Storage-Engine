#include "flashkv/sstable/sstable_builder.hpp"

#include <algorithm>
#include <fstream>

#include "flashkv/ds/bloom_filter.hpp"
#include "flashkv/ds/crc32.hpp"

namespace flashkv::sstable {

SSTableBuilder::SSTableBuilder(std::size_t sparse_index_interval, double bloom_fp_rate)
    : sparse_index_interval_(std::max<std::size_t>(sparse_index_interval, 1)),
      bloom_fp_rate_(bloom_fp_rate) {}

Status SSTableBuilder::Build(const std::filesystem::path& path,
                             uint64_t id,
                             uint32_t level,
                             const std::vector<Entry>& sorted_entries,
                             SSTableMeta* out_meta) const {
    if (sorted_entries.empty()) {
        return Status::InvalidArgument("cannot build SSTable from empty entries");
    }

    std::string content;
    ds::BloomFilter bloom(sorted_entries.size(), bloom_fp_rate_);
    std::vector<std::pair<std::string, uint64_t>> sparse_index;

    uint64_t max_seq = 0;
    std::string prev_key;
    for (std::size_t i = 0; i < sorted_entries.size(); ++i) {
        const auto& e = sorted_entries[i];
        max_seq = std::max(max_seq, e.seq_num);
        bloom.Add(e.key);

        // Only index the first (highest seq_num) occurrence of a key so binary
        // search never lands past the newest version or tombstone.
        if (i % sparse_index_interval_ == 0 && (i == 0 || e.key != prev_key)) {
            sparse_index.emplace_back(e.key, static_cast<uint64_t>(content.size()));
        }
        prev_key = e.key;

        codec::AppendU64LE(content, e.seq_num);
        codec::AppendU8(content, e.is_tombstone ? 1u : 0u);
        codec::AppendU32LE(content, static_cast<uint32_t>(e.key.size()));
        codec::AppendU32LE(content, static_cast<uint32_t>(e.value.size()));
        content.append(e.key);
        content.append(e.value);
    }

    const uint64_t index_offset = static_cast<uint64_t>(content.size());
    codec::AppendU32LE(content, static_cast<uint32_t>(sparse_index.size()));
    for (const auto& [key, offset] : sparse_index) {
        codec::AppendU32LE(content, static_cast<uint32_t>(key.size()));
        content.append(key);
        codec::AppendU64LE(content, offset);
    }

    const uint64_t bloom_offset = static_cast<uint64_t>(content.size());
    const std::string bloom_bytes = bloom.Serialize();
    codec::AppendU32LE(content, static_cast<uint32_t>(bloom_bytes.size()));
    content.append(bloom_bytes);

    const uint32_t data_crc = ds::CRC32::Compute(content);

    std::string footer_body;
    footer_body.reserve(kFooterSize - 4);
    codec::AppendU64LE(footer_body, index_offset);
    codec::AppendU64LE(footer_body, bloom_offset);
    codec::AppendU64LE(footer_body, static_cast<uint64_t>(sorted_entries.size()));
    codec::AppendU32LE(footer_body, data_crc);
    codec::AppendU32LE(footer_body, kSSTableMagic);
    const uint32_t footer_crc = ds::CRC32::Compute(footer_body);

    content.append(footer_body);
    codec::AppendU32LE(content, footer_crc);

    std::error_code ec;
    if (path.has_parent_path()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }

    const auto tmp_path = path.string() + ".tmp";
    {
        std::ofstream ofs(tmp_path, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            return Status::IOError("failed to open temp SSTable: " + tmp_path);
        }
        ofs.write(content.data(), static_cast<std::streamsize>(content.size()));
        ofs.flush();
        if (!ofs) {
            std::filesystem::remove(tmp_path, ec);
            return Status::IOError("failed to write temp SSTable: " + tmp_path);
        }
    }

    std::filesystem::rename(tmp_path, path, ec);
    if (ec) {
        std::error_code rm_ec;
        std::filesystem::remove(tmp_path, rm_ec);
        return Status::IOError("failed to rename SSTable into place: " + ec.message());
    }

    if (out_meta) {
        out_meta->id = id;
        out_meta->level = level;
        out_meta->path = path.string();
        out_meta->min_key = sorted_entries.front().key;
        out_meta->max_key = sorted_entries.back().key;
        out_meta->max_seq_num = max_seq;
        out_meta->file_size_bytes = static_cast<uint64_t>(content.size());
        out_meta->entry_count = static_cast<uint64_t>(sorted_entries.size());
    }
    return Status::Ok();
}

}  // namespace flashkv::sstable
