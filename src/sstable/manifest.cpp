#include "flashkv/sstable/manifest.hpp"

#include <algorithm>
#include <fstream>
#include <unordered_set>

#include "flashkv/ds/crc32.hpp"

namespace flashkv::sstable {

namespace {
constexpr uint32_t kManifestMagic = 0x4D4E4653u;  // "MNFS"
}

Manifest::Manifest(std::filesystem::path data_dir) : data_dir_(std::move(data_dir)) {}

std::filesystem::path Manifest::ManifestPath() const {
    return data_dir_ / "MANIFEST";
}

Status Manifest::Load() {
    tables_.clear();
    next_table_id_ = 0;

    const auto path = ManifestPath();
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return Status::Ok();
    }

    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        return Status::IOError("failed to open MANIFEST");
    }
    const std::streamsize sz = ifs.tellg();
    if (sz < 8) {
        return Status::Corruption("MANIFEST truncated");
    }

    std::string data(static_cast<std::size_t>(sz), '\0');
    ifs.seekg(0, std::ios::beg);
    if (!ifs.read(data.data(), sz)) {
        return Status::IOError("failed to read MANIFEST");
    }

    const uint32_t expected_crc = codec::ReadU32LE(data.data() + data.size() - 4);
    const uint32_t actual_crc = ds::CRC32::Compute(data.data(), data.size() - 4);
    if (expected_crc != actual_crc) {
        return Status::Corruption("MANIFEST CRC mismatch");
    }

    std::size_t pos = 0;
    const std::size_t end = data.size() - 4;
    if (pos + 16 > end) return Status::Corruption("MANIFEST header truncated");

    const uint32_t magic = codec::ReadU32LE(data.data() + pos);
    pos += 4;
    if (magic != kManifestMagic) return Status::Corruption("invalid MANIFEST magic");

    next_table_id_ = codec::ReadU64LE(data.data() + pos);
    pos += 8;
    const uint32_t count = codec::ReadU32LE(data.data() + pos);
    pos += 4;

    auto read_str = [&](std::string* out) -> bool {
        if (pos + 4 > end) return false;
        const uint32_t len = codec::ReadU32LE(data.data() + pos);
        pos += 4;
        if (pos + len > end) return false;
        out->assign(data.data() + pos, len);
        pos += len;
        return true;
    };

    tables_.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        if (pos + 12 > end) return Status::Corruption("MANIFEST entry truncated");
        SSTableMeta m;
        m.id = codec::ReadU64LE(data.data() + pos);
        pos += 8;
        m.level = codec::ReadU32LE(data.data() + pos);
        pos += 4;
        if (!read_str(&m.path) || !read_str(&m.min_key) || !read_str(&m.max_key)) {
            return Status::Corruption("MANIFEST string truncated");
        }
        if (pos + 24 > end) return Status::Corruption("MANIFEST meta truncated");
        m.max_seq_num = codec::ReadU64LE(data.data() + pos);
        pos += 8;
        m.file_size_bytes = codec::ReadU64LE(data.data() + pos);
        pos += 8;
        m.entry_count = codec::ReadU64LE(data.data() + pos);
        pos += 8;
        tables_.push_back(std::move(m));
    }

    return Status::Ok();
}

Status Manifest::Save() const {
    std::string buf;
    codec::AppendU32LE(buf, kManifestMagic);
    codec::AppendU64LE(buf, next_table_id_);
    codec::AppendU32LE(buf, static_cast<uint32_t>(tables_.size()));

    auto append_str = [&](const std::string& s) {
        codec::AppendU32LE(buf, static_cast<uint32_t>(s.size()));
        buf.append(s);
    };

    for (const auto& m : tables_) {
        codec::AppendU64LE(buf, m.id);
        codec::AppendU32LE(buf, m.level);
        append_str(m.path);
        append_str(m.min_key);
        append_str(m.max_key);
        codec::AppendU64LE(buf, m.max_seq_num);
        codec::AppendU64LE(buf, m.file_size_bytes);
        codec::AppendU64LE(buf, m.entry_count);
    }

    const uint32_t crc = ds::CRC32::Compute(buf);
    codec::AppendU32LE(buf, crc);

    std::error_code ec;
    std::filesystem::create_directories(data_dir_, ec);
    const auto path = ManifestPath();
    const auto tmp = path.string() + ".tmp";
    {
        std::ofstream ofs(tmp, std::ios::binary | std::ios::trunc);
        if (!ofs) return Status::IOError("failed to open temp MANIFEST");
        ofs.write(buf.data(), static_cast<std::streamsize>(buf.size()));
        ofs.flush();
        if (!ofs) return Status::IOError("failed to write temp MANIFEST");
    }

    std::filesystem::rename(tmp, path, ec);
    if (ec) {
        std::error_code rm_ec;
        std::filesystem::remove(tmp, rm_ec);
        return Status::IOError("failed to rename MANIFEST: " + ec.message());
    }
    return Status::Ok();
}

void Manifest::AddTable(SSTableMeta meta) {
    tables_.push_back(std::move(meta));
}

void Manifest::RemoveTables(const std::vector<uint64_t>& ids) {
    std::unordered_set<uint64_t> drop(ids.begin(), ids.end());
    tables_.erase(std::remove_if(tables_.begin(), tables_.end(),
                                 [&](const SSTableMeta& m) { return drop.count(m.id) > 0; }),
                  tables_.end());
}

}  // namespace flashkv::sstable
