// Cache, scan orchestration and C API. SPDX-License-Identifier: MIT
#include "core.hpp"
#include "twintune.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <set>
#include <sqlite3.h>
#include <stdexcept>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace fs = std::filesystem;
using namespace tt;

namespace {

fs::path u8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }
std::string str(const fs::path& p) { auto u = p.u8string(); return std::string(u.begin(), u.end()); }

class Stmt {
public:
    Stmt(sqlite3* db, const char* sql) : db_(db) {
        if (sqlite3_prepare_v2(db, sql, -1, &s_, nullptr) != SQLITE_OK) throw std::runtime_error(sqlite3_errmsg(db));
    }
    ~Stmt() { sqlite3_finalize(s_); }
    Stmt(const Stmt&) = delete;
    Stmt& operator=(const Stmt&) = delete;
    Stmt& bind(int i, int64_t v) { sqlite3_bind_int64(s_, i, v); return *this; }
    Stmt& bind(int i, double v) { sqlite3_bind_double(s_, i, v); return *this; }
    Stmt& bind(int i, const std::string& v) { sqlite3_bind_text(s_, i, v.data(), (int)v.size(), SQLITE_TRANSIENT); return *this; }
    Stmt& blob(int i, const void* p, size_t n) { sqlite3_bind_blob(s_, i, n ? p : "", (int)n, SQLITE_TRANSIENT); return *this; }
    bool step() {
        int rc = sqlite3_step(s_);
        if (rc != SQLITE_ROW && rc != SQLITE_DONE) { std::string e = sqlite3_errmsg(db_); sqlite3_reset(s_); throw std::runtime_error(e); }
        return rc == SQLITE_ROW;
    }
    void reset() { sqlite3_reset(s_); }
    int64_t i(int c) { return sqlite3_column_int64(s_, c); }
    double d(int c) { return sqlite3_column_double(s_, c); }
    std::string s(int c) { auto* p = (const char*)sqlite3_column_text(s_, c); return p ? std::string(p, (size_t)sqlite3_column_bytes(s_, c)) : ""; }
    template <class T> void vec(int c, std::vector<T>& v) {
        const void* p = sqlite3_column_blob(s_, c);
        size_t n = (size_t)sqlite3_column_bytes(s_, c) / sizeof(T);
        v.resize(n);
        if (n) memcpy(v.data(), p, n * sizeof(T));
    }
private:
    sqlite3* db_;
    sqlite3_stmt* s_ = nullptr;
};

struct IdPairHash { size_t operator()(const std::pair<int64_t, int64_t>& p) const { return std::hash<uint64_t>()((uint64_t)p.first * 0x9e3779b97f4a7c15ULL ^ (uint64_t)p.second); } };

void copyError(char* dst, int32_t size, const std::string& s) { if (dst && size > 0) snprintf(dst, (size_t)size, "%s", s.c_str()); }

}  // namespace

struct tt_engine {
    sqlite3* db = nullptr;
    std::mutex dbLock;
    std::atomic<bool> cancel{false};
    std::vector<Track> tracks;
    std::vector<Pair> pairs;
    std::vector<tt_track> cTracks;
    std::vector<tt_pair> cPairs;
    std::vector<tt_row> cRows;
    // Latest results, partial or final, without fingerprints: what tt_automark works on.
    std::mutex shownLock;
    std::vector<Track> shown;
    std::vector<Pair> shownPairs;
    tt_partial partial = nullptr;
    void* partialCtx = nullptr;
    std::atomic<bool> stopPartial{false};

    ~tt_engine() { if (db) sqlite3_close(db); }

    void exec(const char* sql) {
        char* e = nullptr;
        if (sqlite3_exec(db, sql, nullptr, nullptr, &e) != SQLITE_OK) { std::string m = e ? e : "sqlite error"; sqlite3_free(e); throw std::runtime_error(m); }
    }
    int64_t scalar(const char* sql) { std::lock_guard<std::mutex> l(dbLock); try { Stmt s(db, sql); return s.step() ? s.i(0) : 0; } catch (...) { return 0; } }

