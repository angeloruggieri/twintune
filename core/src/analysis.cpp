// Single pass analysis: quality metrics at native rate, fingerprint and chroma at 11025 Hz.
// SPDX-License-Identifier: MIT
#include "core.hpp"
#include "simd.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace tt {
namespace {

constexpr int kBands = 33;

// ---- fingerprint -----------------------------------------------------------
// 33 log-spaced bands give 32 band-to-band slopes. Each bit says whether a slope rises or
// falls between two moments: gain, EQ and codec noise mostly cancel out.
class Fingerprinter {
public:
    Fingerprinter() : fft_(kFrame), win_(hann(kFrame)), frame_(kFrame), pow_(kFrame / 2 + 1) {
        const double lo = 200, hi = 4000, hz = (double)kAnalysisRate / kFrame;
        for (int b = 0; b <= kBands; b++) edge_[(size_t)b] = (int)std::lround(lo * std::pow(hi / lo, (double)b / kBands) / hz);
        for (int k = 0; k <= kFrame / 2; k++) {
            double f = k * hz;
            pitch_.push_back(f < 60 || f > 2100 ? -1 : ((int)std::lround(12 * std::log2(f / 440.0)) % 12 + 12) % 12);
        }
    }
    void push(const std::vector<float>& mono) {
        buf_.insert(buf_.end(), mono.begin(), mono.end());
        size_t p = 0;
        for (; p + kFrame <= buf_.size(); p += kHop) process(&buf_[p]);
        buf_.erase(buf_.begin(), buf_.begin() + (long)p);
    }
    void finish(std::vector<uint32_t>& fp, std::vector<uint8_t>& chroma) {
        size_t n = bands_.size();
        // Silence gate relative to the loudness of the track.
        double mean = 0;
        for (float e : energy_) mean += e;
        float gate = n ? (float)std::max(mean / (double)n * 1e-5, 1e-3) : 0;
        fp.clear();
        for (size_t i = 0; i + 3 < n; i++) {
            float total = energy_[i] + energy_[i + 1] + energy_[i + 2] + energy_[i + 3];
            if (total < 4 * gate) { fp.push_back(0); continue; }
            float d[kBands];
            for (size_t b = 0; b < kBands; b++)
                d[b] = bands_[i + 2][b] + bands_[i + 3][b] - bands_[i][b] - bands_[i + 1][b];
            uint32_t w = 0;
            for (int b = 0; b < 32; b++) if (d[b] > d[b + 1]) w |= 1u << b;
            fp.push_back(w ? w : 1);
        }
        chroma.clear();
        for (size_t i = 0; i + kChromaPool <= n; i += kChromaPool) {
            float c[12] = {}, norm = 0;
            for (size_t j = 0; j < kChromaPool; j++) for (size_t k = 0; k < 12; k++) c[k] += chroma_[i + j][k];
            for (float v : c) norm += v * v;
            norm = std::sqrt(norm);
            for (size_t k = 0; k < 12; k += 2) {
                auto q = [&](float v) { return norm > 1e-6f ? (unsigned)std::min(15L, std::lround(18 * v / norm)) : 0u; };
                chroma.push_back((uint8_t)(q(c[k]) | q(c[k + 1]) << 4));
            }
        }
    }
private:
    void process(const float* x) {
        for (int i = 0; i < kFrame; i++) frame_[(size_t)i] = x[i] * win_[(size_t)i];
        fft_.power(frame_.data(), pow_.data());
        std::array<float, kBands> e;
        float total = 0;
        for (size_t b = 0; b < kBands; b++) {
            float s = 0;
            for (int k = edge_[b]; k < edge_[b + 1]; k++) s += pow_[(size_t)k];
            total += s;
            e[b] = std::log(s / (float)(edge_[b + 1] - edge_[b]) + 1e-4f);
        }
        std::array<float, 12> c{};
        for (size_t k = 0; k < pitch_.size(); k++) if (pitch_[k] >= 0) c[(size_t)pitch_[k]] += std::sqrt(pow_[k]);
        // Compress, then drop the noise floor so that only the harmony is left.
        float lo = *std::min_element(c.begin(), c.end());
        for (float& v : c) v = std::sqrt(v - lo);
        bands_.push_back(e); energy_.push_back(total); chroma_.push_back(c);
    }
    RealFFT fft_;
    std::vector<float> win_, frame_, pow_, buf_, energy_;
    std::array<int, kBands + 1> edge_{};
    std::vector<int> pitch_;
    std::vector<std::array<float, kBands>> bands_;
    std::vector<std::array<float, 12>> chroma_;
};

// ---- quality ---------------------------------------------------------------
class QualityMeter {
public:
    explicit QualityMeter(bool lossless) : lossless_(lossless), fft_(4096), win_(hann(4096)), frame_(4096), pow_(2049), sum_(2049) {}

