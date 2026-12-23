// Tag reading (ID3v1/v2, Vorbis comments, MP4, APEv2, RIFF/AIFF) and safe tag writing.
// Everything read here is untrusted: each length is checked against the data really present.
// SPDX-License-Identifier: MIT
#include "core.hpp"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>

namespace fs = std::filesystem;

namespace tt {
namespace {

using Bytes = std::vector<uint8_t>;
constexpr size_t kMaxTag = 32u << 20;

fs::path u8(const std::string& s) { return fs::path(std::u8string(s.begin(), s.end())); }

class File {
public:
    explicit File(const std::string& p) : f_(u8(p), std::ios::binary) {
        if (f_) { f_.seekg(0, std::ios::end); size_ = (uint64_t)std::max<std::streamoff>(0, f_.tellg()); }
    }
    uint64_t size() const { return size_; }
    Bytes read(uint64_t at, size_t n) {
        Bytes b;
        if (at >= size_) return b;
        b.resize((size_t)std::min<uint64_t>(n, size_ - at));
        f_.clear(); f_.seekg((std::streamoff)at); f_.read((char*)b.data(), (std::streamsize)b.size());
        b.resize((size_t)f_.gcount());
        return b;
    }
private:
    std::ifstream f_;
    uint64_t size_ = 0;
};

uint32_t be32(const uint8_t* p) { return (uint32_t)p[0] << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
uint32_t le32(const uint8_t* p) { return (uint32_t)p[3] << 24 | p[2] << 16 | p[1] << 8 | p[0]; }
uint32_t syncsafe(const uint8_t* p) { return (uint32_t)(p[0] & 127) << 21 | (p[1] & 127) << 14 | (p[2] & 127) << 7 | (p[3] & 127); }

void put(std::string& o, uint32_t c) {
    if (c < 0x80) o += (char)c;
    else if (c < 0x800) { o += (char)(0xC0 | c >> 6); o += (char)(0x80 | (c & 63)); }
    else if (c < 0x10000) { o += (char)(0xE0 | c >> 12); o += (char)(0x80 | (c >> 6 & 63)); o += (char)(0x80 | (c & 63)); }
    else { o += (char)(0xF0 | c >> 18); o += (char)(0x80 | (c >> 12 & 63)); o += (char)(0x80 | (c >> 6 & 63)); o += (char)(0x80 | (c & 63)); }
}

bool validUtf8(const uint8_t* p, size_t n) {
    for (size_t i = 0; i < n;) {
        uint8_t c = p[i];
        size_t len = c < 0x80 ? 1 : c >= 0xC2 && c < 0xE0 ? 2 : c >= 0xE0 && c < 0xF0 ? 3 : c >= 0xF0 && c < 0xF5 ? 4 : 0;
        if (!len || i + len > n) return false;
        for (size_t k = 1; k < len; k++) if ((p[i + k] & 0xC0) != 0x80) return false;
        i += len;
    }
    return true;
}

std::string trim(std::string s) {
    size_t z = s.find('\0');
    if (z != std::string::npos) s.resize(z);
    while (!s.empty() && (unsigned char)s.back() <= ' ') s.pop_back();
    size_t b = 0;
    while (b < s.size() && (unsigned char)s[b] <= ' ') b++;
    return s.substr(b);
}

std::string latinOrUtf8(const uint8_t* p, size_t n) {      // many files declare Latin-1 but hold UTF-8
    if (validUtf8(p, n)) return trim(std::string((const char*)p, n));
    std::string o;
    for (size_t i = 0; i < n; i++) put(o, p[i]);
    return trim(o);
}

std::string utf16(const uint8_t* p, size_t n, bool big) {
    if (n >= 2 && p[0] == 0xFF && p[1] == 0xFE) { big = false; p += 2; n -= 2; }
    else if (n >= 2 && p[0] == 0xFE && p[1] == 0xFF) { big = true; p += 2; n -= 2; }
    std::string o;
    auto at = [&](size_t i) { return (uint32_t)(big ? p[i] << 8 | p[i + 1] : p[i + 1] << 8 | p[i]); };
    for (size_t i = 0; i + 1 < n; i += 2) {
        uint32_t c = at(i);
        if (!c) break;
        if (c >= 0xD800 && c < 0xDC00 && i + 3 < n && at(i + 2) >= 0xDC00 && at(i + 2) < 0xE000) { c = 0x10000 + ((c - 0xD800) << 10) + (at(i + 2) - 0xDC00); i += 2; }
        else if (c >= 0xD800 && c < 0xE000) c = 0xFFFD;
        put(o, c);
    }
    return trim(o);
}

std::string id3Text(const uint8_t* p, size_t n) {
    if (n < 1) return "";
    switch (p[0]) {
        case 1: return utf16(p + 1, n - 1, false);
        case 2: return utf16(p + 1, n - 1, true);
        default: return latinOrUtf8(p + 1, n - 1);
    }
}

const char* const kGenres[] = {"Blues","Classic Rock","Country","Dance","Disco","Funk","Grunge","Hip-Hop","Jazz","Metal","New Age","Oldies","Other","Pop","R&B","Rap","Reggae","Rock","Techno","Industrial","Alternative","Ska","Death Metal","Pranks","Soundtrack","Euro-Techno","Ambient","Trip-Hop","Vocal","Jazz+Funk","Fusion","Trance","Classical","Instrumental","Acid","House","Game","Sound Clip","Gospel","Noise","AlternRock","Bass","Soul","Punk","Space","Meditative","Instrumental Pop","Instrumental Rock","Ethnic","Gothic","Darkwave","Techno-Industrial","Electronic","Pop-Folk","Eurodance","Dream","Southern Rock","Comedy","Cult","Gangsta","Top 40","Christian Rap","Pop/Funk","Jungle","Native American","Cabaret","New Wave","Psychadelic","Rave","Showtunes","Trailer","Lo-Fi","Tribal","Acid Punk","Acid Jazz","Polka","Retro","Musical","Rock & Roll","Hard Rock"};

std::string genreName(const std::string& s) {
    std::string d = s;
    if (d.size() > 2 && d[0] == '(') { size_t e = d.find(')'); if (e != std::string::npos) { if (e + 1 < d.size()) return d.substr(e + 1); d = d.substr(1, e - 1); } }
    if (d.empty() || d.size() > 3 || !std::all_of(d.begin(), d.end(), [](unsigned char c) { return c >= '0' && c <= '9'; })) return s;
    size_t i = (size_t)std::stoi(d);
    return i < std::size(kGenres) ? kGenres[i] : s;
}

void set(std::string& dst, std::string v) { if (dst.empty()) dst = std::move(v); }

void setNamed(Tags& t, std::string key, const std::string& v) {
    for (char& c : key) c = (char)toupper((unsigned char)c);
    if (key == "ARTIST" || key == "AUTHOR") set(t.artist, v);
    else if (key == "TITLE") set(t.title, v);
    else if (key == "ALBUM") set(t.album, v);
    else if (key == "DATE" || key == "YEAR") set(t.year, v);
    else if (key == "TRACKNUMBER" || key == "TRACK") set(t.track, v);
    else if (key == "GENRE") set(t.genre, v);
    else if (key == "COMMENT" || key == "DESCRIPTION") set(t.comment, v);
}

void parseId3v2(Bytes b, Tags& t) {
    if (b.size() < 10 || memcmp(b.data(), "ID3", 3)) return;
    int ver = b[3], flags = b[5];
    size_t end = std::min<size_t>(b.size(), 10 + (size_t)syncsafe(&b[6]));
    b.resize(end);
    if ((flags & 0x80) && ver < 4) {                       // whole-tag unsynchronisation
        size_t w = 10;
        for (size_t r = 10; r < b.size(); r++) { b[w++] = b[r]; if (b[r] == 0xFF && r + 1 < b.size() && b[r + 1] == 0) r++; }
        b.resize(w);
    }
    size_t p = 10;
    if ((flags & 0x40) && ver >= 3 && b.size() >= 14) p += ver == 3 ? (size_t)be32(&b[10]) + 4 : syncsafe(&b[10]);
    const size_t idLen = ver == 2 ? 3 : 4, head = ver == 2 ? 6 : 10;
    while (p + head <= b.size() && b[p]) {
        std::string id((const char*)&b[p], idLen);
        size_t n = ver == 2 ? (size_t)b[p + 3] << 16 | b[p + 4] << 8 | b[p + 5] : ver == 4 ? syncsafe(&b[p + 4]) : be32(&b[p + 4]);
        uint8_t ff = ver == 2 ? 0 : b[p + 9];
        p += head;
        if (n > b.size() - p) break;
        const uint8_t* d = b.data() + p;
        size_t len = n;
        p += n;
        if (ver == 4 && (ff & 1)) { if (len < 4) continue; d += 4; len -= 4; }
        if ((ver == 4 && (ff & 0x0C)) || (ver == 3 && (ff & 0xC0))) continue;   // compressed or encrypted
        if (!len) continue;
        if (id == "TPE1" || id == "TP1") set(t.artist, id3Text(d, len));
        else if (id == "TIT2" || id == "TT2") set(t.title, id3Text(d, len));
        else if (id == "TALB" || id == "TAL") set(t.album, id3Text(d, len));
        else if (id == "TDRC" || id == "TYER" || id == "TYE") set(t.year, id3Text(d, len));
        else if (id == "TRCK" || id == "TRK") set(t.track, id3Text(d, len));
        else if (id == "TCON" || id == "TCO") set(t.genre, genreName(id3Text(d, len)));
        else if ((id == "COMM" || id == "COM") && len > 4) {
            uint8_t enc = d[0];
            size_t q = 4;                                    // skip language, then the description
            bool described = false;
            if (enc == 1 || enc == 2) { while (q + 1 < len && (d[q] || d[q + 1])) { if (q >= 6 || enc == 2) described = true; q += 2; } q += 2; }
            else { while (q < len && d[q]) { described = true; q++; } q++; }
            if (q < len && !described) { Bytes x{enc}; x.insert(x.end(), d + q, d + len); set(t.comment, id3Text(x.data(), x.size())); }
        }
    }
}

void parseId3v1(File& f, Tags& t) {
    if (f.size() < 128) return;
    Bytes b = f.read(f.size() - 128, 128);
    if (b.size() < 128 || memcmp(b.data(), "TAG", 3)) return;
    set(t.title, latinOrUtf8(&b[3], strnlen((char*)&b[3], 30)));
    set(t.artist, latinOrUtf8(&b[33], strnlen((char*)&b[33], 30)));
    set(t.album, latinOrUtf8(&b[63], strnlen((char*)&b[63], 30)));
    set(t.year, latinOrUtf8(&b[93], strnlen((char*)&b[93], 4)));
    set(t.comment, latinOrUtf8(&b[97], strnlen((char*)&b[97], 28)));
    if (!b[125] && b[126]) set(t.track, std::to_string(b[126]));
    if (b[127] < std::size(kGenres)) set(t.genre, kGenres[b[127]]);
}

void parseVorbis(const uint8_t* p, size_t n, Tags& t) {
    if (n < 8) return;
    size_t q = 4 + (size_t)le32(p);
    if (q > n - 4) return;
    uint32_t count = le32(p + q); q += 4;
    for (uint32_t i = 0; i < count && n - q >= 4; i++) {
        size_t len = le32(p + q); q += 4;
        if (len > n - q) return;
        const char* s = (const char*)p + q;
        const char* eq = (const char*)memchr(s, '=', std::min<size_t>(len, 64));
        if (eq) setNamed(t, std::string(s, eq), latinOrUtf8((const uint8_t*)eq + 1, len - (size_t)(eq - s) - 1));
        q += len;
    }
}

void parseFlac(File& f, uint64_t at, Tags& t) {
    Bytes h = f.read(at, 4);
    if (h.size() < 4 || memcmp(h.data(), "fLaC", 4)) return;
    at += 4;
    for (int i = 0; i < 1000; i++) {
        h = f.read(at, 4);
        if (h.size() < 4) return;
        size_t n = (size_t)h[1] << 16 | h[2] << 8 | h[3];
        if ((h[0] & 127) == 4) { Bytes b = f.read(at + 4, n); parseVorbis(b.data(), b.size(), t); return; }
        if (h[0] & 128) return;
        at += 4 + n;
    }
}

void parseOgg(File& f, Tags& t) {
    // The comment header is the second packet of the first stream.
    uint64_t at = 0;
    Bytes pkt;
    int index = 0;
    for (int page = 0; page < 2000 && pkt.size() < kMaxTag; page++) {
        Bytes h = f.read(at, 27 + 255);
        if (h.size() < 27 || memcmp(h.data(), "OggS", 4) || h.size() < 27u + h[26]) return;
        size_t segs = h[26], body = 0;
        for (size_t s = 0; s < segs; s++) body += h[27 + s];
        Bytes b = f.read(at + 27 + segs, body);
        if (b.size() < body) return;
        size_t q = 0;
        for (size_t s = 0; s < segs; s++) {
            size_t l = h[27 + s];
            if (index == 1) pkt.insert(pkt.end(), b.begin() + (long)q, b.begin() + (long)(q + l));
            q += l;
            if (l < 255 && ++index == 2) {
                if (pkt.size() > 7 && !memcmp(pkt.data(), "\x03vorbis", 7)) parseVorbis(&pkt[7], pkt.size() - 7, t);
                else if (pkt.size() > 8 && !memcmp(pkt.data(), "OpusTags", 8)) parseVorbis(&pkt[8], pkt.size() - 8, t);
                else if (pkt.size() > 4 && (pkt[0] & 127) == 4) parseVorbis(&pkt[4], pkt.size() - 4, t);   // FLAC in Ogg
                return;
            }
        }
        at += 27 + segs + body;
    }
}

void parseIlst(const Bytes& b, Tags& t) {
    for (size_t p = 0; p + 8 <= b.size();) {
        size_t n = be32(&b[p]);
        if (n < 8 || n > b.size() - p) return;
        std::string id((const char*)&b[p + 4], 4);
        if (n >= 24 && !memcmp(&b[p + 12], "data", 4)) {
            size_t dn = be32(&b[p + 8]);
            if (dn >= 16 && dn <= n - 8) {
                const uint8_t* d = &b[p + 8] + 16; size_t len = dn - 16;
                if (id == "\xA9""ART") set(t.artist, latinOrUtf8(d, len));
                else if (id == "\xA9""nam") set(t.title, latinOrUtf8(d, len));
                else if (id == "\xA9""alb") set(t.album, latinOrUtf8(d, len));
                else if (id == "\xA9""day") set(t.year, latinOrUtf8(d, len));
                else if (id == "\xA9""gen") set(t.genre, latinOrUtf8(d, len));
                else if (id == "\xA9""cmt") set(t.comment, latinOrUtf8(d, len));
                else if (id == "gnre" && len >= 2) set(t.genre, genreName(std::to_string((d[0] << 8 | d[1]) - 1)));
                else if (id == "trkn" && len >= 6) { int a = d[2] << 8 | d[3], c = d[4] << 8 | d[5]; if (a) set(t.track, std::to_string(a) + (c ? "/" + std::to_string(c) : "")); }
            }
        }
        p += n;
    }
}

void parseMp4(File& f, uint64_t at, uint64_t end, int depth, Tags& t) {
    for (int i = 0; i < 4096 && at + 8 <= end; i++) {
        Bytes h = f.read(at, 16);
        if (h.size() < 8) return;
        uint64_t n = be32(h.data()), head = 8;
        if (n == 1) { if (h.size() < 16) return; n = (uint64_t)be32(&h[8]) << 32 | be32(&h[12]); head = 16; }
        else if (n == 0) n = end - at;
        if (n < head || n > end - at) return;
        std::string id((const char*)&h[4], 4);
        if (id == "ilst") { parseIlst(f.read(at + head, (size_t)std::min<uint64_t>(n - head, kMaxTag)), t); return; }
        if (depth < 5 && (id == "moov" || id == "udta" || id == "meta")) parseMp4(f, at + head + (id == "meta" ? 4 : 0), at + n, depth + 1, t);
        at += n;
    }
}

void parseApe(File& f, Tags& t) {
    for (uint64_t back : {uint64_t(32), uint64_t(160)}) {    // possibly followed by an ID3v1 tag
        if (f.size() < back) return;
        Bytes h = f.read(f.size() - back, 32);
        if (h.size() < 32 || memcmp(h.data(), "APETAGEX", 8)) continue;
        size_t n = le32(&h[12]);
        uint32_t count = le32(&h[16]);
        uint64_t footerEnd = f.size() - back + 32;
        if (n < 32 || n > footerEnd || n > kMaxTag) return;
        Bytes b = f.read(footerEnd - n, n - 32);
        size_t p = 0;
        for (uint32_t i = 0; i < count && b.size() - p > 9; i++) {
            size_t len = le32(&b[p]); uint32_t fl = le32(&b[p + 4]);
            p += 8;
            size_t k = p;
            while (p < b.size() && b[p]) p++;
            if (p >= b.size()) return;
            std::string key((const char*)&b[k], p - k);
            p++;
            if (len > b.size() - p) return;
            if (!(fl & 6)) setNamed(t, key, latinOrUtf8(b.data() + p, len));
            p += len;
        }
        return;
    }
}

void parseIff(File& f, bool big, Tags& t) {
    uint64_t at = 12;
    for (int i = 0; i < 10000 && at + 8 <= f.size(); i++) {
        Bytes h = f.read(at, 12);
        if (h.size() < 8) return;
        uint32_t n = big ? be32(&h[4]) : le32(&h[4]);
        std::string id((const char*)h.data(), 4);
        if (id == "ID3 " || id == "id3 ") parseId3v2(f.read(at + 8, std::min<size_t>(n, kMaxTag)), t);
        else if (big && (id == "NAME" || id == "AUTH")) { Bytes b = f.read(at + 8, std::min<size_t>(n, 4096)); set(id == "NAME" ? t.title : t.artist, latinOrUtf8(b.data(), b.size())); }
        else if (id == "LIST" && h.size() == 12 && !memcmp(&h[8], "INFO", 4) && n > 4) {
            Bytes b = f.read(at + 12, std::min<size_t>(n - 4, kMaxTag));
            for (size_t p = 0; p + 8 <= b.size();) {
                size_t l = le32(&b[p + 4]);
                std::string k((const char*)&b[p], 4);
                p += 8;
                if (l > b.size() - p) break;
                std::string v = latinOrUtf8(b.data() + p, l);
                if (k == "IART") set(t.artist, v); else if (k == "INAM") set(t.title, v); else if (k == "IPRD") set(t.album, v);
                else if (k == "ICRD") set(t.year, v); else if (k == "IGNR") set(t.genre, v); else if (k == "ICMT") set(t.comment, v);
                else if (k == "IPRT" || k == "ITRK") set(t.track, v);
                p += l + (l & 1);
            }
        }
        at += 8 + (uint64_t)n + (n & 1);
    }
}

void parseWithFfmpeg(const std::string& path, Tags& t) {     // WMA, Matroska, DSF...
    std::string ff = findFfmpeg(), out;
    if (ff.empty()) return;
    runProcess({ff, "-nostdin", "-v", "error", "-i", "file:" + path, "-f", "ffmetadata", "-"},
               [&](const uint8_t* d, size_t n) { out.append((const char*)d, n); return out.size() < kMaxTag; });
    std::string key, val; bool inKey = true;
    for (size_t i = 0; i < out.size(); i++) {
        char c = out[i];
        if (c == '\\' && i + 1 < out.size()) { (inKey ? key : val) += out[++i]; continue; }
        if (c == '\n') { if (!inKey) setNamed(t, key, trim(val)); else if (key == "[STREAM]" || key == "[CHAPTER]") return; key.clear(); val.clear(); inKey = true; }
        else if (c == '=' && inKey) inKey = false;
        else (inKey ? key : val) += c;
    }
}

// ---- ID3 writing (MP3, AIFF): replaces the seven edited fields, keeps every other frame ----

void putBe32(Bytes& o, uint32_t v) { for (int s = 24; s >= 0; s -= 8) o.push_back((uint8_t)(v >> s)); }

Bytes encodeText(const std::string& s, bool utf8) {         // encoding byte excluded
    if (utf8) return Bytes(s.begin(), s.end());
    Bytes o{0xFF, 0xFE};
    for (size_t i = 0; i < s.size();) {
        uint8_t c = (uint8_t)s[i];
        size_t len = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
        uint32_t cp = len == 1 ? c : c & (0xFFu >> (len + 1));
        for (size_t k = 1; k < len && i + k < s.size(); k++) cp = cp << 6 | ((uint8_t)s[i + k] & 63);
        i += len;
        auto unit = [&](uint32_t u) { o.push_back((uint8_t)u); o.push_back((uint8_t)(u >> 8)); };
        if (cp >= 0x10000) { unit(0xD800 + ((cp - 0x10000) >> 10)); unit(0xDC00 + ((cp - 0x10000) & 0x3FF)); } else unit(cp);
    }
    return o;
}

// Returns false when the existing tag uses features we would not preserve faithfully.
bool rebuildId3(const Bytes& old, const Tags& t, Bytes& out) {
    int ver = 3;
    Bytes frames;
    auto edited = [](const std::string& id) {
        for (const char* k : {"TPE1", "TIT2", "TALB", "TYER", "TDRC", "TRCK", "TCON"}) if (id == k) return true;
        return false; };
    if (old.size() >= 10) {
        ver = old[3];
        if ((ver != 3 && ver != 4) || (old[5] & 0xC0)) return false;
        for (size_t p = 10; p + 10 <= old.size() && old[p];) {
            std::string id((const char*)&old[p], 4);
            size_t n = ver == 4 ? syncsafe(&old[p + 4]) : be32(&old[p + 4]);
            if (n > old.size() - p - 10) return false;
            bool drop = edited(id);
            if (id == "COMM" && n > 4) {                     // drop only the plain comment, not iTunNORM & co.
                const uint8_t* d = &old[p + 10];
                drop = d[0] == 1 ? n < 8 || (!d[6] && !d[7]) || (!d[4] && !d[5]) : d[0] == 2 ? !d[4] && n > 5 && !d[5] : !d[4];
            }
            if (!drop) frames.insert(frames.end(), old.begin() + (long)p, old.begin() + (long)(p + 10 + n));
            p += 10 + n;
        }
    }
    auto frame = [&](const char* id, const Bytes& body) {
        frames.insert(frames.end(), id, id + 4);
        uint32_t n = (uint32_t)body.size();
        putBe32(frames, ver == 4 ? (n & 127) | (n >> 7 & 127) << 8 | (n >> 14 & 127) << 16 | (n >> 21 & 127) << 24 : n);
        frames.push_back(0); frames.push_back(0);
        frames.insert(frames.end(), body.begin(), body.end());
    };
    auto text = [&](const char* id, const std::string& v) {
        if (v.empty()) return;
        Bytes b{(uint8_t)(ver == 4 ? 3 : 1)}, e = encodeText(v, ver == 4);
        b.insert(b.end(), e.begin(), e.end());
        frame(id, b);
    };
    text("TPE1", t.artist); text("TIT2", t.title); text("TALB", t.album);
    text(ver == 4 ? "TDRC" : "TYER", t.year); text("TRCK", t.track); text("TCON", t.genre);
    if (!t.comment.empty()) {
        Bytes b{(uint8_t)(ver == 4 ? 3 : 1), 'e', 'n', 'g'}, e = encodeText(t.comment, ver == 4);
        if (ver == 4) b.push_back(0); else b.insert(b.end(), {0xFF, 0xFE, 0, 0});
        b.insert(b.end(), e.begin(), e.end());
        frame("COMM", b);
    }
    frames.resize(frames.size() + 1024, 0);                  // room for other editors
    uint32_t n = (uint32_t)frames.size();
    if (n >= 1u << 28) return false;
    out = {'I', 'D', '3', (uint8_t)ver, 0, 0, (uint8_t)(n >> 21 & 127), (uint8_t)(n >> 14 & 127), (uint8_t)(n >> 7 & 127), (uint8_t)(n & 127)};
    out.insert(out.end(), frames.begin(), frames.end());
    return true;
}

bool copyRange(File& in, uint64_t from, uint64_t to, std::ofstream& out) {
    while (from < to) {
        Bytes b = in.read(from, (size_t)std::min<uint64_t>(1 << 20, to - from));
        if (b.empty()) return false;
        out.write((const char*)b.data(), (std::streamsize)b.size());
        from += b.size();
    }
    return (bool)out;
}

bool writeMp3(const std::string& path, const fs::path& tmp, const Tags& t) {
    File in(path);
    Bytes h = in.read(0, 10), old, tag;
    uint64_t start = 0, end = in.size();
    if (h.size() == 10 && !memcmp(h.data(), "ID3", 3)) {
        start = 10 + (uint64_t)syncsafe(&h[6]) + (h[5] & 0x10 ? 10 : 0);
        if (start >= end) return false;
        old = in.read(0, (size_t)start - (h[5] & 0x10 ? 10 : 0));
    }
    if (!rebuildId3(old, t, tag)) return false;
    Bytes v1 = end >= start + 128 ? in.read(end - 128, 3) : Bytes();
    if (v1.size() == 3 && !memcmp(v1.data(), "TAG", 3)) end -= 128;    // stale ID3v1 copy
    std::ofstream out(tmp, std::ios::binary);
    out.write((const char*)tag.data(), (std::streamsize)tag.size());
    if (!copyRange(in, start, end, out)) return false;
    out.close();
    return !out.fail();
}

bool writeAiff(const std::string& path, const fs::path& tmp, const Tags& t) {
    File in(path);
    Bytes h = in.read(0, 12), old, tag;
    if (h.size() < 12 || memcmp(h.data(), "FORM", 4)) return false;
    std::ofstream out(tmp, std::ios::binary);
    out.write((const char*)h.data(), 12);
    uint64_t at = 12, size = 4;
    while (at + 8 <= in.size()) {
        Bytes c = in.read(at, 8);
        uint64_t n = 8 + (uint64_t)be32(&c[4]); n += n & 1;
        uint64_t end = std::min(in.size(), at + n);
        std::string id((const char*)c.data(), 4);
        if (id == "ID3 ") old = in.read(at + 8, (size_t)std::min<uint64_t>(end - at - 8, kMaxTag));
        else if (id != "NAME" && id != "AUTH") {
            if (!copyRange(in, at, end, out)) return false;
            size += end - at;
            if (end - at < n) { out.put(0); size++; }
        }
        at += n;
    }
    if (!rebuildId3(old, t, tag)) return false;
    if (tag.size() & 1) { tag.push_back(0); }
    Bytes c{'I', 'D', '3', ' '};
    putBe32(c, (uint32_t)tag.size());
    out.write((const char*)c.data(), 8); out.write((const char*)tag.data(), (std::streamsize)tag.size());
    size += 8 + tag.size();
    if (size > 0xFFFFFFFFu) return false;
    Bytes s; putBe32(s, (uint32_t)size);
    out.seekp(4); out.write((const char*)s.data(), 4);
    out.close();
    return !out.fail();
}

}  // namespace

Tags readTags(const std::string& path) {
    Tags t;
    File f(path);
    Bytes h = f.read(0, 16);
    if (h.size() < 12) return t;
    uint64_t skip = 0;
    if (!memcmp(h.data(), "ID3", 3)) {
        skip = 10 + (uint64_t)syncsafe(&h[6]);
        parseId3v2(f.read(0, (size_t)std::min<uint64_t>(skip, kMaxTag)), t);
    }
    if (!memcmp(h.data(), "OggS", 4)) parseOgg(f, t);
    else if (!memcmp(h.data(), "RIFF", 4) || !memcmp(h.data(), "RF64", 4)) parseIff(f, false, t);
    else if (!memcmp(h.data(), "FORM", 4)) parseIff(f, true, t);
    else if (!memcmp(&h[4], "ftyp", 4)) parseMp4(f, 0, f.size(), 0, t);
    else {
        parseFlac(f, skip, t);
        std::string e = extensionOf(path);
        if (e == "wma" || e == "mka" || e == "dsf" || e == "dff" || e == "tak" || e == "caf") parseWithFfmpeg(path, t);
        else { parseApe(f, t); parseId3v1(f, t); }
    }
    return t;
}

// A new file is written next to the original (ID3 directly, other formats through ffmpeg in
// stream-copy mode); the original is replaced only after checking that the audio packets of the copy are identical.
bool writeTags(const std::string& path, const Tags& n, std::string& error) {
    std::string ff = findFfmpeg();
    if (ff.empty()) { error = "ffmpeg is needed to edit tags"; return false; }
    std::string ext = extensionOf(path);
    if (ext == "ape" || ext == "mpc" || ext == "mpp" || ext == "mp+" || ext == "tak" || ext == "dsf" || ext == "dff") { error = "tag editing is not supported for ." + ext; return false; }
    Tags old = readTags(path);
    if (old == n) return true;
    std::random_device rd;
    fs::path tmp = u8(path).parent_path() / (".twintune-" + std::to_string(rd()) + "." + ext);
    std::u8string tu = tmp.u8string();
    std::string tmpS(tu.begin(), tu.end());
    std::vector<std::string> a = {ff, "-nostdin", "-v", "error", "-n", "-i", "file:" + path, "-map", "0", "-c", "copy", "-map_metadata", "0"};
    const bool ogg = ext == "ogg" || ext == "oga" || ext == "opus";
    auto meta = [&](const char* k, const std::string& was, const std::string& now) {
        if (was == now) return;
        a.push_back(ogg ? "-metadata:s:a:0" : "-metadata"); a.push_back(std::string(k) + "=" + now);
    };
    meta("artist", old.artist, n.artist); meta("title", old.title, n.title); meta("album", old.album, n.album);
    meta("date", old.year, n.year); meta("track", old.track, n.track); meta("genre", old.genre, n.genre); meta("comment", old.comment, n.comment);
    if (ext == "mp3") { a.push_back("-id3v2_version"); a.push_back("3"); }
    if (ext == "aif" || ext == "aiff") { a.push_back("-write_id3v2"); a.push_back("1"); }
    a.push_back("file:" + tmpS);
    auto digest = [&](const std::string& p) {
        std::string o;
        int rc = runProcess({ff, "-nostdin", "-v", "error", "-i", "file:" + p, "-map", "0:a", "-c", "copy", "-f", "md5", "-"},
                            [&](const uint8_t* d, size_t k) { o.append((const char*)d, k); return true; });
        return rc == 0 ? o : std::string();
    };
    std::error_code ec;
    auto fail = [&](const char* why) { fs::remove(tmp, ec); error = why; return false; };
    bool direct = ext == "mp3" ? writeMp3(path, tmp, n) : ext == "aif" || ext == "aiff" ? writeAiff(path, tmp, n) : false;
    if (!direct) {
        fs::remove(tmp, ec);
        if (runProcess(a, nullptr) != 0) return fail("ffmpeg could not write this file");
    }
    std::string before = digest(path);
    if (before.empty() || before != digest(tmpS)) return fail("the audio of the copy differs: original left untouched");
    if (!(readTags(tmpS) == n)) return fail("this format did not keep the new tags: original left untouched");
    if (!replaceFile(tmpS, path, error)) { fs::remove(tmp, ec); return false; }
    return true;
}

}  // namespace tt