    // Early versions used pages of 16 KB, a quarter of which stayed empty. Rewritten once with the same contents.
    // SQLite does it in a transaction: whatever goes wrong (disk full, cache in use), the old file stays valid.
    void compact() {
        auto text = [&](const char* sql) { Stmt s(db, sql); return s.step() ? s.s(0) : std::string(); };
        try {
            { Stmt s(db, "PRAGMA page_size"); if (!s.step() || s.i(0) != 16384) return; }
            if (text("PRAGMA journal_mode=DELETE") == "delete") exec("PRAGMA page_size=4096; VACUUM;");
        } catch (const std::exception& e) { fprintf(stderr, "twintune: cache not compacted: %s\n", e.what()); }
    }

    void open(const std::string& file) {
        std::error_code ec;
        if (file != ":memory:") fs::create_directories(u8(file).parent_path(), ec);
        if (sqlite3_open(file.c_str(), &db) != SQLITE_OK) throw std::runtime_error(db ? sqlite3_errmsg(db) : "cannot open the cache");
        compact();
        sqlite3_busy_timeout(db, 5000);
        exec("PRAGMA page_size=4096; PRAGMA journal_mode=WAL; PRAGMA synchronous=NORMAL;"
             "CREATE TABLE IF NOT EXISTS files(id INTEGER PRIMARY KEY AUTOINCREMENT, path TEXT NOT NULL UNIQUE,"
             " size INTEGER, mtime INTEGER, version INTEGER, format TEXT, error TEXT, artist TEXT, title TEXT, album TEXT,"
             " year TEXT, track TEXT, genre TEXT, comment TEXT, duration REAL, rate INTEGER, channels INTEGER, bitrate INTEGER,"
             " lossless INTEGER, bits INTEGER, clipping REAL, silence REAL, absmean REAL, absmax REAL, maxfreq REAL, clicks INTEGER,"
             " transcode INTEGER, rating REAL, spectrum BLOB, fp BLOB, chroma BLOB);"
             "CREATE TABLE IF NOT EXISTS ignores(a INTEGER, b INTEGER, PRIMARY KEY(a,b)) WITHOUT ROWID;");
    }

    // Loads the cached analysis when size, date and engine version still match.
    static constexpr const char* kSelect =
        "SELECT id,format,error,artist,title,album,year,track,genre,comment,duration,rate,channels,bitrate,lossless,bits,"
        "clipping,silence,absmean,absmax,maxfreq,clicks,transcode,rating,spectrum,fp,chroma FROM files WHERE path=? AND size=? AND mtime=? AND version=?";
    bool load(Stmt& s, Track& t) {
        s.reset();
        s.bind(1, t.path).bind(2, t.size).bind(3, t.mtime).bind(4, (int64_t)kEngineVersion);
        if (!s.step()) return false;
        int c = 0;
        t.id = s.i(c++); t.format = s.s(c++); t.error = s.s(c++);
        for (std::string* p : {&t.tags.artist, &t.tags.title, &t.tags.album, &t.tags.year, &t.tags.track, &t.tags.genre, &t.tags.comment}) *p = s.s(c++);
        Quality& q = t.q;
        q.duration = s.d(c++); q.sampleRate = (int)s.i(c++); q.channels = (int)s.i(c++); q.bitrate = (int)s.i(c++);
        q.lossless = s.i(c++); q.bits = (int)s.i(c++); q.clipping = (float)s.d(c++); q.silence = (float)s.d(c++);
        q.absMean = (float)s.d(c++); q.absMax = (float)s.d(c++); q.maxFreq = (float)s.d(c++); q.clicks = (int)s.i(c++);
        q.transcode = s.i(c++); q.rating = (float)s.d(c++);
        std::vector<uint8_t> sp; s.vec(c++, sp);
        if (sp.size() == q.spectrum.size()) std::copy(sp.begin(), sp.end(), q.spectrum.begin());
        s.vec(c++, t.fp); s.vec(c++, t.chroma);
        s.reset();
        if (t.error.empty()) assess(q);
        return true;
    }
    static constexpr const char* kStore =
        "INSERT INTO files(path,size,mtime,version,format,error,artist,title,album,year,track,genre,comment,duration,rate,channels,"
        "bitrate,lossless,bits,clipping,silence,absmean,absmax,maxfreq,clicks,transcode,rating,spectrum,fp,chroma)"
        " VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?,?) ON CONFLICT(path) DO UPDATE SET size=excluded.size,"
        "mtime=excluded.mtime,version=excluded.version,format=excluded.format,error=excluded.error,artist=excluded.artist,"
        "title=excluded.title,album=excluded.album,year=excluded.year,track=excluded.track,genre=excluded.genre,comment=excluded.comment,"
        "duration=excluded.duration,rate=excluded.rate,channels=excluded.channels,bitrate=excluded.bitrate,lossless=excluded.lossless,"
        "bits=excluded.bits,clipping=excluded.clipping,silence=excluded.silence,absmean=excluded.absmean,absmax=excluded.absmax,"
        "maxfreq=excluded.maxfreq,clicks=excluded.clicks,transcode=excluded.transcode,rating=excluded.rating,spectrum=excluded.spectrum,"
        "fp=excluded.fp,chroma=excluded.chroma RETURNING id";
    void store(Stmt& s, Track& t) {
        const Quality& q = t.q;
        int c = 1;
        s.bind(c++, t.path); s.bind(c++, t.size); s.bind(c++, t.mtime); s.bind(c++, (int64_t)kEngineVersion);
        s.bind(c++, t.format); s.bind(c++, t.error);
        for (const std::string* p : {&t.tags.artist, &t.tags.title, &t.tags.album, &t.tags.year, &t.tags.track, &t.tags.genre, &t.tags.comment}) s.bind(c++, *p);
        s.bind(c++, q.duration); s.bind(c++, (int64_t)q.sampleRate); s.bind(c++, (int64_t)q.channels); s.bind(c++, (int64_t)q.bitrate);
        s.bind(c++, (int64_t)q.lossless); s.bind(c++, (int64_t)q.bits); s.bind(c++, (double)q.clipping); s.bind(c++, (double)q.silence);
        s.bind(c++, (double)q.absMean); s.bind(c++, (double)q.absMax); s.bind(c++, (double)q.maxFreq); s.bind(c++, (int64_t)q.clicks);
        s.bind(c++, (int64_t)q.transcode); s.bind(c++, (double)q.rating);
        s.blob(c++, q.spectrum.data(), q.spectrum.size()); s.blob(c++, t.fp.data(), t.fp.size() * 4); s.blob(c++, t.chroma.data(), t.chroma.size());
        if (s.step()) t.id = s.i(0);
        while (s.step()) {}
        s.reset();
    }