    void push(const float* pcm, size_t frames, int ch, int rate, const std::vector<float>& mono) {
        ch_ = ch; rate_ = rate;
        if (run_.size() != (size_t)ch) run_.assign((size_t)ch, 0);
        for (size_t at = 0; at < frames; at += kBlock) {
            const size_t len = std::min(kBlock, frames - at);
            const float* x = pcm + at * (size_t)ch;
            float sum, peak; int32_t bits;
            blockStats(x, len * (size_t)ch, sum, peak, bits);
            if (std::isfinite(sum)) absSum_ += sum;
            bits_ |= bits;
            absMax_ = std::max(absMax_, peak);
            if (peak > 0.001f) { if (firstLoud_ < 0) firstLoud_ = (int64_t)n_; lastLoud_ = (int64_t)(n_ + len - 1); }
            if (peak >= kFull || clipping_) {
                // Three or more consecutive samples at full scale count as clipping.
                clipping_ = false;
                for (size_t i = 0; i < len * (size_t)ch; i++) {
                    int& r = run_[i % (size_t)ch];
                    if (std::fabs(x[i]) < kFull) { r = 0; continue; }
                    if (++r == 3) clipped_ += 3; else if (r > 3) clipped_++;
                }
                for (int r : run_) clipping_ |= r > 0;
            }
            n_ += len;
        }
        clicks(mono);
        buf_.insert(buf_.end(), mono.begin(), mono.end());
        size_t p = 0;
        for (; p + 4096 <= buf_.size(); p += 8192) {      // every other block is enough for an average
            for (size_t i = 0; i < 4096; i++) frame_[i] = buf_[p + i] * win_[i];
            fft_.power(frame_.data(), pow_.data());
            for (size_t k = 0; k < sum_.size(); k++) sum_[k] += pow_[k];
            blocks_++;
            if (p + 8192 > buf_.size()) { skip_ = p + 8192 - buf_.size(); p = buf_.size(); break; }
        }
        buf_.erase(buf_.begin(), buf_.begin() + (long)std::min(p, buf_.size()));
    }

