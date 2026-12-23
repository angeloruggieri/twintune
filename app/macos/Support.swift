// Settings, localisation and formatting. SPDX-License-Identifier: MIT
import AppKit
import CTwintune

private let italian = Locale.preferredLanguages.first?.hasPrefix("it") ?? false
/// Minimal in-code localisation: English and Italian.
func L(_ en: String, _ it: String) -> String { italian ? it : en }

struct Folder: Codable, Identifiable, Equatable {
    var path: String
    var group = 0
    var id: String { path }
}

struct Settings: Codable, Equatable {
    var folders: [Folder] = []
    var usePrecise = true, useContent = true, useTags = false, useDuration = true, useSpeed = true
    var precise = 65.0, content = 85.0, tags = 90.0, duration = 20.0
    var threads = 0
    var moveFolder = ""
    var groupSort = GroupSort.similarity
    var tableView = false
    var window = "", inspector = true
    var hiddenColumns: [String] = ["pairs", "album", "bits", "step", "group", "samplerate", "channels", "clicks", "silence", "absmean", "absmax"]
    var autoPriorities: [Int] = [2, 9, 1, 3, 4, 6]
    var autoFormats: [String] = ["flac", "m4a", "wav", "aiff", "ape", "wv", "opus", "ogg", "mp3", "wma"]
    var autoFolders: [String] = []
    var autoUsePrecise = true, autoUseContent = false, autoUseTags = false
    var autoPrecise = 75.0, autoContent = 95.0, autoTags = 95.0

    init() {}
    // Unknown or missing keys never invalidate the whole file.
    init(from d: Decoder) throws {
        self.init()
        let c = try d.container(keyedBy: CodingKeys.self)
        func get<T: Decodable>(_ k: CodingKeys, _ v: inout T) { if let x = try? c.decode(T.self, forKey: k) { v = x } }
        get(.folders, &folders); get(.usePrecise, &usePrecise); get(.useContent, &useContent); get(.useTags, &useTags); get(.useDuration, &useDuration); get(.useSpeed, &useSpeed)
        get(.precise, &precise); get(.content, &content); get(.tags, &tags); get(.duration, &duration); get(.threads, &threads)
        get(.moveFolder, &moveFolder); get(.groupSort, &groupSort); get(.tableView, &tableView); get(.window, &window); get(.inspector, &inspector); get(.hiddenColumns, &hiddenColumns); get(.autoPriorities, &autoPriorities); get(.autoFormats, &autoFormats)
        // Files saved before the date was shown by default: follow the new default unless the user had chosen.
        if hiddenColumns == ["album", "bits", "samplerate", "channels", "clicks", "silence", "absmean", "absmax", "date"] { hiddenColumns = Settings().hiddenColumns }
        get(.autoFolders, &autoFolders); get(.autoUsePrecise, &autoUsePrecise); get(.autoUseContent, &autoUseContent); get(.autoUseTags, &autoUseTags)
        get(.autoPrecise, &autoPrecise); get(.autoContent, &autoContent); get(.autoTags, &autoTags)
    }
}

enum Place {
    /// Portable by design: data sits next to the app, so deleting the folder removes everything.
    /// Only an app placed in a system Applications folder uses ~/Library.
    static let data: URL = {
        let fm = FileManager.default
        if let i = CommandLine.arguments.firstIndex(of: "--data"), i + 1 < CommandLine.arguments.count {
            let u = URL(fileURLWithPath: CommandLine.arguments[i + 1]); try? fm.createDirectory(at: u, withIntermediateDirectories: true); return u
        }
        let parent = Bundle.main.bundleURL.deletingLastPathComponent()
        let installed = parent.path.hasPrefix("/Applications") || parent.path == NSHomeDirectory() + "/Applications" || parent.path.contains("/AppTranslocation/")
        let base = !installed && fm.isWritableFile(atPath: parent.path) ? parent
            : fm.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0]
        let u = base.appendingPathComponent(base == parent ? "Twintune Data" : "Twintune")
        try? fm.createDirectory(at: u, withIntermediateDirectories: true)
        return u
    }()
    static var settings: URL { data.appendingPathComponent("settings.json") }
    static var history: URL { data.appendingPathComponent("history.json") }
    static var cache: URL { data.appendingPathComponent("cache.db") }
    static var temp: URL { let u = data.appendingPathComponent("tmp"); try? FileManager.default.createDirectory(at: u, withIntermediateDirectories: true); return u }
}