    std::vector<Track> list(const tt_root* roots, int32_t count, tt_progress cb, void* ctx) {
        // Files are identified by device and inode: overlapping folders and hard links count once.
        std::vector<Track> out;
        std::set<std::pair<uint64_t, uint64_t>> seen;
        // The most specific folder decides the group.
        std::vector<tt_root> r(roots, roots + count);
        std::stable_sort(r.begin(), r.end(), [](const tt_root& a, const tt_root& b) { return strlen(a.path) > strlen(b.path); });
        auto add = [&](const std::string& p, int group) {
            size_t s = p.find_last_of("/\\");
            if (p.compare(s == std::string::npos ? 0 : s + 1, 1, ".") == 0 || !isAudioExtension(extensionOf(p))) return;
            FileInfo i;
            if (!fileInfo(p, i) || !i.regular || i.size == 0 || !seen.insert({i.device, i.inode}).second) return;
            Track t; t.path = p; t.size = i.size; t.mtime = i.mtime; t.group = group;
            out.push_back(std::move(t));
            if (cb && out.size() % 200 == 0) cb(ctx, 0, (int64_t)out.size(), 0, out.back().path.c_str());
        };
        for (const tt_root& root : r) {
            std::error_code ec;
            // Absolute paths: the cache must not depend on the current directory.
            fs::path p = fs::absolute(u8(root.path), ec).lexically_normal();
            if (!fs::is_directory(p, ec)) { add(str(p), root.group); continue; }
            fs::recursive_directory_iterator it(p, fs::directory_options::skip_permission_denied, ec), end;
            while (!ec && it != end && !cancel) {
                std::error_code e2;
                if (it->is_directory(e2) && str(it->path().filename()).starts_with(".")) it.disable_recursion_pending();
                else add(str(it->path()), root.group);
                it.increment(ec);
            }
        }
        std::sort(out.begin(), out.end(), [](const Track& a, const Track& b) { return a.path < b.path; });
        return out;
    }