    void finish(Quality& q, int64_t fileSize, int bitrate) {
        q.sampleRate = rate_; q.channels = ch_;
        q.duration = rate_ ? (double)n_ / rate_ : 0;
        q.lossless = lossless_;
        q.bitrate = bitrate > 0 ? bitrate : q.duration > 0 ? (int)std::lround((double)fileSize * 8 / q.duration / 1000) : 0;
        double samples = (double)n_ * std::max(1, ch_);
        q.absMean = samples ? (float)(absSum_ / samples) : 0;
        q.absMax = absMax_;
        q.clipping = samples ? (float)(100.0 * (double)clipped_ / samples) : 0;
        q.silence = firstLoud_ < 0 ? (float)q.duration : (float)((double)(firstLoud_ + (int64_t)n_ - 1 - lastLoud_) / rate_);
        q.clicks = clicks_;
        if (lossless_ && bits_) { int z = 0; while (!(bits_ >> z & 1)) z++; q.bits = std::max(1, 24 - z); }
        spectrum(q);
        assess(q);
    }

private:
    void clicks(const std::vector<float>& m) {
        // A click is one block whose second difference jumps far above both neighbours:
        // unlike a drum hit, nothing is left of it a moment later.
        for (size_t at = 0; at + kBlock <= m.size(); at += kBlock) {
            float d[kBlock], sum = 0, peak = 0;
            d[0] = m[at] - 2 * p1_ + p2_; d[1] = m[at + 1] - 2 * m[at] + p1_;
            for (size_t i = 2; i < kBlock; i++) d[i] = m[at + i] - 2 * m[at + i - 1] + m[at + i - 2];
            p2_ = m[at + kBlock - 2]; p1_ = m[at + kBlock - 1];
            int32_t unused;
            blockStats(d, kBlock, sum, peak, unused);
            float level = sum / kBlock;
            // d1 = candidate block, d0 = the one before it, level = the one after it
            if (d1Peak_ > 0.2f && d1Peak_ > 40 * (d0_ + 1e-5f) && level < 2 * d0_ + 1e-4f) clicks_++;
            d0_ = d1_; d1_ = level; d1Peak_ = peak;
        }
    }
    void spectrum(Quality& q) {
        if (!blocks_) return;
        // Average level per bin in dBFS, smoothed over ~11 bins.
        const size_t n = sum_.size();
        std::vector<float> db(n);
        const double ref = 1.0 / (1024.0 * 1024.0);     // full-scale sine through a Hann window
        for (size_t k = 0; k < n; k++) {
            double s = 0; int c = 0;
            for (size_t j = k < 5 ? 0 : k - 5; j < std::min(n, k + 6); j++) { s += sum_[j]; c++; }
            db[k] = (float)(10 * std::log10(s / c / (double)blocks_ * ref + 1e-15));
        }
        const double hz = rate_ / 4096.0;
        size_t top = 0;
        for (size_t k = n; k-- > 0;) if (db[k] > -100) { top = k; break; }
        // A codec low-pass is a cliff: look for the steepest drop in 500 Hz above 10 kHz.
        size_t span = std::max<size_t>(1, (size_t)(500 / hz)), from = (size_t)(10000 / hz), cliff = 0;
        float best = 0;
        for (size_t k = from; k + span < n; k++) {
            float drop = db[k] - db[k + span];
            if (drop > best) { best = drop; cliff = k + span / 2; }
        }
        bool sharp = false;
        if (best > 18) {
            float above = -200;
            for (size_t k = cliff + span; k < n; k++) above = std::max(above, db[k]);
            sharp = above < -88 && (double)cliff * hz < 0.93 * rate_ / 2;
            if (sharp) top = std::min(top, cliff);
        }
        q.maxFreq = (float)((double)top * hz);
        q.transcode = lossless_ && sharp && rate_ >= 44100 && (double)cliff * hz < 20500;
        for (size_t b = 0; b < kSpectrumBins; b++) {
            size_t a = b * (n - 1) / kSpectrumBins, e = std::max(a + 1, (b + 1) * (n - 1) / kSpectrumBins);
            float m = -200;
            for (size_t k = a; k < e; k++) m = std::max(m, db[k]);
            q.spectrum[b] = (uint8_t)std::clamp((m + 110) / 90 * 255, 0.f, 255.f);
        }
    }
    bool lossless_;
    int ch_ = 0, rate_ = 0, clicks_ = 0;
    uint64_t n_ = 0, clipped_ = 0;
    int64_t firstLoud_ = -1, lastLoud_ = -1;
    double absSum_ = 0;
    static constexpr size_t kBlock = 256;
    static constexpr float kFull = 0.9995f;
    bool clipping_ = false;
    float absMax_ = 0, p1_ = 0, p2_ = 0, d0_ = 1, d1_ = 1, d1Peak_ = 0;
    int32_t bits_ = 0;
    std::vector<int> run_;
    size_t blocks_ = 0, skip_ = 0;
    RealFFT fft_;
    std::vector<float> win_, frame_, pow_, buf_;
    std::vector<double> sum_;
};

void toMono(const float* pcm, size_t frames, int ch, std::vector<float>& mono) {
    mono.resize(frames);
    const float g = 1.f / (float)ch;
    for (size_t i = 0; i < frames; i++) {
        float s = 0;
        for (int c = 0; c < ch; c++) { float v = pcm[i * (size_t)ch + (size_t)c]; s += std::isfinite(v) ? v : 0; }
        mono[i] = s * g;
    }
}

}  // namespace

void assess(Quality& q) {
    // Encoders cut the treble at a height that depends on the bitrate, and encoding again at a higher one does
    // not bring it back. Only cuts that are clear cliffs and well below what the bitrate allows are reported:
    // a file made from 256 kbit/s looks too much like a real 320 to accuse it.
    q.origin = 0;
    if (q.sampleRate >= 44100 && q.sampleRate <= 48000 && (q.lossless ? q.transcode : q.bitrate >= 224)) {
        const double hz = q.sampleRate / 2.0 / kSpectrumBins, db = 90 / 255.0;
        double drop = 0, at = 0, above = 0;
        for (size_t k = 24; k + 3 < kSpectrumBins; k++) {
            double d = (q.spectrum[k] - q.spectrum[k + 2]) * db;
            if (d > drop) { drop = d; at = ((double)k + 1.5) * hz; above = *std::max_element(q.spectrum.begin() + (long)k + 2, q.spectrum.end()) * db - 110; }
        }
        if (drop >= 20 && above < -75 && at > 14000 && at < 17000) q.origin = 128;
        else if (drop >= 25 && above < -85 && at >= 17000 && at < 19200) q.origin = 192;
        if (!q.lossless) { if (q.bitrate < q.origin * 3 / 2) q.origin = 0; q.transcode = q.origin > 0; }
    } else if (!q.lossless) q.transcode = false;
    // Bandwidth is what the ear can lose to compression; bitrate and format refine it.
    double bw = std::clamp((q.maxFreq - 8000.0) / 12000.0, 0.0, 1.0);
    double br = q.lossless ? 1 : std::clamp(((q.origin ? q.origin : q.bitrate) - 48.0) / 272.0, 0.0, 1.0);
    if (q.origin && !q.lossless) bw = std::min(bw, q.origin == 128 ? 0.7 : 0.9);     // whatever noise lies above the cut
    double r = 10 * (0.55 * bw + 0.45 * br);
    if (!q.lossless) r -= 0.5;                         // a lossless copy always wins
    if (q.transcode) r = q.lossless ? std::min(r, 6.0) - 0.5 : r - 0.2;               // the file it was made from is better
    r -= std::min(2.5, q.clipping * 10.0);
    r -= std::min(1.0, q.clicks * 0.05);
    if (q.channels == 1) r -= 0.5;
    if (q.absMax < 0.1f) r -= 1;
    q.rating = (float)std::clamp(r, 0.0, 10.0);
}

