# OOP, SOLID & Design Patterns in FlashKV

| Principle / Pattern | Where Applied | Why It Matters |
| :--- | :--- | :--- |
| **Single Responsibility (SRP)** | `WALRecord` (frame encoding/CRC), `WALManager` (files/`fsync`/recovery), `SSTableBuilder` (immutable writer), `SSTableReader` (immutable reader), `Manifest` (atomic metadata) | Each class has one clear reason to change, keeping files compact and easy to test in isolation. |
| **Open/Closed (OCP)** | `IEvictionPolicy`, `ICompactionStrategy`, `IFilter`, `IMemTable` | New eviction policies (e.g., ARC) or compaction algorithms can be added without modifying `FlashKVDB`. |
| **Dependency Inversion (DIP)** | `FlashKVDB` holds `std::unique_ptr<IEvictionPolicy>` and `std::unique_ptr<ICompactionStrategy>` | High-level storage engine logic depends on abstractions rather than concrete cache or compaction types. |
| **Strategy Pattern** | `LRUCache` vs. `LFUCache`; `SizeTieredCompaction` vs. `LeveledCompaction` | Runtime policy selection via `EngineOptions` with zero conditional sprawl in the hot path. |
| **Factory Pattern** | `CacheFactory::Create(policy, capacity)` and `FlashKVDB::Open(options)` | Centralizes construction and invariant validation (e.g., `Init()` recovery before exposing a handle). |
| **Builder Pattern** | `EngineOptions` fluent setters (`SetDataDir(...).SetCachePolicy(...)`) | Readable, self-documenting configuration with sensible defaults. |
| **Iterator Pattern** | `ISortedIterator` implemented by `SkipList::Iterator`, `VectorSortedIterator`, and `MergeIterator` | Uniform streaming abstraction across in-memory and on-disk sorted runs for `Scan()` and compaction. |
| **RAII** | `std::unique_ptr` ownership everywhere, `WALManager::~WALManager()`, `std::jthread` worker, scoped mutex locks | Zero raw owning `new`/`delete`, automatic resource cleanup even on early returns or exceptions. |
