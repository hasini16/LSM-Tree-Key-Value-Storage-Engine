#include <chrono>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "flashkv/db.hpp"

namespace {

void PrintStats(const flashkv::EngineStats& s) {
    std::cout << "  puts:                  " << s.puts << "\n"
              << "  deletes:               " << s.deletes << "\n"
              << "  gets:                  " << s.gets << "\n"
              << "  scans:                 " << s.scans << "\n"
              << "  cache_hits:            " << s.cache_hits << "\n"
              << "  cache_misses:          " << s.cache_misses << "\n"
              << "  cache_hit_rate:        " << std::fixed << std::setprecision(2)
              << (s.CacheHitRate() * 100.0) << "%\n"
              << "  bloom_rejections:      " << s.bloom_rejections << "\n"
              << "  bloom_false_positives: " << s.bloom_false_positives << "\n"
              << "  flushes:               " << s.flushes << "\n"
              << "  compactions:           " << s.compactions << "\n"
              << "  sstable_count:         " << s.sstable_count << "\n"
              << "  memtable_entries:      " << s.memtable_entries << "\n"
              << "  memtable_bytes:        " << s.memtable_bytes << "\n"
              << "  write_amplification:   " << std::fixed << std::setprecision(2)
              << s.WriteAmplification() << "x\n";
}

void RunQuickBench(flashkv::FlashKVDB& db, std::size_t count) {
    using Clock = std::chrono::steady_clock;
    const auto t0 = Clock::now();
    for (std::size_t i = 0; i < count; ++i) {
        db.Put("bench_key_" + std::to_string(i), "bench_val_" + std::to_string(i));
    }
    const auto t1 = Clock::now();
    for (std::size_t i = 0; i < count; ++i) {
        (void)db.Get("bench_key_" + std::to_string(i));
    }
    const auto t2 = Clock::now();

    const double write_s = std::chrono::duration<double>(t1 - t0).count();
    const double read_s = std::chrono::duration<double>(t2 - t1).count();
    std::cout << "Quick bench (" << count << " keys):\n"
              << "  Write: " << std::fixed << std::setprecision(0)
              << (static_cast<double>(count) / write_s) << " ops/sec\n"
              << "  Read:  " << (static_cast<double>(count) / read_s) << " ops/sec\n";
}

void PrintHelp() {
    std::cout << "Commands:\n"
              << "  PUT <key> <value>          Insert or update key\n"
              << "  GET <key>                  Fetch value for key\n"
              << "  DEL <key>                  Delete key (tombstone)\n"
              << "  SCAN <start> <end> [limit] Ordered range query\n"
              << "  FLUSH                      Flush MemTable to SSTable\n"
              << "  COMPACT                    Trigger manual compaction\n"
              << "  STATS                      Display engine metrics\n"
              << "  BENCH [count]              Run quick in-session bench\n"
              << "  HELP                       Show commands\n"
              << "  EXIT                       Close DB and quit\n";
}

}  // namespace

int main(int argc, char* argv[]) {
    std::string data_dir = "./flashkv_data";
    if (argc > 1) {
        data_dir = argv[1];
    }

    flashkv::EngineOptions opts;
    opts.SetDataDir(data_dir)
        .SetMemTableSize(256 * 1024)
        .SetCachePolicy(flashkv::CachePolicy::kLRU)
        .SetCompactionPolicy(flashkv::CompactionPolicy::kLeveled);

    auto db_res = flashkv::FlashKVDB::Open(opts);
    if (!db_res.ok()) {
        std::cerr << "Failed to open FlashKV at " << data_dir << ": "
                  << db_res.status.ToString() << "\n";
        return 1;
    }

    auto& db = *db_res.value;
    std::cout << "FlashKV CLI opened at '" << data_dir << "'. Type HELP for commands.\n";

    std::string line;
    while (std::cout << "flashkv> " && std::getline(std::cin, line)) {
        std::istringstream iss(line);
        std::string cmd;
        if (!(iss >> cmd)) continue;
        for (char& c : cmd) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));

        if (cmd == "EXIT" || cmd == "QUIT") {
            break;
        } else if (cmd == "HELP") {
            PrintHelp();
        } else if (cmd == "PUT") {
            std::string key, value;
            if (!(iss >> key) || !std::getline(iss >> std::ws, value)) {
                std::cout << "Usage: PUT <key> <value>\n";
                continue;
            }
            const auto st = db.Put(key, value);
            std::cout << (st.ok() ? "OK" : ("ERR: " + st.ToString())) << "\n";
        } else if (cmd == "GET") {
            std::string key;
            if (!(iss >> key)) {
                std::cout << "Usage: GET <key>\n";
                continue;
            }
            const auto res = db.Get(key);
            if (res.ok()) {
                std::cout << res.value << "\n";
            } else if (res.status.is_not_found()) {
                std::cout << "(nil)\n";
            } else {
                std::cout << "ERR: " << res.status.ToString() << "\n";
            }
        } else if (cmd == "DEL") {
            std::string key;
            if (!(iss >> key)) {
                std::cout << "Usage: DEL <key>\n";
                continue;
            }
            const auto st = db.Delete(key);
            std::cout << (st.ok() ? "OK" : ("ERR: " + st.ToString())) << "\n";
        } else if (cmd == "SCAN") {
            std::string start_k, end_k;
            std::size_t limit = 100;
            if (!(iss >> start_k >> end_k)) {
                std::cout << "Usage: SCAN <start_key> <end_key> [limit]\n";
                continue;
            }
            iss >> limit;
            const auto rows = db.Scan(start_k, end_k, limit);
            if (rows.empty()) {
                std::cout << "(empty)\n";
            } else {
                for (const auto& kv : rows) {
                    std::cout << kv.key << " => " << kv.value << "\n";
                }
            }
        } else if (cmd == "FLUSH") {
            const auto st = db.Flush();
            std::cout << (st.ok() ? "OK" : ("ERR: " + st.ToString())) << "\n";
        } else if (cmd == "COMPACT") {
            const auto st = db.Compact();
            std::cout << (st.ok() ? "OK" : ("ERR: " + st.ToString())) << "\n";
        } else if (cmd == "STATS") {
            PrintStats(db.Stats());
        } else if (cmd == "BENCH") {
            std::size_t n = 10000;
            iss >> n;
            RunQuickBench(db, n);
        } else {
            std::cout << "Unknown command '" << cmd << "'. Type HELP.\n";
        }
    }

    db.Close();
    return 0;
}