/// Time left of an analysis. Songs already in the cache cost nothing: only the new ones count.
struct TimeLeft {
    private var first: (time: Double, done: Int64)?, seen: [(time: Double, done: Int64)] = []
    private(set) var seconds: Double?          // nil: too early to tell
    /// `done` includes the `cached` songs. `now` is a clock that stops while the computer sleeps.
    mutating func update(done: Int64, cached: Int64, total: Int64, now: Double) {
        if first == nil { first = (now, cached) }
        guard total > cached else { seconds = nil; return }
        if let l = seen.last, now - l.time < 1 { return }
        seen.append((now, done)); while seen.count > 2 && now - seen[1].time > 45 { seen.removeFirst() }
        let from = seen.count > 40 ? seen[0] : first!, t = now - from.time, n = Double(done - from.done)
        guard t >= 3, n >= 8 else { return }
        let left = Double(total - done) * t / n + 1 + Double(total) * 0.0007      // and the final comparison
        // Follows the measure without jumping back and forth.
        if let s = seconds { let expected = max(0, s - 1); seconds = expected + (left - expected) * 0.15 } else { seconds = left }
    }
    var text: String {
        guard let s = seconds else { return L("Estimating the time left…", "Calcolo del tempo rimanente…") }
        if s < 10 { return L("A few seconds left", "Pochi secondi rimasti") }
        if s < 55 { return L("Less than a minute left", "Meno di un minuto rimasto") }
        let m = Int((s / 60).rounded())
        if m < 60 { return m <= 1 ? L("About a minute left", "Circa un minuto rimasto") : L("About \(m) min left", "Circa \(m) min rimasti") }
        let q = Int((s / 300).rounded()) * 5
        return L("About \(q / 60) h\(q % 60 > 0 ? " \(q % 60) min" : "") left", "Circa \(q / 60) h\(q % 60 > 0 ? " \(q % 60) min" : "") rimaste")
    }
}

enum Fmt {
    static func time(_ s: Double) -> String { let t = Int(s.rounded()); return t >= 3600 ? String(format: "%d:%02d:%02d", t / 3600, t / 60 % 60, t % 60) : String(format: "%d:%02d", t / 60, t % 60) }
    /// Decimal separator of the user's region, like sizes and dates.
    static func num(_ v: Float, _ digits: Int = 1) -> String { String(format: "%.\(digits)f", locale: .current, v) }
    static func files(_ n: Int) -> String { L(n == 1 ? "1 file" : "\(n) files", "\(n) file") }
    static func size(_ b: Int64) -> String { ByteCountFormatter.string(fromByteCount: b, countStyle: .file) }
    private static let dates: DateFormatter = { let f = DateFormatter(); f.dateStyle = .short; f.timeStyle = .short; return f }()
    static func date(_ t: Int64) -> String { dates.string(from: Date(timeIntervalSince1970: TimeInterval(t))) }
}

func showAlert(_ title: String, _ text: String = "", buttons: [String] = ["OK"], style: NSAlert.Style = .informational) -> Int {
    let a = NSAlert(); a.messageText = title; a.informativeText = text; a.alertStyle = style
    buttons.forEach { a.addButton(withTitle: $0) }
    if style != .informational && buttons.count > 1 { a.buttons[0].hasDestructiveAction = true }
    return a.runModal().rawValue - NSApplication.ModalResponse.alertFirstButtonReturn.rawValue
}
