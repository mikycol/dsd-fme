#include <cassert>
#include <fstream>
#include <set>
#include <sstream>
#include "file_rotation.cpp"

static std::string read_gzip(const fs::path &p)
{
    gzFile f = gzopen(p.c_str(), "rb");
    assert(f);
    std::string data;
    char buf[1024];
    int n;
    while ((n = gzread(f, buf, sizeof buf)) > 0) data.append(buf, n);
    assert(n == 0 && gzclose(f) == Z_OK);
    return data;
}

int main()
{
    char scratch[] = "/tmp/dsd-rotation-XXXXXX";
    if (!mkdtemp(scratch) || chdir(scratch)) return 1;
    setenv("TZ", "Europe/Rome", 1);
    tzset();
    auto root = fs::current_path() / "archive";
    auto l = root / "lrrp", e = root / "events";
    setenv("DSD_ARCHIVE_DIR", root.c_str(), 1);
    setenv("DSD_ROTATION_ENABLED", "0", 1);
    rotation_start("lrrp.tsv", "events.log");
    assert(!worker.joinable() && !fs::exists(root));
    setenv("DSD_ROTATION_ENABLED", "1", 1);
    setenv("DSD_ROTATION_TIME", "24:00", 1);
    rotation_start("lrrp.tsv", "events.log");
    assert(!worker.joinable());
    setenv("DSD_ROTATION_TIME", "00:00", 1);
    setenv("DSD_ROTATION_COMPRESS", "1", 1);
    auto now = time(nullptr);
    std::ofstream("lrrp.tsv") << "first\nsecond\n";
    std::ifstream reader("lrrp.tsv");
    std::string line;
    assert(std::getline(reader, line) && line == "first");
    timespec old[] = {{now-90000,0},{now-90000,0}};
    assert(!utimensat(AT_FDCWD, "lrrp.tsv", old, 0));
    std::ofstream("events.log") << "event\n";
    std::ofstream("stats.json") << "{}";
    rotation_start("lrrp.tsv", "events.log");
    assert(worker.joinable());
    stop();
    auto first = l / ("lrrp-" + std::to_string(period(now-90000)) + "-000001.tsv.gz");
    assert(read_gzip(first) == "first\nsecond\n");
    assert(std::getline(reader, line) && line == "second");
    assert(fs::file_size("lrrp.tsv") == 0);
    assert(!check(now));
    streams[0].limit = 50;
    streams[1].limit = 6;
    assert(check(now));
    assert(!fs::file_size("events.log"));
    assert(!rotation_open("missing/path", "a"));
    std::thread producer([] {
        for (int i = 0; i < 400; ++i) {
            FILE *f = rotation_open("lrrp.tsv", "a");
            assert(f);
            fprintf(f, "row-");
            std::this_thread::yield();
            fprintf(f, "%d\n", i);
            assert(!rotation_close(f));
        }
    });
    for (int i = 0; i < 30; ++i) {
        check(now);
        std::this_thread::sleep_for(1ms);
    }
    producer.join();
    streams[0].limit = 1;
    check(now);
    maintain(now);
    std::set<std::string> rows;
    for (auto &entry : fs::directory_iterator(l)) {
        if (entry.path() == first) continue;
        std::istringstream input(read_gzip(entry.path()));
        while (std::getline(input, line)) assert(rows.insert(line).second);
    }
    assert(rows.size() == 400);
    for (int i = 0; i < 400; ++i) assert(rows.count("row-" + std::to_string(i)));
    // A failed attempt must preserve the original until a later retry succeeds.
    auto pending = l / "lrrp-20260101-000001.tsv";
    std::ofstream(pending) << "recover";
    auto part = pending.string() + ".gz.part";
    fs::create_directory(part);
    maintain(now);
    assert(fs::exists(pending));
    fs::remove(part);
    std::ofstream(part) << "incomplete";
    maintain(now);
    assert(!fs::exists(pending) && !fs::exists(part));
    assert(read_gzip(pending.string() + ".gz") == "recover");
    compress_files = false;
    auto stale = e / "events-20000101-000001.log";
    std::ofstream(stale) << "expired";
    std::ofstream(l / "other.tsv") << "keep";
    auto link = l / "lrrp-20000101-000001.tsv";
    fs::create_symlink(fs::absolute("stats.json"), link);
    old[1].tv_sec = now - 16*86400;
    assert(!utimensat(AT_FDCWD, stale.c_str(), old, 0));
    maintain(now);
    assert(!fs::exists(stale) && fs::exists(first));
    budget = 1;
    maintain(now);
    assert(!fs::exists(first) && fs::is_empty(e));
    assert(fs::is_symlink(link) && fs::exists(l / "other.tsv"));
    assert(fs::file_size("stats.json") == 2);
    budget = MiB;
    std::ofstream("events.log") << "daily";
    streams[1].limit = 1024;
    assert(check(now+90000));
    maintain(now+90000);
    assert(!fs::is_empty(e) && !fs::file_size("events.log"));
    fs::current_path("/tmp");
    fs::remove_all(scratch);
    puts("File rotation tests passed");
}
