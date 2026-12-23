// Candidate search and scoring. No method ever compares all files with all files at full
// resolution: each has a cheap index that proposes candidates, which are then verified.
// SPDX-License-Identifier: MIT
#include "core.hpp"
#include "simd.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <numeric>
#include <thread>
#include <unordered_map>
#include <unordered_set>

namespace tt {

// ---- precise: aligned fingerprint comparison -------------------------------

// a[i] is compared with b[i - offset]. The alignment may drift slowly (other pressing, codec
// padding, small edits), so every segment looks for the best shift around the previous one.
float preciseScore(const Track& a, const Track& b, int offset, int* aligned) {
    constexpr int kSeg = 64, kDrift = 2;
    const int na = (int)a.fp.size(), nb = (int)b.fp.size();
    uint32_t va = 0, vb = 0;
    for (uint32_t w : a.fp) va += w != 0;
    for (uint32_t w : b.fp) vb += w != 0;
    if (!va || !vb) return 0;
    uint64_t errors = 0, matched = 0;
    int off = offset;
    for (int i = std::max(0, offset); i < na; i += kSeg) {
        uint32_t bestE = 1, bestV = 0; int bestOff = off;
        double best = 1;
        for (int d = -kDrift; d <= kDrift; d++) {
            int o = off + d, from = std::max(i, o), to = std::min({i + kSeg, na, nb + o});
            if (to - from < 8) continue;
            uint32_t e, v;
            hamming(&a.fp[(size_t)from], &b.fp[(size_t)(from - o)], (size_t)(to - from), e, v);
            double ber = v ? e / (32.0 * v) : 1;
            if (ber < best - (d == 0 ? 0.002 : 0)) { best = ber; bestE = e; bestV = v; bestOff = o; }
        }
        if (best < 0.36) { if (!matched && aligned) *aligned = bestOff; errors += bestE; matched += bestV; off = bestOff; }
        if (i - off >= nb) break;
    }
    if (!matched) return 0;
    double ber = (double)errors / (32.0 * (double)matched);
    double coverage = std::min(1.0, (double)matched / std::max(va, vb));
    return (float)(100 * coverage * (1 - std::pow(ber / 0.45, 1.6)));
}

// Same score when the frames of b fall halfway between those of a: only the bits on which two frames of b in a
// row agree say something about the moment in between.
static float halfwayScore(const Track& a, const Track& b, int offset, int& aligned) {
    constexpr int kSeg = 64;
    const int na = (int)a.fp.size(), nb = (int)b.fp.size();
    uint32_t va = 0, vb = 0;
    for (uint32_t w : a.fp) va += w != 0;
    for (uint32_t w : b.fp) vb += w != 0;
    if (!va || !vb) return 0;
    uint64_t errors = 0, bits = 0, matched = 0;
    int off = offset; bool first = true;
    for (int i = std::max(0, offset); i < na && i - off < nb; i += kSeg) {
        double best = 0.3; uint32_t bestE = 0, bestB = 0, bestV = 0; int at = off;
        for (int o = off - 2; o <= off + 2; o++) {
            uint32_t e = 0, n = 0, v = 0;
            for (int k = std::max(i, o), to = std::min({i + kSeg, na, nb - 1 + o}); k < to; k++) {
                uint32_t x = a.fp[(size_t)k], y = b.fp[(size_t)(k - o)], z = b.fp[(size_t)(k - o) + 1];
                if (!x || !y || !z) continue;
                uint32_t sure = ~(y ^ z); e += (uint32_t)std::popcount((x ^ y) & sure); n += (uint32_t)std::popcount(sure); v++;
            }
            if (v >= 8 && n > 12 * v && e < best * n) { best = (double)e / n; bestE = e; bestB = n; bestV = v; at = o; }
        }
        if (bestV) { errors += bestE; bits += bestB; matched += bestV; off = at; if (first) { aligned = at; first = false; } }
    }
    const double coverage = std::min(1.0, (double)matched / std::max(va, vb)), ber = bits ? (double)errors / (double)bits : 1;
    if (ber > 0.15 || coverage < 0.95) return 0;       // only copies of the whole song: remixes share the vocals
    return (float)(100 * coverage * (1 - std::pow(ber / 0.45, 1.6)));
}

// The shift at which the two songs agree best over their whole length, when the landmarks proposed the wrong one:
// with a silence of an unlucky length at the start the frames of two copies fall halfway and few landmarks
// agree, while a loop repeated some bars later can agree better for a while.
static int searchOffset(const Track& a, const Track& b, int offset) {
    const int na = (int)a.fp.size(), nb = (int)b.fp.size(), least = std::min(na, nb) * 7 / 10;
    if (least < 100) return offset;
    double best = 0.36; int found = offset;
    for (int o = least - nb; o <= na - least; o++) {
        int from = std::max(0, o), n = std::min(na, nb + o) - from;
        uint32_t e, v; hamming(&a.fp[(size_t)from], &b.fp[(size_t)(from - o)], (size_t)n, e, v);
        if (v > (uint32_t)n / 2 && e < best * 32 * v) { best = e / (32.0 * v); found = o; }
    }
    return found;
}

// ---- the same recording at another speed or in another key ------------------

// A different speed stretches the fingerprint in time; a different pitch moves its bits, because the bands
// are logarithmic: kBandsPerE bands for every natural logarithm. Both are undone before comparing.
SpeedMatch speedMatch(const Track& a, const Track& b, bool everywhere) {
    constexpr double kBandsPerE = 11.016;                  // 33 bands between 200 and 4000 Hz
    constexpr int kProbe = 96, kSeg = 64;
    constexpr double kStep = 0.015, kMost = 0.105;
    const int na = (int)a.fp.size(), nb = (int)b.fp.size();
    SpeedMatch out;
    if (na < 200 || nb < 200) return out;

    struct View { double speed; int shift; std::vector<uint32_t> w; };
    thread_local std::vector<uint32_t> other[3];           // b without the bits that have no counterpart, for shift 0, > 0, < 0
    auto maskOf = [](int d) { return d > 0 ? 0xffffffffu << d : 0xffffffffu >> -d; };
    auto view = [&](double speed, int d) {
        View v{speed, d, {}};
        v.w.resize((size_t)((na - 1) / speed) + 1);
        for (size_t j = 0; j < v.w.size(); j++) { uint32_t x = a.fp[(size_t)std::min(na - 1, (int)std::lround((double)j * speed))]; v.w[j] = !x ? 0 : d >= 0 ? x << d : x >> -d; }
        return v;
    };
    auto masked = [&](int d) -> const std::vector<uint32_t>& {
        if (!d) return b.fp;
        auto& m = other[d > 0 ? 1 : 2]; m.resize(b.fp.size());
        for (size_t i = 0; i < m.size(); i++) m[i] = b.fp[i] & maskOf(d);
        return m;
    };
    auto berAt = [&](const std::vector<uint32_t>& x, const std::vector<uint32_t>& y, int d, int from, int len, int o) {   // y[i] ~ x[i + o]
        int f = std::max({from, -o, 0}), t = std::min({from + len, (int)y.size(), (int)x.size() - o});
        if (t - f < len / 2) return 1.0;
        uint32_t e, v; hamming(&x[(size_t)(f + o)], &y[(size_t)f], (size_t)(t - f), e, v);
        return v < (uint32_t)len / 3 ? 1.0 : e / ((32.0 - std::abs(d)) * v);
    };

    std::vector<std::pair<double, int>> tries;
    auto add = [&](double s) {
        if (std::fabs(s - 1) > kMost) return;
        if (std::fabs(s - 1) > 0.003) { tries.push_back({s, 0}); int d = (int)std::lround(kBandsPerE * std::log(s)); if (d) tries.push_back({s, d}); }
    };
    if (everywhere) for (double s = 1 - kMost; s <= 1 + kMost; s += kStep) add(s);
    else { double r = a.q.duration / b.q.duration; for (double s : {r, r - kStep, r + kStep}) add(s); }
    for (int d : {-1, 1, -2, 2}) tries.push_back({1.0, d});

    double best = 0.42; int bestO = 0, bestAt = 0; View bestV{1, 0, {}};
    for (auto [s, d] : tries) {
        View v = view(s, d);
        const auto& y = masked(d);
        for (int at : {nb * 35 / 100, nb * 65 / 100}) {
            at = std::min(at, nb - kProbe);
            int lo = -60, hi = 60;
            if (everywhere) { lo = -at; hi = (int)v.w.size() - at - kProbe; }
            double mine = 1; int mineO = 0;
            for (int o = lo; o <= hi; o++) { double e = berAt(v.w, y, d, at, kProbe, o); if (e < mine) { mine = e; mineO = o; } }
            if (mine < best) { best = mine; bestO = mineO; bestAt = at; bestV = v; }
        }
    }
    if (bestV.w.empty()) return out;

    // Follow the alignment from the probe to both ends.
    const auto& y = masked(bestV.shift);
    uint64_t errors = 0, matched = 0, usable = 0;
    double sx = 0, sy = 0, sxx = 0, sxy = 0, sn = 0;
    for (int dir : {1, -1}) {
        int off = bestO, lost = 0;
        for (int i = dir > 0 ? bestAt : bestAt - kSeg; i > -kSeg && i < nb; i += dir * kSeg) {
            double e = 1; int at = off; const int reach = lost ? 4 : 2;
            for (int k = -reach; k <= reach; k++) { double x = berAt(bestV.w, y, bestV.shift, i, kSeg, off + k); if (x < e - (k ? 0.002 : 0)) { e = x; at = off + k; } }
            int f = std::max(i, 0), t = std::min(i + kSeg, nb), v = 0;
            for (int j = f; j < t; j++) v += b.fp[(size_t)j] != 0;
            usable += (uint64_t)v;
            if (e < 0.44) {
                errors += (uint64_t)(e * 1000 * v); matched += (uint64_t)v; off = at; lost = 0;
                double px = i + kSeg / 2.0, py = (px + off) * bestV.speed;
                sx += px; sy += py; sxx += px * px; sxy += px * py; sn++;
            } else lost++;
        }
    }
    if (matched < 300 || !usable || sn < 5) return out;
    out.ber = (float)((double)errors / 1000 / (double)matched);
    double coverage = std::min(1.0, (double)matched / (double)usable);
    double slope = (sn * sxy - sx * sy) / (sn * sxx - sx * sx), icept = (sy - slope * sx) / sn;
    if (out.ber > 0.405 || coverage < 0.93) return out;       // less is another version with the same vocals
    out.speed = (float)slope; out.offset = (float)(icept * kHop / kAnalysisRate);
    if (std::fabs(slope - 1) < 0.003) { out.speed = 1; out.repitched = bestV.shift != 0; if (!out.repitched) return out; }
    out.score = (float)(100 * coverage * (1 - 0.3 * std::max(0.0, out.ber - 0.15)));
    return out;
}

// ---- content: harmonic progression -----------------------------------------

namespace {

struct Harmony {                         // centred, normalised chroma: 16 bytes per frame
    std::vector<int8_t> v;
    int frames() const { return (int)(v.size() / 16); }
};

Harmony harmonyOf(const Track& t) {
    size_t n = t.chroma.size() / 6;
    std::vector<float> f(n * 12);
    float mean[12] = {};
    size_t used = 0;
    for (size_t i = 0; i < n; i++) {
        float s = 0;
        for (size_t k = 0; k < 12; k++) { f[i * 12 + k] = (float)(t.chroma[i * 6 + k / 2] >> (k & 1 ? 4 : 0) & 15); s += f[i * 12 + k]; }
        if (s > 0) { used++; for (size_t k = 0; k < 12; k++) mean[k] += f[i * 12 + k]; }
    }
    for (float& m : mean) m /= (float)std::max<size_t>(1, used);
    Harmony h;
    h.v.assign(n * 16, 0);
    for (size_t i = 0; i < n; i++) {
        float norm = 0, s = 0, d[12];
        for (size_t k = 0; k < 12; k++) { s += f[i * 12 + k]; d[k] = f[i * 12 + k] - mean[k]; norm += d[k] * d[k]; }
        if (s <= 0 || norm < 1e-3f) continue;
        norm = 100 / std::sqrt(norm);
        for (size_t k = 0; k < 12; k++) h.v[i * 16 + k] = (int8_t)std::lround(d[k] * norm);
    }
    return h;
}

Harmony transpose(const Harmony& h, int semis) {
    Harmony o; o.v.assign(h.v.size(), 0);
    for (size_t i = 0; i < h.v.size(); i += 16)
        for (int k = 0; k < 12; k++) o.v[i + (size_t)((k + semis + 12) % 12)] = h.v[i + (size_t)k];
    return o;
}

double lagSim(const Harmony& a, const Harmony& b, int lag) {   // a[i] ~ b[i - lag]
    int from = std::max(0, lag), to = std::min(a.frames(), b.frames() + lag);
    if (to <= from) return -1;
    return dotI8(&a.v[(size_t)from * 16], &b.v[(size_t)(from - lag) * 16], (size_t)(to - from) * 16) / 1e4 / (to - from);
}

// Time-warped similarity around the best lag: tolerates small tempo differences.
double warpSim(const Harmony& a, const Harmony& b, int lag) {
    constexpr int R = 6, W = 2 * R + 1;
    int na = a.frames(), nb = b.frames();
    int from = std::max(0, lag - R), to = std::min(na, nb + lag + R);
    // sum and length of the best path ending in each diagonal
    float s[W], l[W], ps[W], pl[W];
    std::fill(ps, ps + W, 0.f); std::fill(pl, pl + W, 0.f);
    float best = 0; double need = 0.5 * std::min(na, nb);
    for (int i = from; i < to; i++) {
        for (int d = 0; d < W; d++) {
            int j = i - lag + d - R;
            if (j < 0 || j >= nb) { s[d] = 0; l[d] = 0; continue; }
            float c = dotI8(&a.v[(size_t)i * 16], &b.v[(size_t)j * 16], 16) / 1e4f;
            // Off-diagonal steps cost a little, so that warping has to earn its keep.
            float bs = ps[d], bl = pl[d];
            if (d + 1 < W && ps[d + 1] - 0.25f > bs) { bs = ps[d + 1] - 0.25f; bl = pl[d + 1]; }
            if (d > 0 && s[d - 1] - 0.25f - c > bs) { bs = s[d - 1] - 0.25f - c; bl = l[d - 1] - 1; }
            s[d] = bs + c; l[d] = bl + 1;
            if (l[d] >= need) best = std::max(best, s[d] / l[d]);
        }
        std::copy(s, s + W, ps); std::copy(l, l + W, pl);
    }
    return best;
}

double contentSim(const Harmony& a, const Harmony& b, const Harmony* bUp, const Harmony* bDown, int* outLag) {
    int na = a.frames(), nb = b.frames();
    if (na < 4 || nb < 4) return 0;
    int minOverlap = std::max(4, std::min(na, nb) * 6 / 10);
    double bestRaw = -1; int bestLag = 0; const Harmony* bestB = &b;
    for (const Harmony* h : {&b, bUp, bDown}) {
        if (!h) continue;
        for (int lag = minOverlap - nb; lag <= na - minOverlap; lag++) {
            double c = lagSim(a, *h, lag);
            if (c > bestRaw + (h == &b ? 0 : 0.03)) { bestRaw = c; bestLag = lag; bestB = h; }
        }
    }
    if (outLag) *outLag = bestLag;
    if (bestRaw < 0.12) return std::max(0.0, bestRaw);
    double sim = std::max(bestRaw, warpSim(a, *bestB, bestLag));
    double cover = (double)std::min(na, nb) / std::max(na, nb);
    return sim * std::sqrt(cover);
}

// Unrelated songs land around 0.1-0.35, the same music above 0.8.
float contentPercent(double sim) { return (float)(100 * std::clamp((sim - 0.1) / 0.85, 0.0, 1.0)); }

}  // namespace

float contentScore(const Track& a, const Track& b, int* lag) {
    Harmony ha = harmonyOf(a), hb = harmonyOf(b), up = transpose(hb, 1), dn = transpose(hb, -1);
    return contentPercent(contentSim(ha, hb, &up, &dn, lag));
}

// ---- tags --------------------------------------------------------------------

namespace {

// Lower-case, strip diacritics (Latin, plus Cyrillic/Greek case), punctuation to spaces.
std::string normalise(const std::string& in) {
    static constexpr char latin[] =   // U+00C0..U+017F
        "aaaaaaaceeeeiiiidnooooo ouuuuytsaaaaaaaceeeeiiiidnooooo ouuuuyty"
        "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiiiiijjkkklllllll"
        "lllnnnnnnnnnoooooooorrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";
    static_assert(sizeof latin == 193);
    std::string o;
    auto space = [&] { if (!o.empty() && o.back() != ' ') o += ' '; };
    for (size_t i = 0; i < in.size();) {
        unsigned char c = (unsigned char)in[i];
        uint32_t cp = c; size_t len = 1;
        if (c >= 0xF0) { cp = c & 7; len = 4; } else if (c >= 0xE0) { cp = c & 15; len = 3; } else if (c >= 0xC0) { cp = c & 31; len = 2; }
        if (i + len > in.size()) break;
        for (size_t k = 1; k < len; k++) cp = cp << 6 | ((unsigned char)in[i + k] & 63);
        if (cp < 128) { if (isalnum((int)cp)) o += (char)tolower((int)cp); else if (cp != '\'') space(); }
        else if (cp == 0xDF) o += "ss";
        else if (cp >= 0xC0 && cp < 0x180) { char m = latin[cp - 0xC0]; if (m == ' ') space(); else o += m; }
        else if (cp >= 0x300 && cp < 0x370) {}                       // combining marks (decomposed names on macOS)
        else if (cp == 0x2019 || cp == 0x2018) {}
        else if ((cp >= 0x2000 && cp < 0x2070) || cp < 0xC0) space();
        else {
            if ((cp >= 0x410 && cp <= 0x42F) || (cp >= 0x391 && cp <= 0x3A9)) cp += 32;
            else if (cp >= 0x400 && cp <= 0x40F) cp += 80;
            if (cp < 0x800) { o += (char)(0xC0 | cp >> 6); o += (char)(0x80 | (cp & 63)); } else o.append(in, i, len);
        }
        i += len;
    }
    while (!o.empty() && o.back() == ' ') o.pop_back();
    return o;
}

std::vector<std::string> words(const std::string& s) {
    std::vector<std::string> w;
    for (size_t p = 0; p < s.size();) { size_t e = s.find(' ', p); if (e == std::string::npos) e = s.size(); if (e > p) w.push_back(s.substr(p, e - p)); p = e + 1; }
    return w;
}

struct TagKey { std::string artist, title; };

TagKey tagKey(const Track& t) {
    std::string artist = t.tags.artist, title = t.tags.title;
    if (title.empty()) {              // "03 - Artist - Title.mp3"
        size_t s = t.path.find_last_of("/\\");
        std::string n = t.path.substr(s == std::string::npos ? 0 : s + 1);
        size_t dot = n.find_last_of('.');
        if (dot != std::string::npos) n.resize(dot);
        size_t d = 0;
        while (d < n.size() && isdigit((unsigned char)n[d])) d++;
        if (d && d <= 3 && d < n.size() && strchr(" .-_)", n[d])) { while (d < n.size() && strchr(" .-_)", n[d])) d++; if (d < n.size()) n = n.substr(d); }
        size_t dash = n.find(" - ");
        if (dash != std::string::npos) { if (artist.empty()) artist = n.substr(0, dash); n = n.substr(dash + 3); }
        title = n;
    }
    TagKey k{normalise(artist), normalise(title)};
    // "feat. X" moves between artist and title from one release to another.
    for (std::string* s : {&k.artist, &k.title})
        for (const char* m : {" feat ", " ft ", " featuring "}) { size_t p = s->find(m); if (p != std::string::npos && p > 0) s->resize(p); }
    return k;
}

double dice(const std::string& a, const std::string& b) {
    if (a == b) return 1;
    if (a.size() < 2 || b.size() < 2) return 0;
    auto grams = [](const std::string& s) { std::vector<uint16_t> g; for (size_t i = 0; i + 1 < s.size(); i++) g.push_back((uint16_t)((unsigned char)s[i] << 8 | (unsigned char)s[i + 1])); std::sort(g.begin(), g.end()); return g; };
    auto x = grams(a), y = grams(b);
    size_t i = 0, j = 0, c = 0;
    while (i < x.size() && j < y.size()) { if (x[i] == y[j]) { c++; i++; j++; } else if (x[i] < y[j]) i++; else j++; }
    return 2.0 * (double)c / (double)(x.size() + y.size());
}

float tagSim(const TagKey& a, const TagKey& b) {
    if (a.title.empty() || b.title.empty()) return 0;
    double t = dice(a.title, b.title);
    if (a.artist.empty() || b.artist.empty()) return (float)(t * 80);   // title alone is weak evidence
    return (float)(100 * (0.6 * t + 0.4 * dice(a.artist, b.artist)) * (t < 0.5 ? t * 2 : 1));
}

uint64_t hashStr(const std::string& s, uint64_t h = 1469598103934665603ULL) {
    for (unsigned char c : s) h = (h ^ c) * 1099511628211ULL;
    return h;
}

// ---- candidate generation ----------------------------------------------------

struct Cand { uint32_t a, b; int32_t offset; bool aligned; };   // a < b

class Collector {
public:
    void add(std::vector<Cand>& v) { std::lock_guard<std::mutex> l(m_); all_.insert(all_.end(), v.begin(), v.end()); v.clear(); }
    std::vector<Cand> take() {
        // Keep one entry per pair, preferring those with a known alignment.
        std::sort(all_.begin(), all_.end(), [](const Cand& x, const Cand& y) {
            return x.a != y.a ? x.a < y.a : x.b != y.b ? x.b < y.b : x.aligned > y.aligned; });
        all_.erase(std::unique(all_.begin(), all_.end(), [](const Cand& x, const Cand& y) { return x.a == y.a && x.b == y.b; }), all_.end());
        return std::move(all_);
    }
private:
    std::mutex m_;
    std::vector<Cand> all_;
};

inline uint32_t mix(uint32_t x) { x ^= x >> 15; x *= 0x2c1b3c6dU; x ^= x >> 12; x *= 0x297a2d39U; return x ^ x >> 15; }

// Inverted index of 24 bit fingerprint keys. The same keys are sampled in every file, so
// sampling shrinks both the index and the work without unbalancing the matches.
void preciseCandidates(const std::vector<Track>& t, int threads, const std::atomic<bool>& cancel,
                       const std::function<bool(uint32_t, uint32_t)>& allowed, Collector& out, const Progress& progress) {
    const size_t n = t.size();
    const uint32_t mask = n > 30000 ? 3 : n > 3000 ? 1 : 0;
    auto keysOf = [&](size_t i, auto&& fn) {
        uint32_t last = 0xffffffff;
        for (size_t p = 0; p < t[i].fp.size(); p++) {
            uint32_t w = t[i].fp[p];
            if (!w) continue;
            uint32_t k = w >> 4 & 0xffffff;
            if (k == last || (mix(k) >> 8 & mask)) continue;
            last = k; fn(k, p);
        }
    };
    // entry: key 24 | track 24 | position 16, bucketed by the top byte of the key
    std::vector<std::vector<uint64_t>> part(256);
    std::vector<std::mutex> locks(256);
    const size_t chunk = 256;
    parallelFor((n + chunk - 1) / chunk, threads, [&](size_t c) {
        if (cancel) return;
        std::vector<std::vector<uint64_t>> local(256);
        for (size_t i = c * chunk; i < std::min(n, (c + 1) * chunk); i++)
            keysOf(i, [&](uint32_t k, size_t p) { local[k >> 16].push_back((uint64_t)k << 40 | (uint64_t)i << 16 | (p & 0xffff)); });
        for (size_t b = 0; b < 256; b++) if (!local[b].empty()) { std::lock_guard<std::mutex> l(locks[b]); part[b].insert(part[b].end(), local[b].begin(), local[b].end()); }
    });
    std::vector<std::vector<uint32_t>> starts(256);           // second level: next 10 key bits
    parallelFor(256, threads, [&](size_t b) {
        if (cancel) return;
        std::sort(part[b].begin(), part[b].end());
        starts[b].assign(1025, 0);
        for (uint64_t e : part[b]) starts[b][(e >> 46 & 1023) + 1]++;
        for (size_t i = 1; i < 1025; i++) starts[b][i] += starts[b][i - 1];
    });
    if (cancel) return;
    const size_t cap = std::max<size_t>(400, n / 100);        // keys this common say nothing
    std::atomic<size_t> done{0};
    parallelFor((n + 31) / 32, threads, [&](size_t c) {
        std::vector<uint64_t> hits;
        std::vector<Cand> found;
        for (size_t i = c * 32; i < std::min(n, (c + 1) * 32) && !cancel; i++) {
            hits.clear();
            keysOf(i, [&](uint32_t k, size_t p) {
                auto& v = part[k >> 16]; auto& s = starts[k >> 16];
                auto lo = v.begin() + s[k >> 6 & 1023], hi = v.begin() + s[(k >> 6 & 1023) + 1];
                auto first = std::lower_bound(lo, hi, (uint64_t)k << 40), last = std::lower_bound(first, hi, ((uint64_t)k + 1) << 40);
                if ((size_t)(last - first) > cap) return;
                for (auto e = std::lower_bound(first, last, (uint64_t)k << 40 | (uint64_t)(i + 1) << 16); e != last; ++e)
                    hits.push_back((*e >> 16 & 0xffffff) << 32 | (uint32_t)((int)p - (int)(*e & 0xffff) + 65536));
            });
            std::sort(hits.begin(), hits.end());
            // Votes: hits of the same file whose offsets fall within 3 frames of each other.
            for (size_t s = 0; s < hits.size();) {
                size_t e = s; uint64_t file = hits[s] >> 32;
                while (e < hits.size() && hits[e] >> 32 == file) e++;
                size_t best = 0, at = s;
                for (size_t l = s, r = s; r < e; r++) { while ((uint32_t)hits[r] - (uint32_t)hits[l] > 2) l++; if (r - l + 1 > best) { best = r - l + 1; at = (l + r) / 2; } }
                size_t need = std::min(t[i].fp.size(), t[file].fp.size()) < 100 ? 2 : 3;
                if (best >= need && allowed((uint32_t)i, (uint32_t)file))
                    found.push_back({(uint32_t)i, (uint32_t)file, (int)(uint32_t)hits[at] - 65536, true});
                s = e;
            }
        }
        out.add(found);
        progress((double)(done += 32) / (double)n);
    });
}

// Proposes for every song its `kTop` most similar descriptors; `least` is the smallest similarity (90000 = identical).
void neighbours(const std::vector<Track>& t, const std::vector<float>& emb, const std::vector<uint8_t>& usable, const size_t dim,
                const size_t kTop, const int32_t least, int threads, float durationPct, const std::atomic<bool>& cancel,
                const std::function<bool(uint32_t, uint32_t)>& allowed, Collector& out, const Progress& progress) {
    const size_t n = t.size();
    // Whitening per coefficient: subtract the library mean and equalise the variance.
    std::vector<double> mean(dim, 0), var(dim, 0);
    double cnt = 0;
    for (size_t i = 0; i < n; i++) if (usable[i]) { cnt++; for (size_t d = 0; d < dim; d++) mean[d] += emb[i * dim + d]; }
    if (cnt < 2) return;
    const bool centre = cnt >= 50;                             // too few songs give no useful statistics
    for (double& m : mean) m = centre ? m / cnt : 0;
    for (size_t i = 0; i < n; i++) if (usable[i]) for (size_t d = 0; d < dim; d++) { double x = emb[i * dim + d] - mean[d]; var[d] += x * x; }
    std::vector<uint32_t> order;
    for (size_t i = 0; i < n; i++) if (usable[i]) order.push_back((uint32_t)i);
    std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return t[a].q.duration < t[b].q.duration; });
    const size_t m = order.size();
    std::vector<int8_t> q(m * dim);
    parallelFor(m, threads, [&](size_t r) {
        std::vector<float> x(dim); float norm = 0;
        for (size_t d = 0; d < dim; d++) { x[d] = var[d] > 1e-12 ? (float)((emb[order[r] * dim + d] - mean[d]) / (centre ? std::sqrt(var[d] / cnt) : 1)) : 0; norm += x[d] * x[d]; }
        norm = norm > 0 ? 1 / std::sqrt(norm) : 0;
        for (size_t d = 0; d < dim; d++) q[r * dim + d] = (int8_t)std::clamp(std::lround(x[d] * norm * 300), -127L, 127L);
    });
        const int32_t floor = centre ? least : 0;
    std::atomic<size_t> done{0};
    parallelFor((m + 63) / 64, threads, [&](size_t c) {
        std::vector<Cand> found;
        size_t r0 = c * 64, r1 = std::min(m, r0 + 64), jEnd = m;
        std::vector<std::vector<std::pair<int32_t, uint32_t>>> top(r1 - r0);
        if (durationPct >= 0) {
            double lim = t[order[r1 - 1]].q.duration / std::max(0.01, 1 - durationPct / 100.0);
            jEnd = (size_t)(std::upper_bound(order.begin(), order.end(), lim, [&](double v, uint32_t x) { return v < t[x].q.duration; }) - order.begin());
        }
        // Blocks keep the descriptors being compared inside the L1/L2 caches. Each file looks
        // only at longer ones, but keeps enough neighbours to make up for it.
        for (size_t j0 = r0; j0 < jEnd && !cancel; j0 += 256)
            for (size_t r = r0; r < r1; r++) {
                auto& v = top[r - r0];
                for (size_t j = std::max(j0, r + 1); j < std::min(jEnd, j0 + 256); j++) {
                    int32_t s = dotI8(&q[r * dim], &q[j * dim], dim);
                    if (s < floor || (v.size() == kTop && s <= v.front().first)) continue;
                    auto cmp = std::greater<std::pair<int32_t, uint32_t>>();
                    if (v.size() == kTop) { std::pop_heap(v.begin(), v.end(), cmp); v.pop_back(); }
                    v.push_back({s, (uint32_t)j}); std::push_heap(v.begin(), v.end(), cmp);
                }
            }
        for (size_t r = r0; r < r1; r++) for (auto& [s, j] : top[r - r0]) {
            uint32_t a = std::min(order[r], order[j]), b = std::max(order[r], order[j]);
            if (allowed(a, b)) found.push_back({a, b, 0, false});
        }
        out.add(found);
        progress((double)(done += 64) / (double)m);
    });
}

