// twintune command line. SPDX-License-Identifier: MIT
#include "twintune.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <shellapi.h>
#endif

static void usage() {
    puts("twintune - finds duplicate and similar songs\n\n"
         "  twintune scan    [options] FOLDER...   find duplicates\n"
         "  twintune analyse [options] FOLDER...   quality report\n"
         "  twintune ignore  ID ID                 never report this pair again\n"
         "  twintune cache   [--prune|--clear]     cache size and maintenance\n\n"
         "  --cache FILE       cache file (default ./twintune-cache.db)\n"
         "  --precise N|off    same recording, threshold % (default 65)\n"
         "  --content N|off    similar music, threshold % (default 85)\n"
         "  --tags N|off       artist and title, threshold % (default off)\n"
         "  --speed on|off     same recording at another speed or key (default on)\n"
         "  --duration N|off   maximum length difference % (default 20)\n"
         "  --separate         do not compare files inside the same FOLDER\n"
         "  --threads N        --json   --quiet\n\n"
         "This tool never modifies or deletes music files.");
}

static void json(const char* s) {
    putchar('"');
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { putchar('\\'); putchar(c); } else if (c < 32) printf("\\u%04x", c); else putchar(c);
    }
    putchar('"');
}

static bool quiet = false;
static void progress(void*, int32_t stage, int64_t done, int64_t total, const char*) {
    static const char* names[] = {"listing", "analysing", "comparing"};
    if (!quiet) { fprintf(stderr, "\r%-10s %lld/%lld      ", names[stage], (long long)done, (long long)total); fflush(stderr); }
}

// Speed or key of the listed song compared with its reference.
static std::string played(const tt_pair& p, int32_t track) {
    if (p.repitched) return "OTHER KEY  ";
    if (p.speed == 1) return "";
    char s[32]; snprintf(s, sizeof s, "SPEED %+.1f%%  ", ((p.b == track ? p.speed : 1 / p.speed) - 1) * 100); return s;
}
static void trackJson(const tt_track& t) {
    printf("{\"id\":%lld,\"path\":", (long long)t.id); json(t.path);
    printf(",\"artist\":"); json(t.artist); printf(",\"title\":"); json(t.title); printf(",\"format\":"); json(t.format); printf(",\"error\":"); json(t.error);
    printf(",\"duration\":%.2f,\"bitrate\":%d,\"sampleRate\":%d,\"bits\":%d,\"maxFreq\":%.0f,\"clipping\":%.4f,\"silence\":%.2f,\"clicks\":%d,\"transcode\":%s,\"origin\":%d,\"rating\":%.1f,\"size\":%lld}",
           t.duration, t.bitrate, t.sample_rate, t.bits, t.max_freq, t.clipping, t.silence, t.clicks, t.transcode ? "true" : "false", t.origin, t.rating, (long long)t.size);
}

