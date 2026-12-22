// Optional Linux file maintenance for the -L and -J append streams.
#ifdef DSD_FILE_ROTATION
#include "file_rotation.h"
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <mutex>
#include <stdexcept>
#include <cstdint>
#include <thread>
#include <vector>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <zlib.h>

namespace {
namespace fs = std::filesystem;
using namespace std::chrono_literals;
constexpr int64_t MiB = 1024 * 1024;

struct Stream {
    std::string path, prefix, extension;
    fs::path dir;
    int64_t limit;
    int days;
    int period = 0;
};

struct Archive {
    fs::path path;
    time_t modified;
    int64_t bytes;
};

std::mutex writers, timer;
std::condition_variable wake;
bool stopping = false;
std::thread worker;
std::vector<Stream> streams;
int boundary;
int64_t budget;
bool compress_files;

int setting(const char *key, int fallback, int low = 1, int high = 1000000)
{
    const char *s = getenv(key);
    if (!s) return fallback;
    char *end;
    long n = strtol(s, &end, 10);
    if (end == s || *end || n < low || n > high)
        throw std::invalid_argument(key);
    return int(n);
}

// Local calendar day of the last scheduled cut. Never subtract 24h across DST.
int period(time_t now)
{
    struct tm t{};
    localtime_r(&now, &t);
    if (60 * t.tm_hour + t.tm_min < boundary) {
        --t.tm_mday;
        t.tm_hour = 12;
        t.tm_isdst = -1;
        mktime(&t);
    }
    return (t.tm_year + 1900) * 10000 + (t.tm_mon + 1) * 100 + t.tm_mday;
}

void ensure_directory(const fs::path &dir)
{
    fs::create_directories(dir);
    if (!fs::is_directory(fs::symlink_status(dir)))
        throw std::runtime_error("invalid archive directory " + dir.string());
}

// Called with writers held. A reader holding the old inode can still drain it.
bool rotate(Stream &s, time_t now)
{
    struct stat st{};
    int today = period(now);
    if (lstat(s.path.c_str(), &st)) {
        if (errno != ENOENT) throw std::runtime_error("stat " + s.path);
        s.period = today;
        return false;
    }
    if (!S_ISREG(st.st_mode) || st.st_nlink != 1)
        throw std::runtime_error("unsafe output " + s.path);
    if (!st.st_size) s.period = today;
    if (!s.period) s.period = period(st.st_mtime);
    if (today <= s.period && st.st_size < s.limit) return false;

    const auto base = s.dir / (s.prefix + "-" + std::to_string(s.period) + "-");
    for (int i = 1; i <= 999999; ++i) {
        char seq[16];
        snprintf(seq, sizeof seq, "%06d", i);
        std::string dest = base.string() + seq + s.extension;
        if (fs::exists(fs::symlink_status(dest + ".gz"))) continue;
        if (renameat2(AT_FDCWD, s.path.c_str(), AT_FDCWD, dest.c_str(), RENAME_NOREPLACE)) {
            if (errno == EEXIST) continue;
            throw std::runtime_error("rename " + s.path + ": " + strerror(errno));
        }
        int fd = open(s.path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, st.st_mode & 0777);
        if (fd < 0) {
            renameat2(AT_FDCWD, dest.c_str(), AT_FDCWD, s.path.c_str(), RENAME_NOREPLACE);
            throw std::runtime_error("recreate " + s.path);
        }
        close(fd);
        s.period = today;
        fprintf(stderr, "Rotation: %s -> %s\n", s.path.c_str(), dest.c_str());
        return true;
    }
    throw std::runtime_error("archive sequence exhausted");
}

// Restrict deletion to our exact prefix, date, sequence and extension.
bool matches(const Stream &s, const std::string &name)
{
    size_t i = s.prefix.size() + 1;
    if (name.compare(0, i, s.prefix + "-") || name.size() < i + 15) return false;
    for (size_t j = 0; j < 15; ++j) {
        char c = name[i+j];
        if (j == 8 ? c != '-' : (c < '0' || c > '9')) return false;
    }
    auto ext = name.substr(i + 15);
    return ext == s.extension || ext == s.extension + ".gz";
}

void pack(const fs::path &source, const struct stat &st)
{
    std::string dest = source.string() + ".gz", tmp = dest + ".part";
    if (fs::exists(fs::symlink_status(dest))) {
        throw std::runtime_error("archive already exists " + dest);
    }
    int in = open(source.c_str(), O_RDONLY | O_NOFOLLOW);
    if (in < 0) throw std::runtime_error("read " + source.string());
    // A previous interrupted compression can leave a private partial file.
    struct stat leftover{};
    if (!lstat(tmp.c_str(), &leftover) && S_ISREG(leftover.st_mode) && leftover.st_nlink == 1)
        unlink(tmp.c_str());
    int out = open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL, 0600);
    if (out < 0) {
        close(in);
        throw std::runtime_error("create " + tmp);
    }
    int copy = dup(out);
    gzFile gz = copy < 0 ? nullptr : gzdopen(copy, "wb1");
    if (!gz && copy >= 0) close(copy);
    char buf[65536];
    off_t total = 0;
    bool ok = gz != nullptr;
    while (ok) {
        ssize_t n = read(in, buf, sizeof buf);
        if (n == 0) break;
        if (n < 0 || gzwrite(gz, buf, unsigned(n)) != n) ok = false;
        else total += n;
    }
    close(in);
    if (gz && gzclose(gz) != Z_OK) ok = false;
    timespec stamp[] = {st.st_atim, st.st_mtim};
    ok = ok && total == st.st_size && !futimens(out, stamp) && !fsync(out);
    if (close(out)) ok = false;
    if (!ok || renameat2(AT_FDCWD, tmp.c_str(), AT_FDCWD, dest.c_str(), RENAME_NOREPLACE)) {
        unlink(tmp.c_str());
        throw std::runtime_error("gzip " + source.string());
    }
    fs::remove(source);
}