// Key/tempo-tolerant song descriptor: magnitude of the 2D Fourier transform of chroma patches,
// averaged over the song. Shifts in time and in key only change the phase.
constexpr size_t kDim = 128;
void contentCandidates(const std::vector<Track>& t, const std::vector<Harmony>& h, int threads, const MatchOptions& opt,
                       const std::atomic<bool>& cancel, const std::function<bool(uint32_t, uint32_t)>& allowed,
                       Collector& out, const Progress& progress) {
    constexpr int T = 32, KT = 9, KP = 7;                      // 7 x 17 = 119 coefficients
    const size_t n = t.size();
    float cp[KP][12], sp[KP][12], ct[2 * KT - 1][T], st[2 * KT - 1][T];
    for (int k = 0; k < KP; k++) for (int p = 0; p < 12; p++) { cp[k][p] = (float)std::cos(2 * M_PI * k * p / 12); sp[k][p] = (float)-std::sin(2 * M_PI * k * p / 12); }
    for (int k = 0; k < 2 * KT - 1; k++) for (int x = 0; x < T; x++) { double a = 2 * M_PI * (k - KT + 1) * x / T; ct[k][x] = (float)std::cos(a); st[k][x] = (float)-std::sin(a); }
    std::vector<float> emb(n * kDim, 0.f);
    std::vector<uint8_t> usable(n, 0);
    parallelFor(n, threads, [&](size_t i) {
        if (cancel || h[i].frames() < 4) return;
        usable[i] = 1;
        float* e = &emb[i * kDim];
        int frames = h[i].frames();
        for (int s = 0; s == 0 || s + T <= frames; s += T / 4) {
            float re[KP][T] = {}, im[KP][T] = {};
            for (int x = 0; x < T && s + x < frames; x++) for (int k = 0; k < KP; k++) {
                const int8_t* f = &h[i].v[(size_t)(s + x) * 16];
                for (int p = 0; p < 12; p++) { re[k][x] += f[p] * cp[k][p]; im[k][x] += f[p] * sp[k][p]; }
            }
            size_t d = 0;
            for (int k = 0; k < KP; k++) for (int m = 0; m < 2 * KT - 1; m++, d++) {
                float a = 0, b = 0;
                for (int x = 0; x < T; x++) { a += re[k][x] * ct[m][x] - im[k][x] * st[m][x]; b += re[k][x] * st[m][x] + im[k][x] * ct[m][x]; }
                e[d] += std::sqrt(a * a + b * b);
            }
        }
        float norm = 0;
        for (size_t d = 0; d < kDim; d++) { e[d] = std::sqrt(e[d]); norm += e[d] * e[d]; }
        norm = norm > 0 ? 1 / std::sqrt(norm) : 0;
        for (size_t d = 0; d < kDim; d++) e[d] *= norm;
    });
    if (!cancel) neighbours(t, emb, usable, kDim, 24, 13500, threads, opt.useDuration ? opt.durationPct : -1, cancel, allowed, out, progress);
}

