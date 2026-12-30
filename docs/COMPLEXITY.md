# Time & Space Complexity

Let:
- $n$ = number of entries in a structure / SSTable
- $k$ = number of sorted sources merged in a range scan or compaction
- $m$ = number of bits in the Bloom filter
- $h$ = number of hash functions in the Bloom filter ($k_{\text{hash}} \approx \frac{m}{n}\ln 2$)
- $s$ = sparse index sampling interval (`sparse_index_interval`)
- $c$ = eviction cache capacity

| Component / Operation | Time Complexity | Space Complexity | Notes |
| :--- | :--- | :--- | :--- |
| `SkipList::Insert` | $O(\log n)$ expected | $O(n)$ | Probabilistic level height ($p = 0.5$, max 16) |
| `SkipList::Find / Get` | $O(\log n)$ expected | $O(1)$ aux | Returns highest `seq_num` for key |
| `SkipList::RangeScan` | $O(\log n + r)$ | $O(r)$ output | Seek start, walk level-0 forward pointers |
| `BloomFilter::Add / MightContain` | $O(h)$ | $O(m)$ bits | Double hashing $h_1(k) + i \cdot h_2(k) \bmod m$; **0% false negatives** |
| `LRUCache::Get / Put / Erase` | $O(1)$ avg | $O(c)$ | Custom doubly linked list + `std::unordered_map` |
| `LFUCache::Get / Put / Erase` | $O(1)$ avg | $O(c)$ | Frequency buckets + custom doubly linked lists |
| `MergeIterator` (full stream) | $O(N \log k)$ | $O(k)$ heap | Min-heap across $k$ sorted streams; deduplicates by `seq_num` |
| `CRC32::Compute` | $O(\text{bytes})$ | $O(1)$ (256-entry constexpr table) | Table-driven IEEE 802.3 checksum |
| `SSTableReader::Get` | $O(h + \log(n/s) + s)$ | $O(n/s + m)$ in RAM | Bloom short-circuit + binary search sparse index + local scan |
| `WALManager::Append` | $O(|k| + |v|)$ | $O(1)$ aux | Sequential append; optional `fsync` |
| `WALManager::Recover` | $O(\text{WAL bytes})$ | $O(\text{live records})$ | Single sequential scan + CRC32 validation |
| `FlashKVDB::Put / Delete` | $O(\log n_{\text{mem}} + |k| + |v|)$ amortized | — | Occasional MemTable flush amortizes across writes |
| `FlashKVDB::Get` | $O(\log n_{\text{mem}} + L \cdot (h + \log(n/s) + s))$ | — | Stops at first hit (MemTable → Cache → newest SSTable) |
