#include "flashkv/sstable/sstable_reader.hpp"

#include <algorithm>
#include <fstream>

#include "flashkv/ds/crc32.hpp"
#include "flashkv/ds/skip_list.hpp"

namespace flashkv::sstable {

SSTableReader::SSTableReader(SSTableMeta meta,
                             ds::BloomFilter bloom,
                             std::vector<std::pair<std::string, uint64_t>> sparse_index,
                             uint64_t index_offset)
    : meta_(std::move(meta)),
      bloom_(std::move(bloom)),
      sparse_index_(std::move(sparse_index)),
      index_offset_(index_offset) {}

Result<std::shared_ptr<SSTableReader>> SSTableReader::Open(const SSTableMeta& meta) {
    std::ifstream ifs(meta.path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        return Result<std::shared_ptr<SSTableReader>>::Error(
            Status::IOError("failed to open SSTable: " + meta.path));
    }

    const std::streamsize file_size = ifs.tellg();
    if (file_size < static_cast<std::streamsize>(kFooterSize)) {
        return Result<std::shared_ptr<SSTableReader>>::Error(
            Status::Corruption("SSTable truncated before footer: " + meta.path));
    }

    std::string content(static_cast<std::size_t>(file_size), '\0');
    ifs.seekg(0, std::ios::beg);
    if (!ifs.read(content.data(), file_size)) {
        return Result<std::shared_ptr<SSTableReader>>::Error(
            Status::IOError("failed to read SSTable: " + meta.path));
    }

    const std::size_t footer_offset = content.size() - kFooterSize;
    const char* footer = content.data() + footer_offset;
    const uint64_t index_offset = codec::ReadU64LE(footer);
    const uint64_t bloom_offset = codec::ReadU64LE(footer + 8);
    const uint64_t entry_count = codec::ReadU64LE(footer + 16);
    const uint32_t expected_data_crc = codec::ReadU32LE(footer + 24);
    const uint32_t magic = codec::ReadU32LE(footer + 28);
    const uint32_t expected_footer_crc = codec::ReadU32LE(footer + 32);

    if (magic != kSSTableMagic) {
        return Result<std::shared_ptr<SSTableReader>>::Error(
            Status::Corruption("invalid SSTable magic number: " + meta.path));
    }
    if (ds::CRC32::Compute(footer, kFooterSize - 4) != expected_footer_crc) {
        return Result<std::shared_ptr<SSTableReader>>::Error(
            Status::Corruption("SSTable footer checksum mismatch: " + meta.path));
    }
    if (index_offset > bloom_offset || bloom_offset > footer_offset) {
        return Result<std::shared_ptr<SSTableReader>>::Error(
            Status::Corruption("corrupted SSTable section offsets: " + meta.path));
    }
    if (ds::CRC32::Compute(content.data(), footer_offset) != expected_data_crc) {
        return Result<std::shared_ptr<SSTableReader>>::Error(
            Status::Corruption("SSTable data checksum mismatch: " + meta.path));
    }

    // Parse sparse index
    std::vector<std::pair<std::string, uint64_t>> sparse_index;
    std::size_t pos = static_cast<std::size_t>(index_offset);
    if (pos + 4 > bloom_offset) {
        return Result<std::shared_ptr<SSTableReader>>::Error(
            Status::Corruption("corrupted sparse index header"));
    }
    const uint32_t idx_count = codec::ReadU32LE(content.data() + pos);
    pos += 4;
    sparse_index.reserve(idx_count);
    for (uint32_t i = 0; i < idx_count; ++i) {
        if (pos + 4 > bloom_offset) {
            return Result<std::shared_ptr<SSTableReader>>::Error(
                Status::Corruption("truncated sparse index key length"));
        }
        const uint32_t klen = codec::ReadU32LE(content.data() + pos);
        pos += 4;
        if (pos + klen + 8 > bloom_offset) {
            return Result<std::shared_ptr<SSTableReader>>::Error(
                Status::Corruption("truncated sparse index entry"));
        }
        std::string key(content.data() + pos, klen);
        pos += klen;
        const uint64_t off = codec::ReadU64LE(content.data() + pos);
        pos += 8;
        sparse_index.emplace_back(std::move(key), off);
    }

    // Parse Bloom Filter
    pos = static_cast<std::size_t>(bloom_offset);
    if (pos + 4 > footer_offset) {
        return Result<std::shared_ptr<SSTableReader>>::Error(
            Status::Corruption("corrupted bloom block header"));
    }
    const uint32_t bloom_len = codec::ReadU32LE(content.data() + pos);
    pos += 4;
    if (pos + bloom_len > footer_offset) {
        return Result<std::shared_ptr<SSTableReader>>::Error(
            Status::Corruption("truncated bloom filter block"));
    }
    ds::BloomFilter bloom(1, 0.01);
    if (!ds::BloomFilter::Deserialize(std::string_view(content.data() + pos, bloom_len), &bloom)) {
        return Result<std::shared_ptr<SSTableReader>>::Error(
            Status::Corruption("failed to deserialize bloom filter"));
    }

    SSTableMeta verified_meta = meta;
    verified_meta.entry_count = entry_count;
    verified_meta.file_size_bytes = static_cast<uint64_t>(content.size());

    std::shared_ptr<SSTableReader> reader(
        new SSTableReader(std::move(verified_meta), std::move(bloom),
                          std::move(sparse_index), index_offset));
    return Result<std::shared_ptr<SSTableReader>>::Ok(std::move(reader));
}

bool SSTableReader::MightContain(std::string_view key) const {
    if (!meta_.min_key.empty() && key < meta_.min_key) return false;
    if (!meta_.max_key.empty() && key > meta_.max_key) return false;
    return bloom_.MightContain(key);
}

bool SSTableReader::ReadRecordAt(std::ifstream& ifs,
                                 uint64_t offset,
                                 Entry* out,
                                 uint64_t* next_offset) const {
    if (offset + 17 > index_offset_) return false;
    ifs.seekg(static_cast<std::streamoff>(offset), std::ios::beg);
    char header[17];
    if (!ifs.read(header, 17)) return false;

    const uint64_t seq = codec::ReadU64LE(header);
    const uint8_t tomb = codec::ReadU8(header + 8);
    const uint32_t klen = codec::ReadU32LE(header + 9);
    const uint32_t vlen = codec::ReadU32LE(header + 13);

    const uint64_t total = 17 + static_cast<uint64_t>(klen) + static_cast<uint64_t>(vlen);
    if (offset + total > index_offset_) return false;

    std::string key(klen, '\0');
    std::string val(vlen, '\0');
    if (klen > 0 && !ifs.read(key.data(), klen)) return false;
    if (vlen > 0 && !ifs.read(val.data(), vlen)) return false;

    if (out) {
        out->key = std::move(key);
        out->value = std::move(val);
        out->seq_num = seq;
        out->is_tombstone = (tomb != 0);
    }
    if (next_offset) *next_offset = offset + total;
    return true;
}

bool SSTableReader::Get(std::string_view key, Entry* out, bool* bloom_fp) const {
    if (bloom_fp) *bloom_fp = false;
    if (!MightContain(key)) {
        return false;
    }

    uint64_t start_offset = 0;
    if (!sparse_index_.empty()) {
        // Find the last sparse index entry whose key <= target key.
        auto it = std::upper_bound(
            sparse_index_.begin(), sparse_index_.end(), key,
            [](std::string_view k, const auto& item) { return k < item.first; });
        if (it != sparse_index_.begin()) {
            --it;
            start_offset = it->second;
        }
    }

    std::ifstream ifs(meta_.path, std::ios::binary);
    if (!ifs) return false;

    uint64_t offset = start_offset;
    while (offset < index_offset_) {
        Entry e;
        uint64_t next_offset = 0;
        if (!ReadRecordAt(ifs, offset, &e, &next_offset)) break;
        if (e.key == key) {
            if (out) *out = std::move(e);
            return true;
        }
        if (e.key > key) {
            break;
        }
        offset = next_offset;
    }

    if (bloom_fp) *bloom_fp = true;
    return false;
}

std::vector<Entry> SSTableReader::ReadAll() const {
    std::vector<Entry> entries;
    std::ifstream ifs(meta_.path, std::ios::binary);
    if (!ifs) return entries;

    uint64_t offset = 0;
    while (offset < index_offset_) {
        Entry e;
        uint64_t next_offset = 0;
        if (!ReadRecordAt(ifs, offset, &e, &next_offset)) break;
        entries.push_back(std::move(e));
        offset = next_offset;
    }
    return entries;
}

std::unique_ptr<ISortedIterator> SSTableReader::NewIterator() const {
    return std::make_unique<ds::VectorSortedIterator>(ReadAll());
}

}  // namespace flashkv::sstable