// For the same recording at another speed: how the harmony changes from the start to the end of the song,
// in parts of its length rather than in seconds, and whatever the key.
void structureCandidates(const std::vector<Track>& t, const std::vector<Harmony>& h, int threads, const std::atomic<bool>& cancel,
                         const std::function<bool(uint32_t, uint32_t)>& allowed, Collector& out, const Progress& progress) {
    constexpr int P = 42, K = 6;                               // 42 parts x 6 coefficients = 252
    constexpr size_t dim = 256;
    float c[K][12], s[K][12];
    for (int k = 0; k < K; k++) for (int p = 0; p < 12; p++) { c[k][p] = (float)std::cos(2 * M_PI * (k + 1) * p / 12); s[k][p] = (float)std::sin(2 * M_PI * (k + 1) * p / 12); }
    std::vector<float> emb(t.size() * dim, 0.f);
    std::vector<uint8_t> usable(t.size(), 0);
    parallelFor(t.size(), threads, [&](size_t i) {
        const int n = h[i].frames();
        if (cancel || n < P) return;
        usable[i] = 1;
        float* e = &emb[i * dim];
        for (int q = 0; q < P; q++) {
            // Fractional edges: at another speed they fall inside a frame.
            const double from = (double)q * n / P, to = (double)(q + 1) * n / P;
            float sum[12] = {};
            for (int x = (int)from; x < n && x < to; x++) {
                float w = (float)(std::min(to, x + 1.0) - std::max(from, (double)x));
                for (int p = 0; p < 12; p++) sum[p] += w * h[i].v[(size_t)x * 16 + (size_t)p];
            }
            for (int k = 0; k < K; k++) {
                float a = 0, b = 0;
                for (int p = 0; p < 12; p++) { a += sum[p] * c[k][p]; b += sum[p] * s[k][p]; }
                e[q * K + k] = std::sqrt(a * a + b * b) / (float)(to - from);
            }
        }
        // Each coefficient around its own mean: what counts is when it changes.
        for (int k = 0; k < K; k++) {
            float m = 0, v = 0;
            for (int q = 0; q < P; q++) m += e[q * K + k] / P;
            for (int q = 0; q < P; q++) { e[q * K + k] -= m; v += e[q * K + k] * e[q * K + k]; }
            v = v > 0 ? 1 / std::sqrt(v) : 0;
            for (int q = 0; q < P; q++) e[q * K + k] *= v;
        }
    });
    if (!cancel) neighbours(t, emb, usable, dim, 12, 13500, threads, 11.5f, cancel, allowed, out, progress);
}