void warn(const std::exception &e)
{
    static time_t next = 0;
    time_t now = time(nullptr);
    if (now >= next) {
        fprintf(stderr, "WARNING: rotation: %s (retrying)\n", e.what());
        next = now + 60;
    }
}

void maintain(time_t now)
{
    std::vector<Archive> files;
    int64_t total = 0;
    for (auto &s : streams) {
        try {
            for (const auto &entry : fs::directory_iterator(s.dir)) {
                auto p = entry.path();
                if (!matches(s, p.filename().string())) continue;
                struct stat st{};
                if (lstat(p.c_str(), &st) || !S_ISREG(st.st_mode) || st.st_nlink != 1) continue;
                if (difftime(now, st.st_mtime) >= s.days * 86400.0) {
                    fs::remove(p);
                    continue;
                }
                files.push_back({p, st.st_mtime, st.st_size});
                total += st.st_size;
            }
        } catch (const std::exception &e) { warn(e); }
    }
    std::sort(files.begin(), files.end(), [](const Archive &a, const Archive &b) {
        return a.modified == b.modified ? a.path < b.path : a.modified < b.modified;
    });
    for (auto &a : files) {
        if (!compress_files || a.path.extension() == ".gz") continue;
        struct stat st{};
        if (lstat(a.path.c_str(), &st) || !S_ISREG(st.st_mode) || st.st_nlink != 1) continue;
        try {
            pack(a.path, st);
            if (!fs::exists(a.path)) {
                a.path += ".gz";
                total -= a.bytes;
                a.bytes = fs::file_size(a.path);
                total += a.bytes;
            }
        } catch (const std::exception &e) { warn(e); }
    }
    for (auto &a : files) {
        if (total <= budget) break;
        try {
            if (fs::remove(a.path)) {
                total -= a.bytes;
                fprintf(stderr, "Rotation: archive quota removed %s\n", a.path.c_str());
            }
        } catch (const std::exception &e) { warn(e); }
    }
}