    static tt_track toC(const Track& t, bool ready) {
        const Quality& q = t.q;
        tt_track c{};
        c.id = t.id; c.size = t.size; c.mtime = t.mtime; c.path = t.path.c_str(); c.format = t.format.c_str(); c.error = t.error.c_str();
        c.artist = t.tags.artist.c_str(); c.title = t.tags.title.c_str(); c.album = t.tags.album.c_str(); c.year = t.tags.year.c_str();
        c.track = t.tags.track.c_str(); c.genre = t.tags.genre.c_str(); c.comment = t.tags.comment.c_str();
        c.duration = q.duration; c.sample_rate = q.sampleRate; c.channels = q.channels; c.bitrate = q.bitrate; c.bits = q.bits;
        c.clicks = q.clicks; c.group = t.group; c.clipping = q.clipping; c.silence = q.silence; c.abs_mean = q.absMean;
        c.abs_max = q.absMax; c.max_freq = q.maxFreq; c.rating = q.rating; c.lossless = q.lossless; c.transcode = q.transcode; c.origin = q.origin; c.ready = ready;
        std::copy(q.spectrum.begin(), q.spectrum.end(), c.spectrum);
        return c;
    }
    static tt_pair toC(const Pair& p) { return {p.a, p.b, p.content, p.precise, p.tags, p.speed, p.offset, p.repitched}; }
    static Track light(const Track& t, bool ready) {
        Track o; o.path = t.path; o.size = t.size; o.mtime = t.mtime; o.group = t.group;
        if (ready) { o.id = t.id; o.format = t.format; o.error = t.error; o.tags = t.tags; o.q = t.q; }
        return o;
    }
    MatchOptions matchOptions(const tt_options* o) const {
        MatchOptions m;
        m.useContent = o->use_content; m.usePrecise = o->use_precise; m.useTags = o->use_tags; m.useDuration = o->use_duration; m.useSpeed = o->use_speed;
        m.content = o->content; m.precise = o->precise; m.tags = o->tags; m.durationPct = o->duration_pct; m.threads = o->threads;
        return m;
    }
    IgnoreTest ignoreTest() {
        auto ign = std::make_shared<std::unordered_set<std::pair<int64_t, int64_t>, IdPairHash>>();
        std::lock_guard<std::mutex> l(dbLock);
        Stmt s(db, "SELECT a,b FROM ignores");
        while (s.step()) ign->insert({s.i(0), s.i(1)});
        if (ign->empty()) return {};
        return [ign](int64_t a, int64_t b) { return ign->count({std::min(a, b), std::max(a, b)}) > 0; };
    }
    /// Compares the songs analysed so far and hands the results out. A ready track is no longer written to.
    void publish(const std::vector<std::atomic<uint8_t>>& ready, const tt_options* o, bool compare) {
        std::vector<Track> some, all;
        std::vector<int> at;
        std::vector<uint8_t> is(tracks.size());
        all.reserve(tracks.size());
        for (size_t i = 0; i < tracks.size(); i++) {
            is[i] = ready[i].load(std::memory_order_acquire);
            all.push_back(light(tracks[i], is[i]));
            if (is[i] && compare) { some.push_back(tracks[i]); at.push_back((int)i); }
        }
        std::vector<Pair> found;
        if (compare) {
            MatchOptions m = matchOptions(o);
            m.threads = std::min(2, m.threads > 0 ? m.threads : 2);        // the analysis keeps most of the cores
            found = findPairs(some, m, ignoreTest(), stopPartial, {});
            if (stopPartial) return;                                      // incomplete: never shown
            for (Pair& p : found) { p.a = at[(size_t)p.a]; p.b = at[(size_t)p.b]; }
        }
        std::vector<tt_track> ct; ct.reserve(all.size());
        for (size_t i = 0; i < all.size(); i++) ct.push_back(toC(all[i], is[i]));
        std::vector<tt_pair> cp; cp.reserve(found.size());
        for (const Pair& p : found) cp.push_back(toC(p));
        // Moving a vector leaves its elements, and the strings the C view points to, where they are.
        { std::lock_guard<std::mutex> l(shownLock); shown = std::move(all); shownPairs = std::move(found); }
        partial(partialCtx, ct.data(), (int32_t)ct.size(), cp.data(), (int32_t)cp.size());
    }