void tagCandidates(const std::vector<TagKey>& keys, const std::function<bool(uint32_t, uint32_t)>& allowed, Collector& out) {
    std::vector<std::pair<uint64_t, uint32_t>> post;
    for (size_t i = 0; i < keys.size(); i++) {
        if (keys[i].title.empty()) continue;
        std::unordered_set<uint64_t> mine;
        mine.insert(hashStr(keys[i].title));
        std::string joined = keys[i].title; joined.erase(std::remove(joined.begin(), joined.end(), ' '), joined.end());
        mine.insert(hashStr(joined, 7));
        auto a = words(keys[i].artist), w = words(keys[i].title);
        if (a.size() > 5) a.resize(5);
        if (w.size() > 8) w.resize(8);
        for (auto& x : a) for (auto& y : w) if (x.size() + y.size() > 3) mine.insert(hashStr(y, hashStr(x) ^ 0x9e3779b9));
        for (uint64_t h : mine) post.push_back({h, (uint32_t)i});
    }
    std::sort(post.begin(), post.end());
    std::vector<Cand> found;
    for (size_t s = 0; s < post.size();) {
        size_t e = s; while (e < post.size() && post[e].first == post[s].first) e++;
        if (e - s <= 300)
            for (size_t i = s; i < e; i++) for (size_t j = i + 1; j < e; j++)
                if (allowed(post[i].second, post[j].second)) found.push_back({post[i].second, post[j].second, 0, false});
        if (found.size() > 1000000) out.add(found);
        s = e;
    }
    out.add(found);
}

}  // namespace