bool analyseTrack(Track& t, const std::atomic<bool>& cancel) {
    t.tags = readTags(t.path);
    t.error.clear();
    std::unique_ptr<QualityMeter> meter;
    std::unique_ptr<Resampler> rs;
    Fingerprinter fp;
    std::vector<float> mono, low;
    double seconds = 0;
    DecodeInfo info;
    auto sink = [&](const float* pcm, size_t frames, int ch, int rate) {
        if (cancel) return false;
        toMono(pcm, frames, ch, mono);
        if (!meter) { meter = std::make_unique<QualityMeter>(info.lossless); rs = std::make_unique<Resampler>(rate, kAnalysisRate); }
        meter->push(pcm, frames, ch, rate, mono);
        if (seconds < kMaxAnalysedSeconds) { low.clear(); rs->push(mono.data(), frames, low); fp.push(low); }
        seconds += (double)frames / rate;
        return true;
    };
    std::string err;
    bool ok = decodeAudio(t.path, info, sink, err);
    if (cancel) { t.error = "cancelled"; return false; }
    if (!ok || !meter) { t.error = err.empty() ? "cannot decode" : err; return false; }
    low.clear(); rs->flush(low); fp.push(low);
    fp.finish(t.fp, t.chroma);
    t.format = info.format;
    meter->finish(t.q, t.size, info.bitrate);
    return true;
}

bool buildSpectrogram(const std::string& path, int fftSize, int width, Spectrogram& out, std::string& error) {
    if (fftSize < 256 || fftSize > 32768 || (fftSize & (fftSize - 1)) || width < 1) { error = "bad parameters"; return false; }
    // Frames are pooled on the fly: whenever twice the width is reached, neighbours are merged.
    RealFFT fft(fftSize);
    std::vector<float> win = hann(fftSize), frame((size_t)fftSize), pw((size_t)fftSize / 2 + 1), buf, mono, acc;
    const size_t bins = (size_t)fftSize / 2;
    std::vector<std::vector<float>> cols;
    size_t pool = 1, inAcc = 0;
    double seconds = 0;
    int rateSeen = 0;
    DecodeInfo info;
    acc.assign(bins, 0);
    bool ok = decodeAudio(path, info, [&](const float* pcm, size_t n, int ch, int rate) {
        toMono(pcm, n, ch, mono);
        rateSeen = rate; seconds += (double)n / rate;
        buf.insert(buf.end(), mono.begin(), mono.end());
        size_t p = 0;
        for (; p + (size_t)fftSize <= buf.size(); p += (size_t)fftSize / 2) {
            for (size_t i = 0; i < (size_t)fftSize; i++) frame[i] = buf[p + i] * win[i];
            fft.power(frame.data(), pw.data());
            for (size_t k = 0; k < bins; k++) acc[k] = std::max(acc[k], pw[k]);
            if (++inAcc == pool) {
                cols.push_back(acc); std::fill(acc.begin(), acc.end(), 0.f); inAcc = 0;
                if (cols.size() >= 2 * (size_t)width) {
                    for (size_t c = 0; c < cols.size() / 2; c++)
                        for (size_t k = 0; k < bins; k++) cols[c][k] = std::max(cols[2 * c][k], cols[2 * c + 1][k]);
                    cols.resize(cols.size() / 2); pool *= 2;
                }
            }
        }
        buf.erase(buf.begin(), buf.begin() + (long)p);
        return true;
    }, error);
    if (!ok || cols.empty()) { if (error.empty()) error = "file too short"; return false; }
    out.width = (int)cols.size(); out.height = (int)bins; out.rate = rateSeen; out.duration = seconds;
    out.db.resize(cols.size() * bins);
    const float ref = 16.f / ((float)fftSize * (float)fftSize);
    for (size_t c = 0; c < cols.size(); c++)
        for (size_t k = 0; k < bins; k++) out.db[c * bins + k] = 10 * std::log10(cols[c][k] * ref + 1e-15f);
    return true;
}

}  // namespace tt
