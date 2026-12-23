// Cover art of the songs, read from the files. SPDX-License-Identifier: MIT
import AVFoundation
import ImageIO
import SwiftUI

/// Reads covers one at a time, so that a slow disk is never asked for many files at once.
actor ArtworkStore {
    static let shared = ArtworkStore()
    private final class Entry { let image: CGImage?; init(_ i: CGImage?) { image = i } }
    private let cache = { let c = NSCache<NSString, Entry>(); c.countLimit = 800; return c }()

    func image(_ path: String) async -> CGImage? {
        if let e = cache.object(forKey: path as NSString) { return e.image }
        if Task.isCancelled { return nil }
        var data: Data?
        if path.lowercased().hasSuffix(".flac") { data = Self.flac(path) }
        else {
            let items = (try? await AVURLAsset(url: URL(fileURLWithPath: path)).load(.commonMetadata)) ?? []
            if let i = AVMetadataItem.metadataItems(from: items, filteredByIdentifier: .commonIdentifierArtwork).first { data = try? await i.load(.dataValue) }
        }
        let options: [CFString: Any] = [kCGImageSourceCreateThumbnailFromImageAlways: true, kCGImageSourceThumbnailMaxPixelSize: 360, kCGImageSourceCreateThumbnailWithTransform: true]
        let image = data.flatMap { CGImageSourceCreateWithData($0 as CFData, nil) }.flatMap { CGImageSourceCreateThumbnailAtIndex($0, 0, options as CFDictionary) }
        cache.setObject(Entry(image), forKey: path as NSString)
        return image
    }

    /// The picture block of a FLAC file.
    private static func flac(_ path: String) -> Data? {
        guard let f = FileHandle(forReadingAtPath: path) else { return nil }
        defer { try? f.close() }
        func read(_ n: Int) -> [UInt8]? { guard n > 0, n < 32 << 20, let d = try? f.read(upToCount: n), d.count == n else { return nil }; return [UInt8](d) }
        guard read(4) == Array("fLaC".utf8) else { return nil }
        for _ in 0..<64 {
            guard let h = read(4) else { return nil }
            let size = Int(h[1]) << 16 | Int(h[2]) << 8 | Int(h[3])
            if h[0] & 0x7F == 6, let b = read(size) {
                var p = 4
                func word() -> Int? { guard p + 4 <= b.count else { return nil }; defer { p += 4 }; return Int(b[p]) << 24 | Int(b[p + 1]) << 16 | Int(b[p + 2]) << 8 | Int(b[p + 3]) }
                guard let mime = word(), mime < b.count else { return nil }; p += mime
                guard let text = word(), text < b.count else { return nil }; p += text + 16
                guard let n = word(), n > 0, p + n <= b.count else { return nil }
                return Data(b[p..<p + n])
            }
            if h[0] & 0x80 != 0 { return nil }
            guard let at = try? f.offset(), (try? f.seek(toOffset: at + UInt64(size))) != nil else { return nil }
        }
        return nil
    }
}

/// Cover with the play button over it, as in Music.
struct Artwork: View {
    @ObservedObject var model: Model
    let song: Int
    var ref: Int?
    var size: CGFloat = 40
    var playable = true
    @Local private var image: CGImage?
    @Local private var over = false
    // Drawn once more after a new search has emptied the songs.
    var body: some View { if song < model.songs.count { content } }
    @ViewBuilder private var content: some View {
        let s = model.songs[song], on = model.playingSong == song, shape = RoundedRectangle(cornerRadius: size > 80 ? 10 : 6, style: .continuous)
        ZStack {
            if let image { Image(decorative: image, scale: 2).resizable().aspectRatio(contentMode: .fill) }
            else { Rectangle().fill(.quaternary); Image(systemName: "music.note").font(.system(size: size * 0.4)).foregroundStyle(.tertiary) }
            if playable && (over || on) {
                Rectangle().fill(.black.opacity(0.45))
                Image(systemName: on && !model.paused ? (over ? "pause.fill" : "waveform") : "play.fill").font(.system(size: size * 0.36, weight: .semibold)).foregroundStyle(.white)
                    .symbolEffect(.variableColor.iterative, isActive: on && !model.paused && !over)
            }
        }
        .frame(width: size, height: size).clipShape(shape).overlay(shape.strokeBorder(.primary.opacity(0.1), lineWidth: 0.5))
        .contentShape(shape).onHover { over = $0 }
        .onTapGesture { if playable { on ? model.togglePlay() : model.play(song, with: ref) } }
        .task(id: s.path) { image = nil; image = await ArtworkStore.shared.image(s.path) }
        .accessibilityElement().accessibilityAddTraits(playable ? .isButton : .isImage)
        .accessibilityLabel(playable ? L("Play \(s.shown)", "Riproduci \(s.shown)") : L("Cover", "Copertina"))
        .accessibilityAction { if playable { on ? model.togglePlay() : model.play(song, with: ref) } }
    }
}
