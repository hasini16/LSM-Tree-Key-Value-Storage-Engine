# FlashKV — Embedded LSM-Tree Key-Value Storage Engine

A modern **C++20** crash-safe, embedded Log-Structured Merge-Tree (LSM-Tree) key-value storage engine built with **zero runtime third-party dependencies** and from-scratch data structures, OOP/SOLID design, binary durability, compaction, and concurrency.

## Features

- **From-Scratch DSA:** versioned probabilistic `SkipList`, double-hashed `BloomFilter` with binary serialization, O(1) `LRUCache` & `LFUCache` (custom doubly linked lists + hash maps), K-way Min-Heap `MergeIterator`, table-driven `CRC32`, and binary `SparseIndex`.
- **Crash-Safe WAL:** length-prefixed little-endian frames with per-record CRC32 verification and automatic torn-tail truncation on recovery.
- **Immutable SSTables:** `[Data Block][Sparse Index][Bloom Filter][Footer (36B + CRC32)]` with atomic `MANIFEST` swaps via write-temp-then-`rename()`.
- **Pluggable Compaction:** `SizeTieredCompaction` and `LeveledCompaction` behind `ICompactionStrategy` (Strategy Pattern).
- **Thread Safety:** `std::shared_mutex` reader-writer locking, atomic monotonic sequence numbers, and RAII `std::jthread` background compaction.
- **Tested & Verified:** unit tests, 50,000-op differential fuzz test against `std::map`, torn-write crash recovery, and multithreaded concurrency stress tests (ASan/UBSan + TSan clean).

## Quick Start (3 Commands)

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

### Run with ASan + UBSan

```bash
cmake -S . -B build-asan -DCMAKE_BUILD_TYPE=Debug -DFLASHKV_ENABLE_ASAN=ON
cmake --build build-asan -j
ctest --test-dir build-asan --output-on-failure
```

### Launch CLI & Benchmarks

```bash
./build/flashkv_cli ./my_db
./build/kv_bench 10000
```

## CLI Demo

```text
flashkv> PUT user:1 alice
OK
flashkv> GET user:1
alice
flashkv> SCAN user:0 user:9 10
user:1 => alice
flashkv> DEL user:1
OK
flashkv> GET user:1
(nil)
flashkv> FLUSH
OK
flashkv> COMPACT
OK
flashkv> STATS
```

## Benchmarks

`[Run ./build/kv_bench to populate]` — see [docs/BENCHMARKS.md](docs/BENCHMARKS.md) for the reproducible harness and recording template.

## Documentation

- [Architecture & Binary Formats](docs/ARCHITECTURE.md)
- [OOP, SOLID & Design Patterns](docs/DESIGN_PATTERNS.md)
- [Time & Space Complexity](docs/COMPLEXITY.md)
- [Benchmark Template](docs/BENCHMARKS.md)