float tagScore(const Track& a, const Track& b) { return tagSim(tagKey(a), tagKey(b)); }

std::vector<Pair> findPairs(const std::vector<Track>& t, const MatchOptions& opt, const IgnoreTest& ignored,
                            const std::atomic<bool>& cancel, const Progress& progress) {
    auto allowed = [&](uint32_t a, uint32_t b) {
        const Track &x = t[a], &y = t[b];
        if (x.group && x.group == y.group) return false;       // same folder group: never compared
        if (opt.useDuration) {
            double lo = std::min(x.q.duration, y.q.duration), hi = std::max(x.q.duration, y.q.duration);
            if (hi - lo > hi * opt.durationPct / 100.0 + 0.5) return false;
        }
        return !(ignored && ignored(x.id, y.id));
    };
    auto stage = [&](double from, double to) { return [&, from, to](double f) { if (progress) progress(from + (to - from) * std::min(1.0, f)); }; };
    std::vector<Harmony> h(t.size());
    const bool harmony = opt.useContent || opt.useSpeed;
    if (harmony) parallelFor(t.size(), opt.threads, [&](size_t i) { h[i] = harmonyOf(t[i]); });
    std::vector<TagKey> keys(t.size());         // the tag score is always reported, even when it is not searched by
    parallelFor(keys.size(), opt.threads, [&](size_t i) { keys[i] = tagKey(t[i]); });

    Collector col;
    // Precise hits also feed the content method: same recording implies same content.
    if (opt.usePrecise || harmony) preciseCandidates(t, opt.threads, cancel, allowed, col, stage(0.02, 0.35));
    if (harmony && !cancel) contentCandidates(t, h, opt.threads, opt, cancel, allowed, col, stage(0.35, opt.useSpeed ? 0.5 : 0.6));
    if (opt.useSpeed && !cancel) structureCandidates(t, h, opt.threads, cancel, allowed, col, stage(0.5, 0.6));
    if (opt.useTags && !cancel) tagCandidates(keys, allowed, col);
    std::vector<Cand> cand = col.take();

    std::vector<Pair> result;
    std::mutex m;
    std::atomic<size_t> done{0};
    const size_t chunk = 256;
    auto last = stage(0.6, 1);
    parallelFor((cand.size() + chunk - 1) / chunk, opt.threads, [&](size_t c) {
        std::vector<Pair> local;
        for (size_t i = c * chunk; i < std::min(cand.size(), (c + 1) * chunk) && !cancel; i++) {
            const Cand& k = cand[i];
            Pair p{(int)k.a, (int)k.b};
            int offset = k.offset; bool aligned = k.aligned;
            if (opt.useContent) {
                Harmony up = transpose(h[k.b], 1), dn = transpose(h[k.b], -1);
                int lag = 0;
                p.content = contentPercent(contentSim(h[k.a], h[k.b], &up, &dn, &lag));
                if (!aligned && p.content > 50) {
                    // The chroma lag is coarse: refine it on the fingerprint.
                    uint32_t e, v; double best = 1;
                    for (int o = (lag - 1) * kChromaPool; o <= (lag + 1) * kChromaPool; o++) {
                        int from = std::max(0, o), to = std::min((int)t[k.a].fp.size(), (int)t[k.b].fp.size() + o);
                        if (to - from < 16) continue;
                        hamming(&t[k.a].fp[(size_t)from], &t[k.b].fp[(size_t)(from - o)], (size_t)(to - from), e, v);
                        if (v && e / (32.0 * v) < best) { best = e / (32.0 * v); offset = o; }
                    }
                    aligned = true;
                }
            }
            int from = offset;
            float precise = aligned ? preciseScore(t[k.a], t[k.b], offset, &from) : 0;
            if (opt.usePrecise && precise < 90 && std::max(p.content, precise) >= 50) {
                // Only complete copies are corrected here: remixes sharing the vocals keep their score.
                int moved = offset, where = searchOffset(t[k.a], t[k.b], offset);
                float again = where != offset ? preciseScore(t[k.a], t[k.b], where, &moved) : 0;
                if (again < 85) again = halfwayScore(t[k.a], t[k.b], where, moved);
                if (again > precise) { precise = again; from = moved; aligned = true; }
            }
            if (aligned) p.offset = (float)from * kHop / kAnalysisRate;
            bool played = false;
            if (opt.useSpeed) {
                SpeedMatch s = speedMatch(t[k.a], t[k.b], false);
                if (!s.score && p.content >= 60) s = speedMatch(t[k.a], t[k.b], true);
                if (s.score > 0) { played = true; p.speed = s.speed; p.repitched = s.repitched; p.offset = s.offset; p.content = std::max(p.content, s.score); }
            }
            if (opt.usePrecise) p.precise = precise;
            if (opt.useContent) p.content = std::max(p.content, precise);   // same recording = same music
            p.tags = tagSim(keys[k.a], keys[k.b]);
            if (played || (opt.useContent && p.content >= opt.content) || (opt.usePrecise && p.precise >= opt.precise) || (opt.useTags && p.tags >= opt.tags))
                local.push_back(p);
        }
        { std::lock_guard<std::mutex> l(m); result.insert(result.end(), local.begin(), local.end()); }
        last((double)(done += chunk) / (double)cand.size());
    });
    std::sort(result.begin(), result.end(), [](const Pair& x, const Pair& y) { return x.a != y.a ? x.a < y.a : x.b < y.b; });
    return result;
}

