// Engine tests that need no audio files. SPDX-License-Identifier: MIT
#include <sqlite3.h>
#include <cstdlib>
#include <filesystem>
#include <random>
#include "core.hpp"
#include "simd.hpp"
#include "twintune.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <random>
#include <thread>
using namespace tt;
static int failed = 0;
#define CHECK(x) do { if (!(x)) { failed++; printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #x); } } while (0)

static std::mt19937 rng(42);
static Track randomTrack(int64_t id, size_t frames) {
    Track t; t.id = id; t.path = "/m/" + std::to_string(id) + ".mp3"; t.q.duration = (double)frames * kHop / kAnalysisRate;
    for (size_t i = 0; i < frames; i++) t.fp.push_back((uint32_t)rng() | 1);
    for (size_t i = 0; i < frames / kChromaPool * 6; i++) t.chroma.push_back((uint8_t)rng());
    return t;
}
static Track degrade(const Track& s, int64_t id, double ber, int shift) {
    Track t = s; t.id = id; t.path = "/n/" + std::to_string(id) + ".mp3";
    t.fp.assign(s.fp.begin() + shift, s.fp.end());
    std::bernoulli_distribution flip(ber);
    for (uint32_t& w : t.fp) for (int b = 0; b < 32; b++) if (flip(rng)) w ^= 1u << b;
    return t;
}

