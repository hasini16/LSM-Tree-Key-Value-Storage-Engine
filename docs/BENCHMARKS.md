# FlashKV Benchmarks

Run the reproducible benchmark harness to record real measurements on your hardware:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
./build/kv_bench 10000
```

## Results Template

`[Run ./build/kv_bench to populate]`

### Environment
- CPU: `[Fill in]`
- RAM: `[Fill in]`
- Storage (NVMe / SSD / HDD): `[Fill in]`
- Compiler & Flags: `[Fill in]`
- OS: `[Fill in]`

### Suite Comparison

| Configuration | Workload | Ops/sec | P50 (µs) | P95 (µs) | P99 (µs) |
| :--- | :--- | :---: | :---: | :---: | :---: |
| `LRU_Leveled` | Sequential Writes | `[Run ./build/kv_bench]` | — | — | — |
| `LRU_Leveled` | Random Writes | `[Run ./build/kv_bench]` | — | — | — |
| `LRU_Leveled` | Random Reads (Existing) | `[Run ./build/kv_bench]` | — | — | — |
| `LRU_Leveled` | Random Reads (Missing) | `[Run ./build/kv_bench]` | — | — | — |
| `LRU_Leveled` | Range Scans (50 keys) | `[Run ./build/kv_bench]` | — | — | — |
| `LFU_Leveled` | Random Reads (Existing) | `[Run ./build/kv_bench]` | — | — | — |
| `LRU_SizeTiered` | Sequential Writes | `[Run ./build/kv_bench]` | — | — | — |
| `LRU_SizeTiered` | Random Reads (Existing) | `[Run ./build/kv_bench]` | — | — | — |

### Engine Counters
- Cache Hit Rate (LRU vs LFU): `[Run ./build/kv_bench to populate]`
- Bloom Filter Rejections vs False Positives: `[Run ./build/kv_bench to populate]`
- Write Amplification (Leveled vs Size-Tiered): `[Run ./build/kv_bench to populate]`
