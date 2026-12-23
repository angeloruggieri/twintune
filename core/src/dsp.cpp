// FFT, windowing and resampling. SPDX-License-Identifier: MIT
#include "core.hpp"
#include "simd.hpp"

#include <algorithm>
#include <cmath>
#include <mutex>
#include <thread>

namespace tt {

std::vector<float> hann(int n) {
    std::vector<float> w((size_t)n);
    for (int i = 0; i < n; i++) w[(size_t)i] = (float)(0.5 - 0.5 * std::cos(2 * M_PI * i / n));
    return w;
}

// Real FFT through a half-size complex radix-2 transform.
RealFFT::RealFFT(int n) : n_(n), cos_((size_t)n / 2), sin_((size_t)n / 2), re_((size_t)n / 2), im_((size_t)n / 2), rev_((size_t)n / 2) {
    int h = n / 2, bits = 0;
    while ((1 << bits) < h) bits++;
    for (int i = 0; i < h; i++) {
        cos_[(size_t)i] = (float)std::cos(2 * M_PI * i / n);
        sin_[(size_t)i] = (float)-std::sin(2 * M_PI * i / n);
        int r = 0;
        for (int b = 0; b < bits; b++) if (i >> b & 1) r |= 1 << (bits - 1 - b);
        rev_[(size_t)i] = r;
    }
}

void RealFFT::power(const float* in, float* out) {
    const int h = n_ / 2;
    float *re = re_.data(), *im = im_.data();
    for (int i = 0; i < h; i++) { int r = rev_[(size_t)i]; re[r] = in[2 * i]; im[r] = in[2 * i + 1]; }
    std::vector<float>& c = cos_; std::vector<float>& s = sin_;
    thread_local std::vector<float> wr, wi;
    for (int len = 2; len <= h; len <<= 1) {
        int half = len / 2, stride = n_ / len;
        wr.resize((size_t)half); wi.resize((size_t)half);
        for (int k = 0; k < half; k++) { wr[(size_t)k] = c[(size_t)(k * stride)]; wi[(size_t)k] = s[(size_t)(k * stride)]; }
        const float *pr = wr.data(), *pi = wi.data();
        for (int i = 0; i < h; i += len) {
            float *__restrict ar = re + i, *__restrict ai = im + i, *__restrict br = re + i + half, *__restrict bi = im + i + half;
            for (int k = 0; k < half; k++) {
                float tr = br[k] * pr[k] - bi[k] * pi[k], ti = br[k] * pi[k] + bi[k] * pr[k];
                br[k] = ar[k] - tr; bi[k] = ai[k] - ti;
                ar[k] += tr; ai[k] += ti;
            }
        }
    }
    out[0] = (re[0] + im[0]) * (re[0] + im[0]);
    out[h] = (re[0] - im[0]) * (re[0] - im[0]);
    for (int k = 1; k < h; k++) {
        float er = 0.5f * (re[k] + re[h - k]), ei = 0.5f * (im[k] - im[h - k]);
        float orr = 0.5f * (im[k] + im[h - k]), oi = -0.5f * (re[k] - re[h - k]);
        float tr = orr * c[(size_t)k] - oi * s[(size_t)k], ti = orr * s[(size_t)k] + oi * c[(size_t)k];
        float xr = er + tr, xi = ei + ti;
        out[k] = xr * xr + xi * xi;
    }
}

Resampler::Resampler(int inRate, int outRate) {
    step_ = (double)inRate / outRate;
    double cutoff = 0.92 * std::min(1.0, 1.0 / step_);     // relative to input Nyquist
    half_ = (int)std::ceil(12 / cutoff);
    int taps = 2 * half_;
    table_.resize((size_t)(kPhases * taps));
    for (int p = 0; p < kPhases; p++) {
        double frac = (double)p / kPhases, sum = 0;
        float* row = &table_[(size_t)(p * taps)];
        for (int i = 0; i < taps; i++) {
            double x = i - half_ + 1 - frac;
            double sinc = x == 0 ? 1 : std::sin(M_PI * x * cutoff) / (M_PI * x * cutoff);
            double u = x / half_, w = std::fabs(u) >= 1 ? 0 : 0.42 + 0.5 * std::cos(M_PI * u) + 0.08 * std::cos(2 * M_PI * u);
            row[i] = (float)(sinc * w); sum += row[i];
        }
        for (int i = 0; i < taps; i++) row[i] = (float)(row[i] / sum);
    }
    buf_.assign((size_t)half_, 0.f);
    pos_ = half_;
}

void Resampler::run(std::vector<float>& out) {
    const int taps = 2 * half_;
    while ((size_t)pos_ + (size_t)half_ + 1 < buf_.size()) {
        size_t ip = (size_t)pos_;
        int phase = std::min(kPhases - 1, (int)((pos_ - (double)ip) * kPhases + 0.5));
        const float* x = &buf_[ip - (size_t)half_ + 1];
        const float* h = &table_[(size_t)(phase * taps)];
        out.push_back(dotF32(x, h, (size_t)taps));
        pos_ += step_;
    }
    size_t keep = (size_t)pos_ - (size_t)half_;
    if (keep > 65536 && keep <= buf_.size()) { buf_.erase(buf_.begin(), buf_.begin() + (long)keep); pos_ -= (double)keep; }
}

void Resampler::push(const float* in, size_t n, std::vector<float>& out) { buf_.insert(buf_.end(), in, in + n); run(out); }
void Resampler::flush(std::vector<float>& out) { buf_.insert(buf_.end(), (size_t)half_ + 1, 0.f); run(out); }

void parallelFor(size_t n, int threads, const std::function<void(size_t)>& fn) {
    if (threads <= 0) threads = (int)std::max(1u, std::thread::hardware_concurrency());
    threads = (int)std::min<size_t>((size_t)threads, std::max<size_t>(1, n));
    std::atomic<size_t> next{0};
    auto work = [&] { for (size_t i; (i = next.fetch_add(1)) < n;) fn(i); };
    std::vector<std::thread> pool;
    for (int i = 1; i < threads; i++) pool.emplace_back(work);
    work();
    for (auto& t : pool) t.join();
}

}  // namespace tt