    bool run(const tt_root* roots, int32_t count, const tt_options* o, tt_progress cb, void* ctx, bool compare) {
        cancel = false; stopPartial = false;
        { std::lock_guard<std::mutex> l(shownLock); shown.clear(); shownPairs.clear(); }
        cTracks.clear(); cPairs.clear(); cRows.clear(); pairs.clear(); tracks.clear();
        if (cb) cb(ctx, 0, 0, 0, "");
        tracks = list(roots, count, cb, ctx);
        std::vector<size_t> todo;
        std::vector<std::atomic<uint8_t>> ready(tracks.size());
        {
            std::lock_guard<std::mutex> l(dbLock);
            Stmt s(db, kSelect);
            for (size_t i = 0; i < tracks.size() && !cancel; i++) { if (load(s, tracks[i])) ready[i] = 1; else todo.push_back(i); }
        }
        const int64_t total = (int64_t)tracks.size(), cached = total - (int64_t)todo.size();
        std::atomic<int64_t> done{cached};
        if (cb) cb(ctx, 1, cached, total, "");
        std::mutex saveLock;
        std::vector<size_t> pending;
        std::string failure;
        auto saved = std::chrono::steady_clock::now();
        auto save = [&](bool force) {          // caller holds saveLock
            if (pending.empty() || (!force && pending.size() < 64 && std::chrono::steady_clock::now() - saved < std::chrono::seconds(1))) return;
            std::lock_guard<std::mutex> l(dbLock);
            try {
                exec("BEGIN");
                Stmt s(db, kStore);
                for (size_t i : pending) store(s, tracks[i]);
                exec("COMMIT");
            } catch (const std::exception& e) { failure = e.what(); sqlite3_exec(db, "ROLLBACK", nullptr, nullptr, nullptr); }
            // Only now the tracks have their id and may be shown.
            for (size_t i : pending) ready[i].store(1, std::memory_order_release);
            pending.clear(); saved = std::chrono::steady_clock::now();
        };
        // Partial results: rarer as the comparison gets longer, so that it stays a small part of the work.
        std::mutex waitLock; std::condition_variable wake; bool over = false;
        std::thread watcher;
        if (partial && !todo.empty()) watcher = std::thread([&] {
            using clock = std::chrono::steady_clock;
            size_t last = 0;
            auto pause = std::chrono::duration<double>(0.3);
            std::unique_lock<std::mutex> l(waitLock);
            while (!wake.wait_for(l, pause, [&] { return over; })) {
                size_t n = 0; for (auto& x : ready) n += x.load(std::memory_order_relaxed);
                if (n == last || cancel) continue;
                last = n; l.unlock();
                auto t = clock::now();
                try { publish(ready, o, compare); } catch (const std::exception& e) { fprintf(stderr, "twintune: %s\n", e.what()); }
                pause = std::max(std::chrono::duration<double>(1.5), 4 * std::chrono::duration<double>(clock::now() - t));
                l.lock();
            }
        });
        parallelFor(todo.size(), o->threads, [&](size_t k) {
            if (cancel) return;
            Track& t = tracks[todo[k]];
            analyseTrack(t, cancel);
            if (cancel) return;
            int64_t n = ++done;
            std::lock_guard<std::mutex> l(saveLock);
            pending.push_back(todo[k]);
            save(false);
            if (cb) cb(ctx, 1, n, total, t.path.c_str());
        });
        if (watcher.joinable()) {
            { std::lock_guard<std::mutex> l(waitLock); over = true; }
            stopPartial = true; wake.notify_all(); watcher.join();
        }
        { std::lock_guard<std::mutex> l(saveLock); save(true); }
        { std::lock_guard<std::mutex> l(dbLock); sqlite3_exec(db, "PRAGMA wal_checkpoint(TRUNCATE)", nullptr, nullptr, nullptr); }
        if (!failure.empty()) fprintf(stderr, "twintune: cache not saved: %s\n", failure.c_str());
        if (cancel) { tracks.clear(); return false; }

        if (compare) {
            MatchOptions m = matchOptions(o);
            IgnoreTest test = ignoreTest();
            std::mutex pl; double told = -1;
            if (cb) cb(ctx, 2, 0, 1000, "");
            pairs = findPairs(tracks, m, test, cancel, [&](double f) {
                std::lock_guard<std::mutex> l(pl);
                if (cb && f > told + 0.002) { told = f; cb(ctx, 2, (int64_t)(f * 1000), 1000, ""); }
            });
            if (cancel) { tracks.clear(); pairs.clear(); return false; }
            for (const Pair& p : pairs) cPairs.push_back(toC(p));
            for (const GroupRow& g : groupPairs(tracks, pairs, m.useTags)) cRows.push_back({g.group, g.track, g.pair});
        }
        cTracks.reserve(tracks.size());
        for (Track& t : tracks) {
            t.fp = {}; t.chroma = {};          // not needed any more
            cTracks.push_back(toC(t, true));
        }
        { std::lock_guard<std::mutex> l(shownLock); shown = tracks; shownPairs = pairs; }
        return true;
    }
    int32_t guarded(const tt_root* r, int32_t n, const tt_options* o, tt_progress cb, void* ctx, bool compare) {
        try { return run(r, n, o, cb, ctx, compare); }
        catch (const std::exception& e) { fprintf(stderr, "twintune: %s\n", e.what()); cTracks.clear(); cPairs.clear(); cRows.clear(); return 0; }
    }
    void sql(const char* q, std::initializer_list<int64_t> args = {}) {
        std::lock_guard<std::mutex> l(dbLock);
        try { Stmt s(db, q); int i = 1; for (int64_t a : args) s.bind(i++, a); s.step(); }
        catch (const std::exception& e) { fprintf(stderr, "twintune: %s\n", e.what()); }
    }
};