// Partial results: every index and score must agree with the final ones, whatever else is called meanwhile.
static void partialResults(const char* folder) {
    struct Seen { std::vector<std::string> paths; std::vector<int> ready; std::vector<tt_pair> pairs; };
    struct Box { std::mutex m; std::vector<Seen> all; } box;
    char err[256] = "";
    tt_engine* e = tt_open(":memory:", err, sizeof err);
    tt_set_partial(e, [](void* c, const tt_track* t, int32_t n, const tt_pair* p, int32_t m) {
        Seen s; for (int i = 0; i < n; i++) { s.paths.push_back(t[i].path); s.ready.push_back(t[i].ready); if (t[i].ready) CHECK(t[i].id > 0 && t[i].duration > 0); }
        s.pairs.assign(p, p + m);
        Box& b = *(Box*)c; std::lock_guard<std::mutex> l(b.m); b.all.push_back(std::move(s));
    }, &box);
    tt_options o; tt_default_options(&o);
    std::atomic<bool> over{false};
    std::thread other([&] {
        const int32_t pr[] = {2}; tt_automark_options a{75, -1, -1, nullptr, 0, nullptr, 0, pr, 1};
        while (!over) {
            size_t n = 0; { std::lock_guard<std::mutex> l(box.m); if (!box.all.empty()) n = box.all.back().paths.size(); }
            std::vector<uint8_t> marks(n + 1);
            if (n) CHECK(tt_automark(e, &a, nullptr, marks.data(), (int32_t)n) == 1);
            CHECK(tt_automark(e, &a, nullptr, marks.data(), (int32_t)n + 1) == 0);
            tt_ignore(e, 1000001, 1000002);
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
    });
    tt_root r{folder, 0};
    CHECK(tt_scan(e, &r, 1, &o, nullptr, nullptr) == 1);
    over = true; other.join();
    std::map<std::pair<int, int>, tt_pair> last;
    for (int i = 0; i < tt_pair_count(e); i++) { const tt_pair& p = tt_pairs(e)[i]; last[{p.a, p.b}] = p; }
    size_t most = 0;
    for (const Seen& s : box.all) {
        CHECK((int)s.paths.size() == tt_track_count(e));
        for (size_t i = 0; i < s.paths.size(); i++) CHECK(s.paths[i] == tt_tracks(e)[i].path);
        size_t both = 0;
        for (auto& [k, p] : last) both += s.ready[(size_t)k.first] && s.ready[(size_t)k.second];
        CHECK(s.pairs.size() == both);                 // nothing missing among the songs analysed so far
        for (const tt_pair& p : s.pairs) { auto it = last.find({p.a, p.b}); CHECK(it != last.end() && it->second.precise == p.precise && it->second.content == p.content && it->second.tags == p.tags); }
        most = std::max(most, s.pairs.size());
    }
    printf("partial: %zu updates, up to %zu of %zu pairs before the end\n", box.all.size(), most, last.size());
    tt_close(e);
}

int main(int argc, char** argv) {
    if (argc > 2 && !strcmp(argv[1], "partial")) { partialResults(argv[2]); printf(failed ? "%d checks FAILED\n" : "all checks passed\n", failed); return failed != 0; }
    // FFT against a direct DFT
    {
        const int n = 256; RealFFT f(n); std::vector<float> x(n), p(n / 2 + 1);
        for (float& v : x) v = (float)((int)(rng() % 2001) - 1000) / 1000;
        f.power(x.data(), p.data());
        double worst = 0;
        for (int k = 0; k <= n / 2; k++) {
            double re = 0, im = 0;
            for (int i = 0; i < n; i++) { re += x[(size_t)i] * std::cos(2 * M_PI * k * i / n); im -= x[(size_t)i] * std::sin(2 * M_PI * k * i / n); }
            worst = std::max(worst, std::fabs(re * re + im * im - p[(size_t)k]));
        }
        CHECK(worst < 0.01);
    }
    // Resampler: pass band kept, alias removed, block size irrelevant
    for (int rate : {8000, 22050, 44100, 48000, 96000}) {
        auto level = [&](double hz, size_t block) {
            std::vector<float> in((size_t)rate * 2), out;
            for (size_t i = 0; i < in.size(); i++) in[i] = (float)std::sin(2 * M_PI * hz * (double)i / rate);
            Resampler r(rate, kAnalysisRate);
            for (size_t i = 0; i < in.size(); i += block) r.push(&in[i], std::min(block, in.size() - i), out);
            r.flush(out);
            CHECK(std::abs((int)out.size() - 2 * kAnalysisRate) < 40);
            double s = 0; for (size_t i = 1000; i + 1000 < out.size(); i++) s += out[i] * out[i];
            return std::sqrt(2 * s / (double)(out.size() - 2000));
        };
        CHECK(std::fabs(level(1000, 4096) - 1) < 0.01);
        CHECK(std::fabs(level(1000, 333) - level(1000, 100000)) < 1e-4);
        if (rate > 20000) CHECK(level(7000, 4096) < 0.01);
    }
    // SIMD kernels against scalar
    {
        std::vector<uint32_t> a(103), b(103); uint32_t e, v, e2 = 0, v2 = 0;
        for (size_t i = 0; i < 103; i++) { a[i] = rng() % 7 ? (uint32_t)rng() : 0; b[i] = rng() % 7 ? (uint32_t)rng() : 0; if (a[i] && b[i]) { v2++; e2 += (uint32_t)std::popcount(a[i] ^ b[i]); } }
        hamming(a.data(), b.data(), 103, e, v); CHECK(e == e2 && v == v2);
        std::vector<int8_t> x(144), y(144); int32_t s = 0;
        for (size_t i = 0; i < 144; i++) { x[i] = (int8_t)(rng() % 255 - 127); y[i] = (int8_t)(rng() % 255 - 127); s += x[i] * y[i]; }
        CHECK(dotI8(x.data(), y.data(), 144) == s);
    }
    // Precise: identical, noisy, shifted, unrelated
    {
        Track a = randomTrack(1, 1200);
        CHECK(preciseScore(a, a, 0) > 99.9f);
        Track n = degrade(a, 2, 0.1, 30);
        CHECK(preciseScore(a, n, 30) > 80);
        CHECK(preciseScore(n, a, -30) > 80);
        CHECK(preciseScore(a, randomTrack(3, 1200), 0) < 5);
        Track empty; CHECK(preciseScore(a, empty, 0) == 0);
    }
    // Same recording at another speed or key: the fingerprint is stretched and its bits move
    {
        Track a = randomTrack(1, 1500);
        auto played = [&](double speed, int shift) {
            Track b; b.id = 2; b.q.duration = a.q.duration / speed;
            for (size_t j = 0; (double)j * speed < 1500; j++) {
                uint32_t w = a.fp[std::min<size_t>(1499, (size_t)std::lround((double)j * speed))];
                w = shift > 0 ? w << shift | (uint32_t)rng() % (1u << shift) : shift < 0 ? w >> -shift | (uint32_t)rng() << (32 + shift) : w;
                for (int k = 0; k < 32; k++) if (rng() % 5 == 0) w ^= 1u << k;
                b.fp.push_back(w | 1);
            }
            return b;
        };
        for (auto [s, d] : {std::pair{1.03, 0}, {0.95, 0}, {1.08, 1}, {0.92, -1}}) {
            SpeedMatch m = speedMatch(a, played(s, d), false);
            CHECK(m.score > 85 && std::fabs(m.speed - s) < 0.001 && std::fabs(m.offset) < 0.5 && !m.repitched);
        }
        SpeedMatch key = speedMatch(a, played(1, 1), false); CHECK(key.score > 85 && key.speed == 1 && key.repitched);
        CHECK(speedMatch(a, played(1, 0), true).score == 0);             // a plain copy is not "another speed"
        CHECK(speedMatch(a, randomTrack(3, 1500), true).score == 0);
        // Never marked for deletion by the automatic choice, however similar.
        std::vector<Track> t{a, a}; t[1].id = 2; t[1].path = "/m/2.mp3"; t[0].q.rating = 9; t[1].q.rating = 5;
        std::vector<Pair> p{{0, 1, 99, 95, 100}}; AutomarkOptions o; o.priorities = {2};
        CHECK((automark(t, p, o) == std::vector<uint8_t>{0, 1}));
        p[0].speed = 1.02f; CHECK((automark(t, p, o) == std::vector<uint8_t>{0, 0}));
    }
    // Re-encoded files: a cliff in the treble far below what the bitrate allows
    {
        auto file = [](double cut, int bitrate) {
            Quality q; q.sampleRate = 44100; q.channels = 2; q.bitrate = bitrate; q.absMax = 1; q.maxFreq = (float)cut;
            for (size_t b = 0; b < kSpectrumBins; b++) q.spectrum[b] = (b + 0.5) * 22050 / kSpectrumBins < cut ? 130 : 20;
            assess(q); return q;
        };
        CHECK(file(16500, 320).origin == 128); CHECK(file(18900, 320).origin == 192);
        CHECK(file(20000, 320).origin == 0); CHECK(file(16500, 128).origin == 0); CHECK(file(18900, 192).origin == 0);
        CHECK(file(16500, 320).rating < file(16500, 128).rating); CHECK(file(16500, 320).transcode && !file(20000, 320).transcode);
    }
    // A cache with the large pages of early versions is rewritten once and keeps its contents
    {
        auto file = (std::filesystem::temp_directory_path() / ("twintune-test-" + std::to_string(std::random_device{}()) + ".db")).string();
        sqlite3* d; sqlite3_open(file.c_str(), &d);
        sqlite3_exec(d, "PRAGMA page_size=16384; PRAGMA journal_mode=WAL; CREATE TABLE ignores(a INTEGER, b INTEGER, PRIMARY KEY(a,b)) WITHOUT ROWID; INSERT INTO ignores VALUES(1,2),(3,4)", nullptr, nullptr, nullptr);
        sqlite3_close(d);
        char err[256] = ""; tt_engine* e = tt_open(file.c_str(), err, sizeof err); CHECK(e && tt_ignore_count(e) == 2); tt_close(e);
        int size = 0; sqlite3_open(file.c_str(), &d);
        sqlite3_exec(d, "PRAGMA page_size", [](void* p, int, char** v, char**) { *(int*)p = atoi(v[0]); return 0; }, &size, nullptr); sqlite3_close(d);
        CHECK(size == 4096);
        std::error_code ec; for (const char* x : {"", "-wal", "-shm"}) std::filesystem::remove(file + x, ec);
    }
    // Tags
    {
        auto mk = [](const char* ar, const char* ti, const char* p = "/x/a.mp3") { Track t; t.tags.artist = ar; t.tags.title = ti; t.path = p; return t; };
        CHECK(tagScore(mk("Beyoncé", "Déjà Vu"), mk("beyonce", "DEJA VU")) == 100);
        CHECK(tagScore(mk("Lucio Battisti", "Il mio canto libero"), mk("", "", "/x/03 - Lucio Battisti - Il mio canto libero.mp3")) == 100);
        CHECK(tagScore(mk("Queen", "Bohemian Rhapsody"), mk("Queen", "Radio Ga Ga")) < 50);
        CHECK(tagScore(mk("Кино", "Группа Крови"), mk("КИНО", "группа крови")) == 100);
        CHECK(tagScore(mk("Jay-Z feat. Alicia Keys", "Empire State"), mk("Jay-Z", "Empire State (feat. Alicia Keys)")) == 100);
        CHECK(tagScore(mk("", "", "/x/"), mk("", "", "/x/")) == 0);
    }
    // Library: planted duplicates are all found, nothing else is; groups, ignore, duration
    {
        std::vector<Track> t;
        for (int i = 0; i < 300; i++) t.push_back(randomTrack(i + 1, 600 + (size_t)(rng() % 900)));
        for (int i = 0; i < 40; i++) t.push_back(degrade(t[(size_t)i], 1000 + i, 0.15, (int)(rng() % 60)));
        std::atomic<bool> stop{false}; MatchOptions o; o.useContent = false;
        auto p = findPairs(t, o, nullptr, stop, nullptr);
        CHECK(p.size() == 40);
        for (auto& x : p) CHECK(x.b == 300 + x.a);
        CHECK(findPairs(t, o, [](int64_t a, int64_t b) { return std::min(a, b) == 1; }, stop, nullptr).size() == 39);
        for (auto& x : t) x.group = 5;
        CHECK(findPairs(t, o, nullptr, stop, nullptr).empty());
        for (auto& x : t) x.group = 0;
        t[300].q.duration *= 3;
        CHECK(findPairs(t, o, nullptr, stop, nullptr).size() == 39);
    }
    // Automark on a chain A-B-C: C is only linked to B, so if B goes C must stay
    {
        std::vector<Track> t(4); for (size_t i = 0; i < 4; i++) { t[i].path = "/f" + std::to_string(i) + "/x.mp3"; t[i].q.rating = 9 - 2 * (float)i; }
        std::vector<Pair> p = {{0, 1, -1, 90, -1}, {1, 2, -1, 90, -1}, {0, 3, -1, 60, -1}};
        AutomarkOptions o; o.priorities = {2};
        CHECK((automark(t, p, o) == std::vector<uint8_t>{0, 1, 0, 0}));
        o.priorities = {0, 2}; o.folders = {"/f1"};
        CHECK((automark(t, p, o) == std::vector<uint8_t>{1, 0, 1, 0}));
        o.precise = -1; CHECK((automark(t, p, o) == std::vector<uint8_t>{0, 0, 0, 0}));
        auto g = groupPairs(t, p);
        size_t rows = 0; for (auto& r : g) rows += r.pair >= 0;
        CHECK(rows == p.size());
        // Random graphs: every marked file keeps a direct, unmarked counterpart
        for (int k = 0; k < 200; k++) {
            std::vector<Track> u(30); for (auto& x : u) { x.path = std::to_string(rng()); x.q.rating = (float)(rng() % 10); }
            std::vector<Pair> q; for (int i = 0; i < 40; i++) { int a = (int)(rng() % 30), b = (int)(rng() % 30); if (a != b) q.push_back({a, b, -1, 95, -1}); }
            o.precise = 70; o.priorities = {2}; o.folders.clear();
            auto m = automark(u, q, o);
            for (int i = 0; i < 30; i++) if (m[(size_t)i]) { bool ok = false; for (auto& e : q) ok |= (e.a == i && !m[(size_t)e.b]) || (e.b == i && !m[(size_t)e.a]); CHECK(ok); }
        }
    }
    // unit_tests tags FILE...: writes tags (modifies the files!) and reads them back
    if (argc > 2 && !strcmp(argv[1], "tags")) for (int i = 2; i < argc; i++) {
        Tags t{"Nuovo Artista \xC3\xA8", "Titolo = \"strano\"; \\ x", "Album", "1999", "7", "Rock", "commento"};
        std::string e; bool ok = writeTags(argv[i], t, e);
        bool same = readTags(argv[i]) == t;
        Tags u = t; u.comment = ""; u.artist = "B";
        bool again = ok && writeTags(argv[i], u, e) && readTags(argv[i]) == u;
        printf("%-10s write %d  reread %d  second edit %d  %s\n", extensionOf(argv[i]).c_str(), ok, same, again, e.c_str());
    }
    // unit_tests bench N: matching speed on a synthetic library
    if (argc > 2 && !strcmp(argv[1], "bench")) {
        size_t n = (size_t)atoi(argv[2]);
        std::vector<Track> t; for (size_t i = 0; i < n; i++) t.push_back(randomTrack((int64_t)i + 1, 900 + rng() % 900));
        for (size_t i = 0; i < n / 20; i++) t.push_back(degrade(t[i], (int64_t)(n + i + 1), 0.12, (int)(rng() % 50)));
        std::atomic<bool> stop{false}; MatchOptions o;
        auto t0 = std::chrono::steady_clock::now();
        auto p = findPairs(t, o, nullptr, stop, nullptr);
        printf("%zu files, %zu planted, %zu pairs found, %.2f s\n", t.size(), n / 20, p.size(), std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    }
    printf(failed ? "%d checks failed\n" : "all checks passed\n", failed);
    return failed != 0;
}
