// Audio decoding: AudioToolbox on Apple platforms, an ffmpeg child process everywhere else
// and for the formats the system cannot read (APE, WavPack, Musepack, TTA, Vorbis...).
// SPDX-License-Identifier: MIT
#include "core.hpp"

#include <algorithm>
#include <cstring>
#include <set>
#ifdef __APPLE__
#include <AudioToolbox/AudioToolbox.h>
#endif

namespace tt {

std::string extensionOf(const std::string& path) {
    size_t slash = path.find_last_of("/\\");
    size_t dot = path.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return "";
    std::string e = path.substr(dot + 1);
    for (char& c : e) c = (char)tolower((unsigned char)c);
    return e;
}

bool isAudioExtension(const std::string& e) {
    static const std::set<std::string> known = {
        "mp3", "mp2", "m4a", "m4b", "aac", "alac", "flac", "fla", "wav", "aif", "aiff", "aifc", "caf",
        "ogg", "oga", "opus", "ape", "wv", "mpc", "mp+", "mpp", "tta", "wma", "ac3", "dsf", "dff", "tak", "mka"};
    return known.count(e) > 0;
}

static bool losslessExtension(const std::string& e) {
    static const std::set<std::string> s = {"flac", "fla", "wav", "aif", "aiff", "aifc", "ape", "wv", "tta", "tak", "alac"};
    return s.count(e) > 0;
}

#ifdef __APPLE__
enum class NativeResult { ok, unsupported };

static NativeResult decodeNative(const std::string& path, DecodeInfo& info, const PcmSink& sink) {
    CFURLRef url = CFURLCreateFromFileSystemRepresentation(nullptr, (const UInt8*)path.data(), (CFIndex)path.size(), false);
    if (!url) return NativeResult::unsupported;
    ExtAudioFileRef f = nullptr;
    OSStatus st = ExtAudioFileOpenURL(url, &f);
    CFRelease(url);
    if (st != noErr || !f) return NativeResult::unsupported;
    struct Closer { ExtAudioFileRef f; ~Closer() { ExtAudioFileDispose(f); } } closer{f};

    AudioStreamBasicDescription in{};
    UInt32 sz = sizeof in;
    if (ExtAudioFileGetProperty(f, kExtAudioFileProperty_FileDataFormat, &sz, &in) != noErr) return NativeResult::unsupported;
    if (in.mSampleRate < 4000 || in.mSampleRate > 800000 || in.mChannelsPerFrame < 1 || in.mChannelsPerFrame > 32)
        return NativeResult::unsupported;
    AudioStreamBasicDescription out{};
    out.mSampleRate = in.mSampleRate;
    out.mFormatID = kAudioFormatLinearPCM;
    out.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked | kAudioFormatFlagsNativeEndian;
    out.mChannelsPerFrame = in.mChannelsPerFrame;
    out.mBitsPerChannel = 32;
    out.mFramesPerPacket = 1;
    out.mBytesPerFrame = out.mBytesPerPacket = 4 * in.mChannelsPerFrame;
    if (ExtAudioFileSetProperty(f, kExtAudioFileProperty_ClientDataFormat, sizeof out, &out) != noErr) return NativeResult::unsupported;

    AudioFileID af = nullptr;
    sz = sizeof af;
    UInt32 rate = 0;
    if (ExtAudioFileGetProperty(f, kExtAudioFileProperty_AudioFile, &sz, &af) == noErr && af) {
        sz = sizeof rate;
        if (AudioFileGetProperty(af, kAudioFilePropertyBitRate, &sz, &rate) != noErr) rate = 0;
    }
    info.sampleRate = (int)in.mSampleRate;
    info.channels = (int)in.mChannelsPerFrame;
    info.bitrate = (int)((rate + 500) / 1000);
    info.lossless = in.mFormatID == kAudioFormatLinearPCM || in.mFormatID == kAudioFormatAppleLossless || in.mFormatID == kAudioFormatFLAC;
    if (in.mFormatID == kAudioFormatAppleLossless) info.format = "ALAC";

    const UInt32 kFrames = 16384;
    std::vector<float> buf((size_t)kFrames * in.mChannelsPerFrame);
    size_t total = 0;
    for (;;) {
        AudioBufferList abl;
        abl.mNumberBuffers = 1;
        abl.mBuffers[0].mNumberChannels = in.mChannelsPerFrame;
        abl.mBuffers[0].mDataByteSize = (UInt32)(buf.size() * 4);
        abl.mBuffers[0].mData = buf.data();
        UInt32 n = kFrames;
        st = ExtAudioFileRead(f, &n, &abl);
        // Nothing delivered yet: ffmpeg may still cope. Otherwise keep the readable part.
        if (st != noErr) { if (total == 0) return NativeResult::unsupported; break; }
        if (n == 0) break;
        total += n;
        if (!sink(buf.data(), n, info.channels, info.sampleRate)) break;
    }
    return total ? NativeResult::ok : NativeResult::unsupported;
}
#endif

static uint32_t le32(const uint8_t* p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

static bool decodeFfmpeg(const std::string& path, DecodeInfo& info, const PcmSink& sink, std::string& error) {
    std::string ff = findFfmpeg();
    if (ff.empty()) { error = "unsupported format (install ffmpeg to read it)"; return false; }
    // A float WAV stream carries rate and channel count in its header.
    std::vector<uint8_t> pend;
    bool header = false, bad = false;
    size_t total = 0;
    std::vector<float> f;
    int rc = runProcess({ff, "-nostdin", "-v", "error", "-i", "file:" + path, "-map", "0:a:0", "-c:a", "pcm_f32le", "-f", "wav", "-"},
        [&](const uint8_t* d, size_t n) {
            pend.insert(pend.end(), d, d + n);
            if (!header) {
                if (pend.size() < 12) return true;
                if (memcmp(pend.data(), "RIFF", 4) && memcmp(pend.data(), "RF64", 4)) { bad = true; return false; }
                size_t p = 12;
                for (;;) {
                    if (p + 8 > pend.size()) return true;
                    uint32_t len = le32(&pend[p + 4]);
                    if (!memcmp(&pend[p], "data", 4)) { p += 8; break; }
                    if (len > (1u << 20)) { bad = true; return false; }
                    if (p + 8 + len > pend.size()) return true;
                    if (!memcmp(&pend[p], "fmt ", 4) && len >= 16) {
                        info.channels = pend[p + 10] | pend[p + 11] << 8;
                        info.sampleRate = (int)le32(&pend[p + 12]);
                    }
                    p += 8 + len + (len & 1);
                }
                if (info.channels < 1 || info.channels > 32 || info.sampleRate < 4000 || info.sampleRate > 800000) { bad = true; return false; }
                header = true;
                pend.erase(pend.begin(), pend.begin() + (long)p);
            }
            size_t fb = 4 * (size_t)info.channels, frames = pend.size() / fb;
            if (!frames) return true;
            f.resize(frames * (size_t)info.channels);
            memcpy(f.data(), pend.data(), frames * fb);
            pend.erase(pend.begin(), pend.begin() + (long)(frames * fb));
            total += frames;
            return sink(f.data(), frames, info.channels, info.sampleRate);
        });
    if (bad || !total) { error = rc < 0 ? "cannot run ffmpeg" : "cannot decode"; return false; }
    return true;
}

bool decodeAudio(const std::string& path, DecodeInfo& info, const PcmSink& sink, std::string& error) {
    std::string ext = extensionOf(path);
    info = {};
    info.lossless = losslessExtension(ext);
    info.format = ext;
    for (char& c : info.format) c = (char)toupper((unsigned char)c);
#ifdef __APPLE__
    DecodeInfo native = info;
    if (decodeNative(path, native, sink) == NativeResult::ok) { info = native; return true; }
#endif
    return decodeFfmpeg(path, info, sink, error);
}

}  // namespace tt