// ---- grouping and automark ---------------------------------------------------

static float bestScore(const Pair& p, bool useTags) { return std::max({p.precise, p.content, useTags ? p.tags : -1.f}); }

std::vector<GroupRow> groupPairs(const std::vector<Track>& t, const std::vector<Pair>& pairs, bool useTags) {
    // Every pair appears exactly once, under a reference file it is directly linked to.
    std::vector<std::vector<int>> adj(t.size());
    for (size_t i = 0; i < pairs.size(); i++) { adj[(size_t)pairs[i].a].push_back((int)i); adj[(size_t)pairs[i].b].push_back((int)i); }
    std::vector<int> order;
    for (size_t i = 0; i < t.size(); i++) if (!adj[i].empty()) order.push_back((int)i);
    std::sort(order.begin(), order.end(), [&](int x, int y) {
        size_t dx = adj[(size_t)x].size(), dy = adj[(size_t)y].size();
        if (dx != dy) return dx > dy;
        float rx = t[(size_t)x].q.rating, ry = t[(size_t)y].q.rating;
        return rx != ry ? rx > ry : x < y; });
    std::vector<uint8_t> used(pairs.size(), 0);
    std::vector<GroupRow> rows;
    int group = 0;
    for (int f : order) {
        std::vector<int> mine;
        for (int p : adj[(size_t)f]) if (!used[(size_t)p]) mine.push_back(p);
        if (mine.empty()) continue;
        std::sort(mine.begin(), mine.end(), [&](int x, int y) { return bestScore(pairs[(size_t)x], useTags) > bestScore(pairs[(size_t)y], useTags); });
        rows.push_back({group, f, -1});
        for (int p : mine) { used[(size_t)p] = 1; rows.push_back({group, pairs[(size_t)p].a == f ? pairs[(size_t)p].b : pairs[(size_t)p].a, p}); }
        group++;
    }
    return rows;
}

