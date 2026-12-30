# FlashKV Architecture

## Write & Read Path

```mermaid
flowchart TD
    W["Put / Delete"] --> WAL["Append WAL (CRC32 + fsync option)"]
    WAL --> MEM["Active SkipList MemTable (key ASC, seq_num DESC)"]
    MEM -->|"Invalidate key"| CACHE["Eviction Cache (LRU / LFU)"]
    MEM -->|"size >= threshold"| FLUSH["Flush to L0 SSTable"]
    FLUSH --> MAN["Atomic MANIFEST (temp + rename)"]
    MAN --> COMP["Background Compaction (Size-Tiered / Leveled)"]

    R["Get(key)"] --> MEM
    MEM -.->|"miss"| IMM["Immutable MemTable"]
    IMM -.->|"miss"| CACHE
    CACHE -.->|"miss"| SST["SSTables (newest -> oldest)"]
    SST --> BF["Bloom Filter Short-Circuit"]
    BF -->|"maybe"| IDX["Sparse Index Binary Search + Scan"]
```

## Binary On-Disk Formats

All multi-byte integers are serialized explicitly in **little-endian fixed-width** format with zero C++ struct padding.

### WAL Record Format

```text
+-----------+-------------+------------+------------+------------+-----------+-----------+
| crc32: 4B | seq_num: 8B | op_type: 1B| key_len: 4B| val_len: 4B| key_bytes | val_bytes |
+-----------+-------------+------------+------------+------------+-----------+-----------+
             |<-------------------------- CRC32 covered range -------------------------->|
```

- `op_type`: `1` = `PUT`, `2` = `DELETE` (tombstone).
- On startup recovery, `WALManager::Recover()` replays segments in ascending ID order. If a record is truncated or fails CRC32 (simulating sudden power loss mid-write), it truncates the file cleanly to the end of the last valid record.

### SSTable File Format

```text
+-------------------------------------------------------------------+
| Data Block: sorted (key ASC, seq_num DESC)                        |
|   [seq_num: 8B][tombstone: 1B][key_len: 4B][val_len: 4B][k][v]... |
+-------------------------------------------------------------------+
| Sparse Index Block (every N-th key)                               |
|   [count: 4B] ([key_len: 4B][key_bytes][file_offset: 8B])*        |
+-------------------------------------------------------------------+
| Bloom Filter Block                                                |
|   [bloom_len: 4B][num_bits: 8B][num_hashes: 4B][bitset bytes]     |
+-------------------------------------------------------------------+
| Footer (fixed 36 bytes)                                           |
|   [index_offset: 8B][bloom_offset: 8B][entry_count: 8B]           |
|   [data_crc32: 4B][magic: 4B = 0x464C4B56 "FLKV"][footer_crc: 4B] |
+-------------------------------------------------------------------+
```

### MANIFEST File

Tracks `next_table_id` and active SSTable metadata (`id`, `level`, `path`, `min_key`, `max_key`, `max_seq_num`, `file_size_bytes`, `entry_count`) with a trailing CRC32. Updated atomically by writing `MANIFEST.tmp` and calling `std::filesystem::rename`.

## Concurrency & Locking Model

1. **`rw_mu_` (`std::shared_mutex`):**
   - Multiple `Get()` / `Scan()` calls hold shared locks in parallel.
   - `Put()` / `Delete()` / `Flush()` and compaction's final pointer swap hold exclusive locks briefly.
   - Heavy compaction I/O (K-way merge + writing the new SSTable) executes **outside** `rw_mu_` so reads remain responsive.
2. **`compaction_mu_` (`std::mutex`) + `std::jthread`:**
   - Serializes background and manual compactions.
   - Strict lock ordering: `compaction_mu_` → `rw_mu_` (never reversed), eliminating deadlocks.
   - Destructor calls `Close()`, requesting cooperative stop and joining cleanly (RAII).
3. **Cache Consistency:**
   - The eviction cache stores only warm SSTable-backed values. Any `Put`/`Delete` immediately erases the key from the cache so reads never serve stale data.