bool check(time_t now)
{
    bool changed = false;
    for (auto &s : streams) {
        try {
            ensure_directory(s.dir.parent_path());
            ensure_directory(s.dir);
            std::lock_guard<std::mutex> guard(writers);
            changed |= rotate(s, now);
        } catch (const std::exception &e) { warn(e); }
    }
    return changed;
}

void run()
{
    using clock = std::chrono::steady_clock;
    auto next = clock::now();
    for (;;) {
        try {
            auto now = time(nullptr);
            if (check(now) || clock::now() >= next) {
                maintain(now);
                next = clock::now() + 60s;
            }
        } catch (const std::exception &e) { warn(e); }
        std::unique_lock<std::mutex> lock(timer);
        if (wake.wait_for(lock, 1s, [] { return stopping; })) return;
    }
}

void stop()
{
    {
        std::lock_guard<std::mutex> lock(timer);
        stopping = true;
    }
    wake.notify_one();
    if (worker.joinable()) worker.join();
}
} // namespace

FILE *rotation_open(const char *path, const char *mode)
{
    writers.lock();
    FILE *f = fopen(path, mode);
    if (!f) writers.unlock();
    return f;
}

int rotation_close(FILE *file)
{
    int result = fclose(file);
    writers.unlock();
    return result;
}

void rotation_start(const char *lrrp, const char *events)
{
    try {
        if (worker.joinable() || !setting("DSD_ROTATION_ENABLED", 0, 0, 1)) return;
        const char *when = getenv("DSD_ROTATION_TIME");
        if (!when) when = "00:00";
        int h, m;
        if (strlen(when) != 5 || when[2] != ':' || strspn(when, "0123456789") != 2 ||
            strspn(when + 3, "0123456789") != 2 ||
            sscanf(when, "%2d:%2d", &h, &m) != 2 || h > 23 || m > 59)
            throw std::invalid_argument("DSD_ROTATION_TIME");
        boundary = h * 60 + m;
        compress_files = setting("DSD_ROTATION_COMPRESS", 1, 0, 1);
        budget = setting("DSD_ARCHIVE_MAX_SIZE_MB", 500) * MiB;
        const char *root = getenv("DSD_ARCHIVE_DIR");
        fs::path dir(root ? root : "/data/archive");
        if (!dir.is_absolute()) throw std::invalid_argument("DSD_ARCHIVE_DIR");
        dir = dir.lexically_normal();
        if (dir.filename().empty()) dir = dir.parent_path();
        if (dir == "/" || (*lrrp && *events && !strcmp(lrrp, events)))
            throw std::invalid_argument("output paths");
        streams.clear();
        if (*lrrp) streams.push_back({lrrp, "lrrp", ".tsv", dir / "lrrp",
            setting("DSD_LRRP_MAX_SIZE_MB", 10) * MiB, setting("DSD_LRRP_RETENTION_DAYS", 30)});
        if (*events) streams.push_back({events, "events", ".log", dir / "events",
            setting("DSD_EVENTS_MAX_SIZE_MB", 20) * MiB, setting("DSD_EVENTS_RETENTION_DAYS", 15)});
        if (streams.empty()) return;
        for (auto &s : streams)
            for (auto &target : streams)
                if (fs::weakly_canonical(s.path).parent_path() == fs::weakly_canonical(target.dir))
                    throw std::invalid_argument("active output inside archive directory");
        check(time(nullptr)); // before startup messages change yesterday's mtime
        if (atexit(stop)) throw std::runtime_error("shutdown hook");
        worker = std::thread(run);
        fprintf(stderr, "Rotation enabled: time=%s gzip=%d archive=%s quota_mb=%lld\n",
                when, int(compress_files), dir.c_str(), (long long)(budget / MiB));
    } catch (const std::exception &e) {
        fprintf(stderr, "ERROR: rotation disabled: %s\n", e.what());
    }
}
#endif
