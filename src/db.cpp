#include "flashkv/db.hpp"

#include <algorithm>
#include <iomanip>
#include <sstream>
#include <unordered_set>

#include "flashkv/cache/cache_factory.hpp"
#include "flashkv/compaction/leveled.hpp"
#include "flashkv/compaction/size_tiered.hpp"
#include "flashkv/ds/merge_iterator.hpp"

namespace flashkv {

FlashKVDB::FlashKVDB(EngineOptions options)
    : options_(std::move(options)),
      data_dir_(options_.data_dir),
      memtable_(std::make_unique<ds::SkipList<>>()),
      cache_(cache::CacheFactory::Create(options_.cache_policy, options_.cache_capacity)),
      wal_(std::make_unique<wal::WALManager>(data_dir_, options_.sync_mode)),
      manifest_(data_dir_),
      sstable_builder_(options_.sparse_index_interval, options_.bloom_false_positive_rate) {
    if (options_.compaction_policy == CompactionPolicy::kSizeTiered) {
        compaction_strategy_ =
            std::make_unique<compaction::SizeTieredCompaction>(options_.size_tiered_threshold);
    } else {
        compaction_strategy_ = std::make_unique<compaction::LeveledCompaction>(
            options_.l0_compaction_threshold,
            options_.leveled_base_bytes,
            options_.leveled_multiplier);
    }
}

FlashKVDB::~FlashKVDB() {
    Close();
}

Result<std::unique_ptr<FlashKVDB>> FlashKVDB::Open(EngineOptions options) {
    std::unique_ptr<FlashKVDB> db(new FlashKVDB(std::move(options)));
    Status st = db->Init();
    if (!st.ok()) {
        return Result<std::unique_ptr<FlashKVDB>>::Error(std::move(st));
    }
    return Result<std::unique_ptr<FlashKVDB>>::Ok(std::move(db));
}

std::filesystem::path FlashKVDB::SSTablePath(uint64_t id) const {
    std::ostringstream oss;
    oss << std::setw(6) << std::setfill('0') << id << ".sst";
    return data_dir_ / oss.str();
}

void FlashKVDB::SortReadersLocked() {
    std::sort(readers_.begin(), readers_.end(), [](const auto& a, const auto& b) {
        const auto& ma = a->Meta();
        const auto& mb = b->Meta();
        if (ma.level != mb.level) return ma.level < mb.level;
        if (ma.max_seq_num != mb.max_seq_num) return ma.max_seq_num > mb.max_seq_num;
        return ma.id > mb.id;
    });
}

Status FlashKVDB::Init() {
    std::error_code ec;
    std::filesystem::create_directories(data_dir_, ec);
    if (ec) {
        return Status::IOError("failed to create data directory: " + ec.message());
    }

    Status st = manifest_.Load();
    if (!st.ok()) return st;

    uint64_t max_seq = 0;
    readers_.clear();
    for (const auto& meta : manifest_.Tables()) {
        auto r = sstable::SSTableReader::Open(meta);
        if (!r.ok()) return r.status;
        max_seq = std::max(max_seq, meta.max_seq_num);
        readers_.push_back(std::move(r.value));
    }
    SortReadersLocked();

    // Replay any surviving WAL segments for crash recovery.
    auto recovery = wal::WALManager::Recover(data_dir_);
    if (!recovery.status.ok()) return recovery.status;

    max_seq = std::max(max_seq, recovery.max_seq_num);
    for (const auto& rec : recovery.records) {
        memtable_->Insert(rec.key, rec.value, rec.seq_num, rec.op_type == wal::OpType::kDelete);
    }

    seq_num_.store(max_seq, std::memory_order_relaxed);
    current_wal_id_ = recovery.max_wal_id + 1;
    st = wal_->Open(current_wal_id_);
    if (!st.ok()) return st;

    if (options_.enable_background_compaction) {
        compaction_thread_ =
            std::jthread([this](std::stop_token token) { BackgroundCompactionLoop(token); });
    }
    return Status::Ok();
}

Status FlashKVDB::Close() {
    {
        std::unique_lock<std::shared_mutex> lock(rw_mu_);
        if (closed_) return Status::Ok();
        closed_ = true;
    }

    if (compaction_thread_.joinable()) {
        compaction_thread_.request_stop();
        compaction_cv_.notify_all();
        compaction_thread_.join();
    }

    std::unique_lock<std::shared_mutex> lock(rw_mu_);
    if (wal_) {
        wal_->Sync();
        wal_->Close();
    }
    return Status::Ok();
}

Status FlashKVDB::WriteInternal(std::string_view key, std::string_view value, bool is_tombstone) {
    if (key.empty()) {
        return Status::InvalidArgument("key cannot be empty");
    }

    bool should_compact = false;
    {
        std::unique_lock<std::shared_mutex> lock(rw_mu_);
        if (closed_) return Status::AlreadyClosed();

        const uint64_t seq = seq_num_.fetch_add(1, std::memory_order_relaxed) + 1;
        wal::WALRecord rec{seq, is_tombstone ? wal::OpType::kDelete : wal::OpType::kPut,
                           std::string(key), std::string(value)};
        Status st = wal_->Append(rec);
        if (!st.ok()) return st;

        memtable_->Insert(key, value, seq, is_tombstone);
        cache_->Erase(key);

        if (is_tombstone) {
            deletes_.fetch_add(1, std::memory_order_relaxed);
        } else {
            puts_.fetch_add(1, std::memory_order_relaxed);
        }
        bytes_written_user_.fetch_add(key.size() + value.size(), std::memory_order_relaxed);
        bytes_written_disk_.fetch_add(wal::WALRecord::kHeaderSize + key.size() + value.size(),
                                      std::memory_order_relaxed);

        if (memtable_->ApproximateMemoryUsage() >= options_.memtable_size_bytes) {
            st = FlushLocked();
            if (!st.ok()) return st;
            should_compact = true;
        }
    }

    if (should_compact && options_.enable_background_compaction) {
        std::lock_guard<std::mutex> clk(compaction_mu_);
        compaction_requested_ = true;
        compaction_cv_.notify_one();
    }
    return Status::Ok();
}

Status FlashKVDB::Put(std::string_view key, std::string_view value) {
    return WriteInternal(key, value, false);
}

Status FlashKVDB::Delete(std::string_view key) {
    return WriteInternal(key, "", true);
}

Result<std::string> FlashKVDB::Get(std::string_view key) {
    gets_.fetch_add(1, std::memory_order_relaxed);

    std::shared_lock<std::shared_mutex> lock(rw_mu_);
    if (closed_) return Result<std::string>::Error(Status::AlreadyClosed());

    Entry entry;
    // 1. Active MemTable
    if (memtable_->Get(key, &entry)) {
        if (entry.is_tombstone) return Result<std::string>::Error(Status::NotFound());
        return Result<std::string>::Ok(std::move(entry.value));
    }

    // 2. Immutable MemTable
    if (imm_memtable_ && imm_memtable_->Get(key, &entry)) {
        if (entry.is_tombstone) return Result<std::string>::Error(Status::NotFound());
        return Result<std::string>::Ok(std::move(entry.value));
    }

    // 3. Eviction Cache (warm SSTable entries only)
    std::string cached_value;
    if (cache_->Get(key, &cached_value)) {
        cache_hits_.fetch_add(1, std::memory_order_relaxed);
        return Result<std::string>::Ok(std::move(cached_value));
    }
    cache_misses_.fetch_add(1, std::memory_order_relaxed);

    // 4. SSTables newest-to-oldest with Bloom Filter short-circuit
    for (const auto& reader : readers_) {
        if (!reader->MightContain(key)) {
            bloom_rejections_.fetch_add(1, std::memory_order_relaxed);
            continue;
        }
        bool bloom_fp = false;
        if (reader->Get(key, &entry, &bloom_fp)) {
            if (entry.is_tombstone) {
                return Result<std::string>::Error(Status::NotFound());
            }
            cache_->Put(key, entry.value);
            return Result<std::string>::Ok(std::move(entry.value));
        }
        if (bloom_fp) {
            bloom_false_positives_.fetch_add(1, std::memory_order_relaxed);
        }
    }

    return Result<std::string>::Error(Status::NotFound());
}

std::vector<KeyValue> FlashKVDB::Scan(std::string_view start_key,
                                      std::string_view end_key,
                                      std::size_t limit) {
    scans_.fetch_add(1, std::memory_order_relaxed);
    if (limit == 0) return {};

    std::vector<std::unique_ptr<ISortedIterator>> sources;
    {
        std::shared_lock<std::shared_mutex> lock(rw_mu_);
        if (closed_) return {};

        sources.push_back(std::make_unique<ds::VectorSortedIterator>(
            memtable_->RangeScan(start_key, end_key)));
        if (imm_memtable_) {
            sources.push_back(std::make_unique<ds::VectorSortedIterator>(
                imm_memtable_->RangeScan(start_key, end_key)));
        }
        for (const auto& reader : readers_) {
            const auto& meta = reader->Meta();
            if (!end_key.empty() && meta.min_key > end_key) continue;
            if (!start_key.empty() && meta.max_key < start_key) continue;
            sources.push_back(reader->NewIterator());
        }
    }

    ds::MergeIterator merger(std::move(sources), /*drop_tombstones=*/true);
    std::vector<KeyValue> results;
    while (merger.Valid() && results.size() < limit) {
        const Entry& e = merger.Current();
        if (!start_key.empty() && e.key < start_key) {
            merger.Next();
            continue;
        }
        if (!end_key.empty() && e.key > end_key) {
            break;
        }
        results.push_back(KeyValue{e.key, e.value});
        merger.Next();
    }
    return results;
}

Status FlashKVDB::FlushLocked() {
    if (memtable_->Empty()) return Status::Ok();

    const uint64_t new_wal_id = current_wal_id_ + 1;
    const uint64_t table_id = manifest_.NextTableId();
    const auto sst_path = SSTablePath(table_id);

    auto entries = memtable_->AllEntries();
    sstable::SSTableMeta meta;
    Status st = sstable_builder_.Build(sst_path, table_id, /*level=*/0, entries, &meta);
    if (!st.ok()) return st;

    auto reader_res = sstable::SSTableReader::Open(meta);
    if (!reader_res.ok()) return reader_res.status;

    manifest_.AddTable(meta);
    st = manifest_.Save();
    if (!st.ok()) return st;

    readers_.push_back(std::move(reader_res.value));
    SortReadersLocked();

    // Rotate WAL and remove previous segment only after SSTable + MANIFEST commit.
    st = wal_->Rotate(new_wal_id);
    if (!st.ok()) return st;
    current_wal_id_ = new_wal_id;
    wal_->RemoveSegmentsBefore(new_wal_id);

    memtable_ = std::make_unique<ds::SkipList<>>();
    flushes_.fetch_add(1, std::memory_order_relaxed);
    bytes_written_disk_.fetch_add(meta.file_size_bytes, std::memory_order_relaxed);
    return Status::Ok();
}

Status FlashKVDB::Flush() {
    bool should_compact = false;
    {
        std::unique_lock<std::shared_mutex> lock(rw_mu_);
        if (closed_) return Status::AlreadyClosed();
        Status st = FlushLocked();
        if (!st.ok()) return st;
        should_compact = true;
    }

    if (should_compact && options_.enable_background_compaction) {
        std::lock_guard<std::mutex> clk(compaction_mu_);
        compaction_requested_ = true;
        compaction_cv_.notify_one();
    }
    return Status::Ok();
}

Status FlashKVDB::RunCompaction(bool force_compact) {
    compaction::CompactionPlan plan;
    std::vector<std::shared_ptr<sstable::SSTableReader>> input_readers;
    uint64_t new_table_id = 0;

    {
        std::shared_lock<std::shared_mutex> lock(rw_mu_);
        if (closed_) return Status::Ok();
        plan = compaction_strategy_->PickCompaction(manifest_.Tables(), force_compact);
        if (plan.empty() || !plan.valid()) return Status::Ok();

        std::unordered_set<uint64_t> ids(plan.input_table_ids.begin(), plan.input_table_ids.end());
        for (const auto& r : readers_) {
            if (ids.count(r->Meta().id) > 0) {
                input_readers.push_back(r);
            }
        }
    }

    if (input_readers.empty()) return Status::Ok();

    // Perform K-way merge outside rw_mu_ so reads remain unblocked during I/O.
    std::vector<std::unique_ptr<ISortedIterator>> sources;
    sources.reserve(input_readers.size());
    for (const auto& r : input_readers) {
        sources.push_back(r->NewIterator());
    }

    ds::MergeIterator merger(std::move(sources), plan.drop_tombstones);
    std::vector<Entry> merged;
    while (merger.Valid()) {
        merged.push_back(merger.Current());
        merger.Next();
    }

    bool wrote_new_table = false;
    sstable::SSTableMeta new_meta;
    std::shared_ptr<sstable::SSTableReader> new_reader;
    std::filesystem::path new_path;

    if (!merged.empty()) {
        {
            std::unique_lock<std::shared_mutex> lock(rw_mu_);
            if (closed_) return Status::Ok();
            new_table_id = manifest_.NextTableId();
            new_path = SSTablePath(new_table_id);
        }

        Status st = sstable_builder_.Build(new_path, new_table_id, plan.output_level,
                                           merged, &new_meta);
        if (!st.ok()) return st;

        auto open_res = sstable::SSTableReader::Open(new_meta);
        if (!open_res.ok()) return open_res.status;
        new_reader = std::move(open_res.value);
        wrote_new_table = true;
    }

    // Atomic swap under exclusive lock, then delete obsolete files after MANIFEST commit.
    std::vector<std::string> obsolete_paths;
    {
        std::unique_lock<std::shared_mutex> lock(rw_mu_);
        if (closed_) {
            if (wrote_new_table) {
                std::error_code ec;
                std::filesystem::remove(new_path, ec);
            }
            return Status::Ok();
        }

        std::unordered_set<uint64_t> drop_ids(plan.input_table_ids.begin(),
                                              plan.input_table_ids.end());
        for (const auto& r : readers_) {
            if (drop_ids.count(r->Meta().id) > 0) {
                obsolete_paths.push_back(r->Meta().path);
            }
        }

        manifest_.RemoveTables(plan.input_table_ids);
        if (wrote_new_table) {
            manifest_.AddTable(new_meta);
        }
        Status st = manifest_.Save();
        if (!st.ok()) return st;

        readers_.erase(std::remove_if(readers_.begin(), readers_.end(),
                                      [&](const auto& r) { return drop_ids.count(r->Meta().id) > 0; }),
                       readers_.end());
        if (wrote_new_table) {
            readers_.push_back(std::move(new_reader));
            bytes_written_disk_.fetch_add(new_meta.file_size_bytes, std::memory_order_relaxed);
        }
        SortReadersLocked();
        compactions_.fetch_add(1, std::memory_order_relaxed);
    }

    for (const auto& p : obsolete_paths) {
        std::error_code ec;
        std::filesystem::remove(p, ec);
    }
    return Status::Ok();
}

Status FlashKVDB::Compact() {
    std::lock_guard<std::mutex> clk(compaction_mu_);
    return RunCompaction(/*force_compact=*/true);
}

void FlashKVDB::BackgroundCompactionLoop(std::stop_token stop_token) {
    while (!stop_token.stop_requested()) {
        {
            std::unique_lock<std::mutex> clk(compaction_mu_);
            compaction_cv_.wait(clk, stop_token, [this, &stop_token] {
                return compaction_requested_ || stop_token.stop_requested();
            });
            if (stop_token.stop_requested()) break;
            compaction_requested_ = false;
            RunCompaction(/*force_compact=*/false);
        }
    }
}

EngineStats FlashKVDB::Stats() const {
    EngineStats s;
    s.puts = puts_.load(std::memory_order_relaxed);
    s.deletes = deletes_.load(std::memory_order_relaxed);
    s.gets = gets_.load(std::memory_order_relaxed);
    s.scans = scans_.load(std::memory_order_relaxed);
    s.cache_hits = cache_hits_.load(std::memory_order_relaxed);
    s.cache_misses = cache_misses_.load(std::memory_order_relaxed);
    s.bloom_rejections = bloom_rejections_.load(std::memory_order_relaxed);
    s.bloom_false_positives = bloom_false_positives_.load(std::memory_order_relaxed);
    s.flushes = flushes_.load(std::memory_order_relaxed);
    s.compactions = compactions_.load(std::memory_order_relaxed);
    s.bytes_written_user = bytes_written_user_.load(std::memory_order_relaxed);
    s.bytes_written_disk = bytes_written_disk_.load(std::memory_order_relaxed);

    std::shared_lock<std::shared_mutex> lock(rw_mu_);
    s.sstable_count = readers_.size();
    s.memtable_bytes = memtable_->ApproximateMemoryUsage();
    s.memtable_entries = memtable_->Size();
    return s;
}

}  // namespace flashkv
