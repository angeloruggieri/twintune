// Fair listening: the same moment and the same volume for two songs. SPDX-License-Identifier: MIT
import Accelerate
import AVFoundation

extension Match {
    /// The same recording at another speed or in another key.
    var varied: Bool { speed != 1 || repitched }
    /// Where the moments of one song are in the other is known.
    var aligned: Bool { varied || precise > 0 }
    /// Speed of `song` compared with the other one.
    func pace(_ song: Int) -> Float { song == b ? speed : 1 / speed }
    func variation(_ song: Int) -> String? {
        if repitched { return L("Another key", "Altra tonalità") }
        guard speed != 1 else { return nil }
        let p = (pace(song) - 1) * 100
        return p > 0 ? L("\(Fmt.num(p))% faster", "\(Fmt.num(p))% più veloce") : L("\(Fmt.num(-p))% slower", "\(Fmt.num(-p))% più lento")
    }
    /// The moment of the other song where `song` is at `t`.
    func moment(_ t: Double, of song: Int) -> Double { !aligned ? t : song == b ? Double(offset) + t * Double(speed) : (t - Double(offset)) / Double(speed) }
}

enum Align {
    private static let rate = 11025.0
    /// The fingerprint places a moment within a couple of tenths of a second: the waveforms do the rest.
    /// Returns the seconds to add to `guess`, or nil when the two passages are not the same sound.
    static func refine(_ now: String, at t: Double, _ other: String, near guess: Double) -> Double? {
        let long = 1.5, reach = 0.45
        guard t >= 0, let x = read(now, t, long), let y = read(other, guess - reach, long + 2 * reach), x.count == Int(long * rate), y.count > x.count else { return nil }
        let n = x.count, lags = y.count - n + 1
        var c = [Float](repeating: 0, count: lags)
        vDSP_conv(y, 1, x, 1, &c, 1, vDSP_Length(lags), vDSP_Length(n))
        let ex = x.reduce(0.0) { $0 + Double($1 * $1) }
        var ey = y[0..<n].reduce(0.0) { $0 + Double($1 * $1) }, best = 0.0, at = 0
        guard ex > 1e-4 else { return nil }
        for k in 0..<lags {
            let v = Double(c[k]) / (ex * max(ey, 1e-6)).squareRoot()
            if v > best { best = v; at = k }
            if k + n < y.count { ey += Double(y[k + n] * y[k + n]) - Double(y[k] * y[k]) }
        }
        return best > 0.5 ? Double(at) / rate - reach : nil
    }
    /// Mono, low rate, with the bass turned down: what is left has sharper edges. Silence before the start.
    private static func read(_ path: String, _ from: Double, _ seconds: Double) -> [Float]? {
        guard let f = try? AVAudioFile(forReading: URL(fileURLWithPath: path)) else { return nil }
        let step = f.processingFormat.sampleRate / rate, lead = max(0, -from), count = Int(seconds * rate) + 1, first = Int(lead * rate)
        guard first < count, step >= 1 else { return nil }
        let start = AVAudioFramePosition(max(0, from) * f.processingFormat.sampleRate), want = AVAudioFrameCount(Double(count - first + 1) * step)
        guard start + AVAudioFramePosition(want) < f.length, let b = AVAudioPCMBuffer(pcmFormat: f.processingFormat, frameCapacity: want) else { return nil }
        f.framePosition = start
        guard (try? f.read(into: b, frameCount: want)) != nil, let d = b.floatChannelData else { return nil }
        let frames = Int(b.frameLength), channels = Int(f.processingFormat.channelCount)
        var out = [Float](repeating: 0, count: count)
        for k in first..<count {
            let i = Int(Double(k - first) * step), j = min(frames, Int(Double(k - first + 1) * step)); guard i < j else { break }
            var s: Float = 0; for c in 0..<channels { for q in i..<j { s += d[c][q] } }
            out[k] = s / Float((j - i) * channels)
        }
        return zip(out, out.dropFirst()).map { $1 - 0.95 * $0 }
    }
}