extern "C" {

tt_engine* tt_open(const char* file, char* error, int32_t size) {
    auto e = std::make_unique<tt_engine>();
    try { e->open(file); return e.release(); }
    catch (const std::exception& x) { copyError(error, size, x.what()); return nullptr; }
}
void tt_close(tt_engine* e) { delete e; }
void tt_default_options(tt_options* o) {
    MatchOptions m;
    *o = {m.useContent, m.usePrecise, m.useTags, m.useDuration, m.useSpeed, m.content, m.precise, m.tags, m.durationPct, 0};
}
int32_t tt_scan(tt_engine* e, const tt_root* r, int32_t n, const tt_options* o, tt_progress cb, void* ctx) { return e->guarded(r, n, o, cb, ctx, true); }
int32_t tt_analyse(tt_engine* e, const tt_root* r, int32_t n, const tt_options* o, tt_progress cb, void* ctx) { return e->guarded(r, n, o, cb, ctx, false); }
void tt_cancel(tt_engine* e) { e->cancel = true; e->stopPartial = true; }
void tt_set_partial(tt_engine* e, tt_partial f, void* ctx) { e->partial = f; e->partialCtx = ctx; }

int32_t tt_track_count(const tt_engine* e) { return (int32_t)e->cTracks.size(); }
const tt_track* tt_tracks(const tt_engine* e) { return e->cTracks.data(); }
int32_t tt_pair_count(const tt_engine* e) { return (int32_t)e->cPairs.size(); }
const tt_pair* tt_pairs(const tt_engine* e) { return e->cPairs.data(); }
int32_t tt_row_count(const tt_engine* e) { return (int32_t)e->cRows.size(); }
const tt_row* tt_rows(const tt_engine* e) { return e->cRows.data(); }

void tt_ignore(tt_engine* e, int64_t a, int64_t b) { if (a != b) e->sql("INSERT OR IGNORE INTO ignores VALUES(?,?)", {std::min(a, b), std::max(a, b)}); }
int64_t tt_ignore_count(tt_engine* e) { return e->scalar("SELECT count(*) FROM ignores"); }
void tt_clear_ignores(tt_engine* e) { e->sql("DELETE FROM ignores"); }
int64_t tt_cache_count(tt_engine* e) { return e->scalar("SELECT count(*) FROM files WHERE version>0"); }
int64_t tt_cache_bytes(tt_engine* e) { return e->scalar("SELECT (SELECT page_count FROM pragma_page_count())*(SELECT page_size FROM pragma_page_size())"); }
void tt_clear_cache(tt_engine* e) {
    // Rows survive as empty shells only when an ignored pair still refers to them.
    e->sql("DELETE FROM files WHERE id NOT IN (SELECT a FROM ignores UNION SELECT b FROM ignores)");
    e->sql("UPDATE files SET version=0, fp=NULL, chroma=NULL, spectrum=NULL");
    e->sql("VACUUM");
}
int64_t tt_prune_cache(tt_engine* e) {
    std::vector<int64_t> gone;
    std::lock_guard<std::mutex> l(e->dbLock);
    try {
        {
            Stmt s(e->db, "SELECT id,path FROM files");
            while (s.step()) {
                // Folder missing too: probably an unplugged disk, keep the entry.
                std::error_code ec; fs::path p = u8(s.s(1));
                if (!fs::exists(p, ec) && !ec && fs::exists(p.parent_path(), ec)) gone.push_back(s.i(0));
            }
        }
        e->exec("BEGIN");
        {
            Stmt d(e->db, "DELETE FROM files WHERE id=?");
            for (int64_t id : gone) { d.bind(1, id); d.step(); d.reset(); }
        }
        e->exec("DELETE FROM ignores WHERE a NOT IN (SELECT id FROM files) OR b NOT IN (SELECT id FROM files)");
        e->exec("COMMIT; VACUUM;");
    } catch (const std::exception& x) { fprintf(stderr, "twintune: %s\n", x.what()); sqlite3_exec(e->db, "ROLLBACK", nullptr, nullptr, nullptr); return 0; }
    return (int64_t)gone.size();
}
void tt_file_moved(tt_engine* e, const char* from, const char* to) {
    std::lock_guard<std::mutex> l(e->dbLock);
    try { Stmt s(e->db, "UPDATE OR REPLACE files SET path=? WHERE path=?"); s.bind(1, std::string(to)).bind(2, std::string(from)); s.step(); }
    catch (const std::exception& x) { fprintf(stderr, "twintune: %s\n", x.what()); }
}
int32_t tt_unchanged(const tt_track* t) { FileInfo i; return fileInfo(t->path, i) && i.regular && i.size == t->size && i.mtime == t->mtime; }

int32_t tt_automark(tt_engine* e, const tt_automark_options* o, const uint8_t* skip, uint8_t* marks, int32_t count) {
    AutomarkOptions a;
    a.content = o->content; a.precise = o->precise; a.tags = o->tags;
    for (int i = 0; i < o->folder_count; i++) a.folders.push_back(o->folders[i]);
    for (int i = 0; i < o->format_count; i++) a.formats.push_back(o->formats[i]);
    a.priorities.assign(o->priorities, o->priorities + o->priority_count);
    std::lock_guard<std::mutex> l(e->shownLock);
    if ((size_t)count != e->shown.size()) return 0;
    std::vector<Pair> live;
    for (const Pair& p : e->shownPairs) if (!skip || (!skip[p.a] && !skip[p.b])) live.push_back(p);
    auto m = automark(e->shown, live, a);
    std::copy(m.begin(), m.end(), marks);
    return 1;
}

int32_t tt_write_tags(tt_engine* e, int64_t id, const char* path, const char* const v[7], char* error, int32_t size) {
    Tags t{v[0], v[1], v[2], v[3], v[4], v[5], v[6]};
    std::string err;
    if (!writeTags(path, t, err)) { copyError(error, size, err); return 0; }
    // The audio is unchanged: refresh the cache row instead of analysing the file again.
    FileInfo i;
    if (!fileInfo(path, i)) return 1;
    std::lock_guard<std::mutex> l(e->dbLock);
    try {
        Stmt s(e->db, "UPDATE files SET size=?,mtime=?,artist=?,title=?,album=?,year=?,track=?,genre=?,comment=? WHERE id=?");
        s.bind(1, i.size).bind(2, i.mtime).bind(3, t.artist).bind(4, t.title).bind(5, t.album).bind(6, t.year).bind(7, t.track).bind(8, t.genre).bind(9, t.comment).bind(10, id);
        s.step();
    } catch (const std::exception& x) { fprintf(stderr, "twintune: %s\n", x.what()); }
    return 1;
}

float* tt_spectrogram(const char* path, int32_t fft, int32_t width, int32_t* w, int32_t* h, int32_t* rate, double* dur, char* error, int32_t size) {
    Spectrogram s; std::string err;
    if (!buildSpectrogram(path, fft, width, s, err)) { copyError(error, size, err); return nullptr; }
    float* p = (float*)malloc(s.db.size() * sizeof(float));
    if (!p) return nullptr;
    memcpy(p, s.db.data(), s.db.size() * sizeof(float));
    *w = s.width; *h = s.height; *rate = s.rate; *dur = s.duration;
    return p;
}
void tt_free(void* p) { free(p); }
int32_t tt_has_ffmpeg(void) { return !findFfmpeg().empty(); }

}  // extern "C"
