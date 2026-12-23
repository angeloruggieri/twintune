// Twintune core - internal types shared by the engine modules.
// SPDX-License-Identifier: MIT
#pragma once
#include <array>
#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace tt {

constexpr int kAnalysisRate = 11025;   // mono rate used for fingerprints
constexpr int kFrame = 4096;           // 0.372 s
constexpr int kHop = 2048;             // 0.186 s
constexpr int kChromaPool = 8;         // fingerprint frames per chroma frame (1.49 s)
constexpr int kSpectrumBins = 48;      // mini spectrum shown in the tables
constexpr int kEngineVersion = 2;      // bump to invalidate cached analyses
constexpr double kMaxAnalysedSeconds = 1800;

struct Tags {
    std::string artist, title, album, year, track, genre, comment;
    bool operator==(const Tags&) const = default;
};

struct Quality {
    double duration = 0;      // seconds
    int sampleRate = 0;
    int channels = 0;
    int bitrate = 0;          // kbit/s
    bool lossless = false;
    int bits = 0;             // effective bit depth, lossless only (0 = unknown)
    float clipping = 0;       // % of samples in clipped runs
    float silence = 0;        // leading + trailing seconds below -60 dBFS
    float absMean = 0;
    float absMax = 0;
    float maxFreq = 0;        // Hz, highest frequency with real content
    int clicks = 0;
    bool transcode = false;   // lossless container, lossy-looking spectrum
    int origin = 0;           // kbit/s the file was probably made from when lower than its own, 0 = nothing suspicious
    float rating = 0;         // 0..10
    std::array<uint8_t, kSpectrumBins> spectrum{};
};

struct Track {
    int64_t id = 0;
    std::string path;
    int64_t size = 0;
    int64_t mtime = 0;
    int group = 0;
    std::string format;
    std::string error;
    Tags tags;
    Quality q;
    std::vector<uint32_t> fp;      // one 32 bit word per hop, 0 = silent frame
    std::vector<uint8_t> chroma;   // 6 bytes per chroma frame (12 x 4 bit)
};

struct Pair {
    int a = 0, b = 0;              // indexes into the track list
    float content = -1, precise = -1, tags = -1;   // 0..100, -1 = not computed
    float speed = 1;               // speed of b over a: 1.03 = b is the same recording, 3% faster
    bool repitched = false;        // same recording and speed, in another key
    float offset = 0;              // seconds: moment x of b is moment offset + x * speed of a
};

// --- platform_posix.cpp / platform_windows.cpp: everything OS specific lives there ---
struct FileInfo { uint64_t device = 0, inode = 0; int64_t size = 0, mtime = 0; bool regular = false; };
bool fileInfo(const std::string& path, FileInfo& out);          // paths are always UTF-8
std::string findFfmpeg();
// Runs a program without a shell; captures stdout. Returns the exit status or -1.
int runProcess(const std::vector<std::string>& argv,
               const std::function<bool(const uint8_t*, size_t)>& onOutput);
// Atomically replaces target with replacement, keeping permissions and extended attributes.
bool replaceFile(const std::string& replacement, const std::string& target, std::string& error);

// --- decode.cpp ---
struct DecodeInfo {
    int sampleRate = 0, channels = 0, bitrate = 0;
    bool lossless = false;
    std::string format;
};
// Receives interleaved float frames. Return false to stop decoding.
using PcmSink = std::function<bool(const float* pcm, size_t frames, int channels, int rate)>;
bool decodeAudio(const std::string& path, DecodeInfo& info, const PcmSink& sink, std::string& error);
std::string extensionOf(const std::string& path);
bool isAudioExtension(const std::string& ext);

// --- dsp.cpp ---
class RealFFT {
public:
    explicit RealFFT(int n);
    // in: n samples; power: n/2+1 values
    void power(const float* in, float* power);
    int size() const { return n_; }
private:
    int n_;
    std::vector<float> cos_, sin_, re_, im_;
    std::vector<int> rev_;
};
std::vector<float> hann(int n);

class Resampler {                  // streaming mono band-limited resampler
public:
    Resampler(int inRate, int outRate);
    void push(const float* in, size_t n, std::vector<float>& out);
    void flush(std::vector<float>& out);
private:
    void run(std::vector<float>& out);
    double step_, pos_;
    int half_;
    static constexpr int kPhases = 256;
    std::vector<float> table_, buf_;
};

// --- analysis.cpp ---
// Fills quality, fingerprint and chroma. Sets t.error and returns false on failure.
bool analyseTrack(Track& t, const std::atomic<bool>& cancel);
void assess(Quality& q);           // origin and rating, from the other fields: also works on cached analyses
struct Spectrogram { int width = 0, height = 0, rate = 0; double duration = 0; std::vector<float> db; };
bool buildSpectrogram(const std::string& path, int fftSize, int width, Spectrogram& out, std::string& error);

// --- tags.cpp ---
Tags readTags(const std::string& path);
bool writeTags(const std::string& path, const Tags& tags, std::string& error);

// --- match.cpp ---
struct MatchOptions {
    bool useContent = true, usePrecise = true, useTags = false, useDuration = true, useSpeed = true;
    float content = 85, precise = 65, tags = 90, durationPct = 20;
    int threads = 0;
};
using Progress = std::function<void(double fraction)>;
using IgnoreTest = std::function<bool(int64_t idA, int64_t idB)>;
std::vector<Pair> findPairs(const std::vector<Track>& tracks, const MatchOptions& opt,
                            const IgnoreTest& ignored, const std::atomic<bool>& cancel,
                            const Progress& progress);
float preciseScore(const Track& a, const Track& b, int offset, int* aligned = nullptr);
// The same recording played at another speed (with or without its pitch) or in another key.
struct SpeedMatch { float score = 0, speed = 1, offset = 0, ber = 1; bool repitched = false; };
SpeedMatch speedMatch(const Track& a, const Track& b, bool everywhere);
float contentScore(const Track& a, const Track& b, int* bestLag = nullptr);
float tagScore(const Track& a, const Track& b);

// Automark: returns 1 for every file to mark. A file is marked only when an unmarked, better
// file is *directly* linked to it by a pair above the thresholds.
struct AutomarkOptions {
    float content = -1, precise = 70, tags = -1;   // <0 disables the method
    std::vector<std::string> folders;              // best first
    std::vector<std::string> formats;              // best first
    std::vector<int> priorities;                   // see tt_priority
};
std::vector<uint8_t> automark(const std::vector<Track>& tracks, const std::vector<Pair>& pairs,
                              const AutomarkOptions& opt);

struct GroupRow { int group; int track; int pair; };  // pair = -1 for the reference file
std::vector<GroupRow> groupPairs(const std::vector<Track>& tracks, const std::vector<Pair>& pairs, bool useTags = true);

void parallelFor(size_t n, int threads, const std::function<void(size_t)>& fn);

}  // namespace tt