static int run(const std::vector<std::string>& a) {
    if (a.size() < 2 || a[1] == "-h" || a[1] == "--help") { usage(); return a.size() < 2 ? 2 : 0; }
    std::string cmd = a[1], cache = "twintune-cache.db";
    tt_options o; tt_default_options(&o);
    bool asJson = false, separate = false, prune = false, clear = false;
    std::vector<std::string> pos;
    for (size_t i = 2; i < a.size(); i++) {
        const std::string& x = a[i];
        auto value = [&]() -> std::string { if (i + 1 >= a.size()) { fprintf(stderr, "%s needs a value\n", x.c_str()); exit(2); } return a[++i]; };
        auto level = [&](int32_t& on, float& v) { std::string s = value(); on = s != "off"; if (on) { char* e; v = strtof(s.c_str(), &e); if (*e || e == s.c_str() || !(v >= 0 && v <= 100)) { fprintf(stderr, "%s: 0-100 or off\n", x.c_str()); exit(2); } } };
        if (x == "--cache") cache = value();
        else if (x == "--precise") level(o.use_precise, o.precise);
        else if (x == "--content") level(o.use_content, o.content);
        else if (x == "--tags") level(o.use_tags, o.tags);
        else if (x == "--speed") { if (++i < a.size()) o.use_speed = a[i] != "off"; }
        else if (x == "--duration") level(o.use_duration, o.duration_pct);
        else if (x == "--threads") o.threads = atoi(value().c_str());
        else if (x == "--json") asJson = true;
        else if (x == "--quiet") quiet = true;
        else if (x == "--separate") separate = true;
        else if (x == "--prune") prune = true;
        else if (x == "--clear") clear = true;
        else if (x.starts_with("--")) { fprintf(stderr, "unknown option %s\n", x.c_str()); return 2; }
        else pos.push_back(x);
    }
    char err[512] = "";
    tt_engine* e = tt_open(cache.c_str(), err, sizeof err);
    if (!e) { fprintf(stderr, "cannot open the cache: %s\n", err); return 1; }
    int rc = 0;
    if (cmd == "ignore" && pos.size() == 2) tt_ignore(e, atoll(pos[0].c_str()), atoll(pos[1].c_str()));
    else if (cmd == "cache") {
        if (prune) printf("removed %lld missing files\n", (long long)tt_prune_cache(e));
        if (clear) tt_clear_cache(e);
        printf("%lld files, %.1f MB, %lld ignored pairs\n", (long long)tt_cache_count(e), (double)tt_cache_bytes(e) / 1e6, (long long)tt_ignore_count(e));
    } else if ((cmd == "scan" || cmd == "analyse") && !pos.empty()) {
        std::vector<tt_root> r;
        for (size_t i = 0; i < pos.size(); i++) r.push_back({pos[i].c_str(), separate ? (int32_t)i + 1 : 0});
        bool scan = cmd == "scan";
        if (!(scan ? tt_scan : tt_analyse)(e, r.data(), (int32_t)r.size(), &o, progress, nullptr)) rc = 1;
        if (!quiet) fputs("\n", stderr);
        const tt_track* t = tt_tracks(e);
        if (!scan) {
            if (asJson) putchar('[');
            for (int i = 0; i < tt_track_count(e); i++) {
                if (asJson) { if (i) putchar(','); trackJson(t[i]); }
                else if (*t[i].error) printf("ERROR  %s: %s\n", t[i].path, t[i].error);
                else printf("%4.1f  %-5s %5d kbit/s  %5.1f kHz  clip %.3f%%%s  %s\n", t[i].rating, t[i].format, t[i].bitrate, t[i].max_freq / 1000, t[i].clipping, t[i].transcode ? "  LOSSY SOURCE?" : "", t[i].path);
            }
            if (asJson) puts("]");
        } else {
            const tt_row* w = tt_rows(e); const tt_pair* p = tt_pairs(e);
            int n = tt_row_count(e);
            auto pct = [](float v) { return v < 0 ? std::string("  - ") : std::to_string((int)(v + 0.5f)) + "%"; };
            if (asJson) putchar('[');
            for (int i = 0; i < n; i++) {
                const tt_track& x = t[w[i].track];
                if (asJson) {
                    if (w[i].pair < 0) { printf("%s{\"reference\":", i ? "," : ""); trackJson(x); printf(",\"matches\":["); }
                    else { const tt_pair& q = p[w[i].pair]; if (w[i - 1].pair >= 0) putchar(','); printf("{\"precise\":%.1f,\"content\":%.1f,\"tags\":%.1f,\"speed\":%.4f,\"offset\":%.2f,\"otherKey\":%s,\"track\":", q.precise, q.content, q.tags, q.speed, q.offset, q.repitched ? "true" : "false"); trackJson(x); putchar('}'); }
                    if (i + 1 == n || w[i + 1].pair < 0) printf("]}");
                } else if (w[i].pair < 0) printf("\n[%lld] %s\n", (long long)x.id, x.path);
                else { const tt_pair& q = p[w[i].pair]; printf("   precise %4s  content %4s  tags %4s  rating %4.1f  %s[%lld] %s\n", pct(q.precise).c_str(), pct(q.content).c_str(), pct(q.tags).c_str(), x.rating, played(q, w[i].track).c_str(), (long long)x.id, x.path); }
            }
            if (asJson) puts("]"); else fprintf(stderr, "%d files, %d similar pairs\n", tt_track_count(e), tt_pair_count(e));
        }
    } else { usage(); rc = 2; }
    tt_close(e);
    return rc;
}

#ifdef _WIN32
int main() {
    SetConsoleOutputCP(CP_UTF8);
    int n = 0;
    LPWSTR* w = CommandLineToArgvW(GetCommandLineW(), &n);
    std::vector<std::string> a;
    for (int i = 0; i < n; i++) {
        int len = WideCharToMultiByte(CP_UTF8, 0, w[i], -1, nullptr, 0, nullptr, nullptr);
        std::string s((size_t)len, '\0');
        WideCharToMultiByte(CP_UTF8, 0, w[i], -1, s.data(), len, nullptr, nullptr);
        s.resize((size_t)len - 1);
        a.push_back(s);
    }
    LocalFree(w);
    return run(a);
}
#else
int main(int argc, char** argv) { return run(std::vector<std::string>(argv, argv + argc)); }
#endif