std::vector<uint8_t> automark(const std::vector<Track>& t, const std::vector<Pair>& pairs, const AutomarkOptions& opt) {
    const size_t n = t.size();
    auto rankFolder = [&](const std::string& p) {
        size_t best = opt.folders.size(), len = 0;
        for (size_t i = 0; i < opt.folders.size(); i++) {
            const std::string& f = opt.folders[i];
            if (f.size() > len && p.size() > f.size() && !p.compare(0, f.size(), f) && (f.back() == '/' || f.back() == '\\' || p[f.size()] == '/' || p[f.size()] == '\\')) { best = i; len = f.size(); }
        }
        return (double)best;
    };
    auto rankFormat = [&](const std::string& e) {
        auto it = std::find(opt.formats.begin(), opt.formats.end(), e);
        return (double)(it - opt.formats.begin());
    };
    // Lower is better in every column.
    std::vector<std::vector<double>> key(n);
    for (size_t i = 0; i < n; i++) for (int p : opt.priorities) {
        const Track& x = t[i]; const Quality& q = x.q; const Tags& g = x.tags;
        double v = 0;
        switch (p) {
            case 0: v = rankFolder(x.path); break;
            case 1: v = rankFormat(extensionOf(x.path)); break;
            case 2: v = -std::round(q.rating * 5); break;
            case 3: v = -std::round(q.bitrate / 8.0); break;
            case 4: v = -std::round(q.duration); break;
            case 5: v = -(double)x.size; break;
            case 6: v = (double)x.mtime; break;
            case 7: v = -(double)x.mtime; break;
            case 8: v = -(double)q.sampleRate; break;
            case 9: v = -(double)(!g.artist.empty() + !g.title.empty() + !g.album.empty() + !g.year.empty() + !g.track.empty() + !g.genre.empty()); break;
            default: break;
        }
        key[i].push_back(v);
    }
    std::vector<int> order(n);
    std::iota(order.begin(), order.end(), 0);
    std::sort(order.begin(), order.end(), [&](int a, int b) { return key[(size_t)a] != key[(size_t)b] ? key[(size_t)a] < key[(size_t)b] : t[(size_t)a].path < t[(size_t)b].path; });
    std::vector<std::vector<int>> adj(n);
    for (const Pair& p : pairs) {
        // Another speed or key is another version: only the user decides.
        if (p.speed != 1 || p.repitched) continue;
        // Every enabled method has to agree.
        bool any = false, ok = true;
        for (auto [th, v] : {std::pair{opt.precise, p.precise}, {opt.content, p.content}, {opt.tags, p.tags}}) if (th >= 0) { any = true; ok = ok && v >= th; }
        if (any && ok) { adj[(size_t)p.a].push_back(p.b); adj[(size_t)p.b].push_back(p.a); }
    }
    std::vector<uint8_t> mark(n, 0), kept(n, 0);
    for (int f : order) {
        for (int o : adj[(size_t)f]) if (kept[(size_t)o]) { mark[(size_t)f] = 1; break; }
        kept[(size_t)f] = !mark[(size_t)f];
    }
    return mark;
}

}  // namespace tt
