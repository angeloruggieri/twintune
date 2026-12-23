// Application state and every file operation. SPDX-License-Identifier: MIT
import AppKit
import AVFoundation
import Combine
import CTwintune

struct Song {
    let id: Int64, path: String, name: String, folder: String, ext: String
    let size: Int64, mtime: Int64, format: String, error: String
    var artist, title, album, year, track, genre, comment: String
    let duration: Double
    let folderGroup: Int
    let sampleRate, channels, bitrate, bits, clicks: Int
    let origin: Int                        // kbit/s of the file it was probably made from, 0 = nothing suspicious
    let clipping, silence, absMean, absMax, maxFreq, rating: Float
    let transcode, ready: Bool             // not ready: found but not analysed yet
    let spectrum: [UInt8]

    init(_ t: tt_track) {
        id = t.id; path = String(cString: t.path)
        let u = path as NSString
        name = u.lastPathComponent; folder = u.deletingLastPathComponent; ext = u.pathExtension.lowercased()
        size = t.size; mtime = t.mtime; format = String(cString: t.format); error = String(cString: t.error)
        artist = String(cString: t.artist); title = String(cString: t.title); album = String(cString: t.album); year = String(cString: t.year)
        track = String(cString: t.track); genre = String(cString: t.genre); comment = String(cString: t.comment)
        duration = t.duration; folderGroup = Int(t.group); sampleRate = Int(t.sample_rate); channels = Int(t.channels); bitrate = Int(t.bitrate); bits = Int(t.bits); clicks = Int(t.clicks); origin = Int(t.origin)
        clipping = t.clipping; silence = t.silence; absMean = t.abs_mean; absMax = t.abs_max; maxFreq = t.max_freq; rating = t.rating; transcode = t.transcode != 0; ready = t.ready != 0
        spectrum = withUnsafeBytes(of: t.spectrum) { Array($0) }
    }
    func inside(_ root: String) -> Bool { path.hasPrefix(root.hasSuffix("/") ? root : root + "/") }
}

/// `best` ranks the match and only counts the methods chosen for the search.
struct Match { let a, b: Int; let content, precise, tags, best, speed, offset: Float; let repitched: Bool; var key: PairKey { PairKey(a, b) } }
/// Two songs, whatever the order. Unlike the position of a match, it stays valid when results are updated.
struct PairKey: Hashable { let a, b: Int; init(_ x: Int, _ y: Int) { a = min(x, y); b = max(x, y) } }
/// One table row. `ref` is the reference song of the group, -1 in the list of all songs; the reference itself has no match.
struct Row { let group: Int, ref: Int, song: Int, match: Match?; var spot: Spot { Spot(ref: ref, song: song) } }

enum Mode: Int { case duplicates, analysis }
enum Page: Hashable { case duplicates, analysis, folder(String) }

/// Carries the partial results from the engine to the interface.
final class PartialBox: @unchecked Sendable {
    let send: ([Song], [Match]) -> Void, tags: Bool
    init(tags: Bool, _ f: @escaping ([Song], [Match]) -> Void) { self.tags = tags; send = f }
    static func match(_ p: tt_pair, _ tags: Bool) -> Match { Match(a: Int(p.a), b: Int(p.b), content: p.content, precise: p.precise, tags: p.tags, best: max(p.content, p.precise, tags ? p.tags : -1), speed: p.speed, offset: p.offset, repitched: p.repitched != 0) }
}

/// Filled by the engine threads, polled by the interface.
final class ProgressBox: @unchecked Sendable {
    private let lock = NSLock()
    private var v = (stage: Int32(0), done: Int64(0), total: Int64(0), file: ""), cached: Int64?
    func set(_ s: Int32, _ d: Int64, _ t: Int64, _ f: String) { lock.lock(); if s == 1 && cached == nil { cached = d }; if s > v.stage || d >= v.done { v = (s, d, t, f) }; lock.unlock() }
    /// Songs that needed no analysis.
    var known: Int64 { lock.lock(); defer { lock.unlock() }; return cached ?? 0 }
    func get() -> (stage: Int32, done: Int64, total: Int64, file: String) { lock.lock(); defer { lock.unlock() }; return v }
}

/// What changes many times a second, apart from the model so that the lists are not redrawn with it.
@MainActor final class Live: ObservableObject {
    @Published var line = ""                 // scan
    @Published var remaining = ""
    @Published var current = ""
    @Published var fraction = 0.0
    @Published var position = 0.0            // player
}

@MainActor final class Model: ObservableObject {
    let live = Live()
    @Published var settings = Settings() { didSet { if settings != oldValue { saveSoon(); if settings.groupSort != oldValue.groupSort { rebuildGroups(resort: true) } } } }
    @Published var page = Page.duplicates { didSet { if page != oldValue { selected = []; version += 1 } } }
    var isDuplicates: Bool { page == .duplicates }
    @Published var running = false
    @Published var showAuto = false
    var layout = 0                        // bumped when the table must adopt a new grouping or order
    @Published var status = ""
    @Published var version = 0            // bumped whenever a table must reload
    @Published var cacheInfo = ""
    @Published var playing: String?
    @Published var playingSong: Int?
    @Published var groups: [SimilarGroup] = []
    @Published var selected = Set<Spot>()
    @Published var unsorted = false         // results arrived while the user was working: order kept, new ones at the end
    @Published var analysed = 0             // songs with results so far
    var folderCounts: [String: Int] = [:]
    var placed: [Int: Int] = [:]            // position of each reference, to keep the list still
    var scan = 0                            // a song index is valid within one scan
    @Published var scrollTarget: Spot?
    var pinned: [Int] = []                  // references chosen by the user, latest first
    @Published var filter = "" { didSet { if filter != oldValue { rebuildGroups() } } }
    var hubs = Set<Int>()
    var pairCounts: [Int] = []              // per song, without ignored pairs and removed files

    @Published var history = Model.loadHistory()       // latest first
    weak var undo: UndoManager?

    let engine: OpaquePointer
    var songs: [Song] = [], matches: [Match] = []
    var hasDuplicates = false
    var marks = Set<Int>(), gone = Set<Int>(), ignored = Set<PairKey>()
    private var saveTimer: Timer?, poll: Timer?, player: AVAudioPlayer?, timeLeft = TimeLeft(), mode = Mode.duplicates

    init?() {
        var err = [CChar](repeating: 0, count: 512)
        guard let e = tt_open(Place.cache.path, &err, 512) else {
            _ = showAlert(L("Cannot open the cache", "Impossibile aprire la cache"), String(cString: err) + "\n" + Place.cache.path, style: .critical); return nil
        }
        engine = e
        if let d = try? Data(contentsOf: Place.settings), let s = try? JSONDecoder().decode(Settings.self, from: d) { settings = s }
        refreshCacheInfo()
    }

    private func saveSoon() { saveTimer?.invalidate(); saveTimer = .scheduledTimer(withTimeInterval: 0.5, repeats: false) { _ in Task { @MainActor in self.save() } } }
    func save() {
        let e = JSONEncoder(); e.outputFormatting = [.prettyPrinted, .sortedKeys]
        try? e.encode(settings).write(to: Place.settings, options: .atomic)
    }
    func refreshCacheInfo() {
        guard !running else { return }
        cacheInfo = L("\(tt_cache_count(engine)) songs, \(Fmt.size(tt_cache_bytes(engine))) – \(tt_ignore_count(engine)) ignored pairs",
                      "\(tt_cache_count(engine)) brani, \(Fmt.size(tt_cache_bytes(engine))) – \(tt_ignore_count(engine)) coppie ignorate")
    }

    // MARK: folders
    func addFolders(_ paths: [String]) { for p in paths where !settings.folders.contains(where: { $0.path == p }) { settings.folders.append(Folder(path: p)) } }
    func pickFolders() {
        let p = NSOpenPanel(); p.canChooseDirectories = true; p.canChooseFiles = false; p.allowsMultipleSelection = true
        if p.runModal() == .OK { addFolders(p.urls.map(\.path)) }
    }

    // MARK: scanning
    func start(_ mode: Mode, completion: (() -> Void)? = nil) {
        guard !running else { return }
        let s = settings
        let present = s.folders.filter { FileManager.default.fileExists(atPath: $0.path) }
        guard !present.isEmpty else {
            _ = showAlert(L("No folder to scan", "Nessuna cartella da analizzare"), s.folders.isEmpty ? L("Add at least one music folder.", "Aggiungi almeno una cartella di musica.") : L("Folders not reachable. Check that the disk is connected.", "Cartelle non raggiungibili. Verifica che il disco sia collegato."))
            if s.folders.isEmpty { pickFolders() }; return
        }
        if mode == .duplicates && !s.usePrecise && !s.useContent && !s.useTags { _ = showAlert(L("Enable at least one comparison method", "Attiva almeno un metodo di confronto")); Windows.settings(self); return }
        if !marks.isEmpty && completion == nil && showAlert(L("Search again?", "Ripetere la ricerca?"), L("The marks on \(Fmt.files(marks.count)) will be removed.", "I segni su \(Fmt.files(marks.count)) andranno persi."), buttons: [L("Search Again", "Ripeti"), L("Cancel", "Annulla")]) != 0 { return }
        running = true; stopping = false; live.fraction = 0; live.remaining = ""; live.current = ""; live.line = L("Listing files…", "Elenco dei file…"); status = ""; timeLeft = TimeLeft()
        songs = []; matches = []; marks = []; gone = []; ignored = []; selected = []; edited = []; groups = []; pinned = []; hubs = []; placed = [:]
        folderCounts = [:]; analysed = 0; unsorted = false; hasDuplicates = false; corrections = [:]; stopPlaying(); scan += 1; version += 1
        self.mode = mode; if mode == .analysis && page == .duplicates { page = .analysis }
        let id = scan
        let missing = s.folders.count - present.count
        let box = ProgressBox()
        nonisolated(unsafe) let e = engine
        poll = .scheduledTimer(withTimeInterval: 0.1, repeats: true) { _ in Task { @MainActor in self.show(box) } }
        Thread.detachNewThread {
            var o = tt_options(); tt_default_options(&o)
            o.use_precise = s.usePrecise ? 1 : 0; o.use_content = s.useContent ? 1 : 0; o.use_tags = s.useTags ? 1 : 0; o.use_duration = s.useDuration ? 1 : 0; o.use_speed = s.useSpeed && (s.usePrecise || s.useContent) ? 1 : 0
            o.precise = Float(s.precise); o.content = Float(s.content); o.tags = Float(s.tags); o.duration_pct = Float(s.duration); o.threads = Int32(s.threads)
            let names = present.map { strdup($0.path)! }
            let roots = zip(names, present).map { tt_root(path: $0, group: Int32($1.group)) }
            let cb: tt_progress = { ctx, stage, done, total, file in
                Unmanaged<ProgressBox>.fromOpaque(ctx!).takeUnretainedValue().set(stage, done, total, file.map { String(cString: $0) } ?? "")
            }
            let ctx = Unmanaged.passUnretained(box).toOpaque()
            // Results so far: they can be used while the analysis goes on.
            let partial = PartialBox(tags: s.useTags) { songs, matches in
                DispatchQueue.main.async { MainActor.assumeIsolated { self.whenIdle { if self.running && self.scan == id { self.receive(songs, matches, final: false) } } } }
            }
            tt_set_partial(e, { c, t, n, p, m in
                let b = Unmanaged<PartialBox>.fromOpaque(c!).takeUnretainedValue()
                b.send((0..<Int(n)).map { Song(t![$0]) }, (0..<Int(m)).map { PartialBox.match(p![$0], b.tags) })
            }, Unmanaged.passUnretained(partial).toOpaque())
            let ok = withExtendedLifetime((box, partial)) { mode == .duplicates ? tt_scan(e, roots, Int32(roots.count), &o, cb, ctx) : tt_analyse(e, roots, Int32(roots.count), &o, cb, ctx) }
            tt_set_partial(e, nil, nil)
            names.forEach { free($0) }
            let songs = (0..<Int(tt_track_count(e))).map { Song(tt_tracks(e)[$0]) }
            let matches = (0..<Int(tt_pair_count(e))).map { PartialBox.match(tt_pairs(e)[$0], s.useTags) }
            DispatchQueue.main.async { MainActor.assumeIsolated { self.whenIdle {
                self.poll?.invalidate(); self.running = false; self.live.fraction = 0
                // When stopped, what was already found stays on screen and can be used.
                if ok != 0 { self.receive(songs, matches, final: true) }
                if !NSApp.isActive { NSApp.requestUserAttention(.informationalRequest) }
                let errors = self.songs.filter { !$0.error.isEmpty }.count
                self.status = ok == 0 ? L("Stopped at \(self.analysed.formatted()) of \(self.songs.count.formatted())", "Interrotto a \(self.analysed.formatted()) di \(self.songs.count.formatted())") : ""
                if errors > 0 { self.status += (self.status.isEmpty ? "" : " · ") + L("\(errors) unreadable", errors == 1 ? "1 illeggibile" : "\(errors) illeggibili") }
                if missing > 0 { self.status += (self.status.isEmpty ? "" : " · ") + L("\(missing) folders not reachable", missing == 1 ? "1 cartella non raggiungibile" : "\(missing) cartelle non raggiungibili") }
                self.version += 1; self.refreshCacheInfo(); completion?()
            } } }
        }
    }
    /// Runs `f` as soon as no mouse button is down: rows never move under a click.
    private func whenIdle(_ f: @escaping () -> Void) {
        if NSEvent.pressedMouseButtons == 0 { f() } else { DispatchQueue.main.asyncAfter(deadline: .now() + 0.15) { MainActor.assumeIsolated { self.whenIdle(f) } } }
    }
    func receive(_ new: [Song], _ found: [Match], final: Bool) {
        let touched = !marks.isEmpty || !selected.isEmpty || !gone.isEmpty || !ignored.isEmpty, before = groups.count
        var list = new
        for i in edited.union(gone) where i < list.count && i < songs.count { list[i] = songs[i] }     // tags written and files moved since
        songs = list; matches = found; hasDuplicates = mode == .duplicates
        analysed = songs.reduce(0) { $0 + ($1.ready ? 1 : 0) }
        folderCounts = Dictionary(uniqueKeysWithValues: settings.folders.map { f in (f.path, songs.reduce(0) { $0 + ($1.ready && $1.inside(f.path) ? 1 : 0) }) })
        rebuildGroups(resort: before == 0 || final && !touched)
        if final && touched && before > 0 { unsorted = true }
        layout += 1; version += 1
    }
    private var stopping = false
    func stop() { guard running else { return }; stopping = true; tt_cancel(engine); live.line = L("Stopping…", "Interruzione…"); live.remaining = "" }
    private func show(_ box: ProgressBox) {
        guard running, !stopping else { return }
        let p = box.get(), name = (p.file as NSString).lastPathComponent
        switch p.stage {
        case 0: live.line = L("Listing files…", "Elenco dei file…"); live.fraction = 0
        case 1:
            let known = box.known, new = p.total - known
            live.line = L("\(p.done.formatted()) of \(p.total.formatted()) songs", "\(p.done.formatted()) di \(p.total.formatted()) brani"); live.current = name
            live.fraction = new > 0 ? 0.95 * Double(p.done - known) / Double(new) : 0
            timeLeft.update(done: p.done, cached: known, total: p.total, now: ProcessInfo.processInfo.systemUptime)
            let text = new > 0 ? timeLeft.text : ""; if live.remaining != text { live.remaining = text }
        default: live.line = L("Final comparison…", "Confronto finale…"); live.current = ""; live.fraction = 0.95 + 0.05 * Double(p.done) / 1000; live.remaining = L("A few seconds left", "Pochi secondi rimasti")
        }
    }

    // MARK: marks
    var liveMatches: [Match] { matches.filter { !ignored.contains($0.key) && !gone.contains($0.a) && !gone.contains($0.b) } }
    func toggle(_ songs: [Int]) { let on = !songs.allSatisfy(marks.contains); for s in songs { if on { marks.insert(s) } else { marks.remove(s) } }; rebuildGroups(); version += 1 }
    func unmarkAll() { marks = []; rebuildGroups(); version += 1 }
    func invert(_ visible: [Int]) { for s in Set(visible) { if marks.remove(s) == nil { marks.insert(s) } }; rebuildGroups(); version += 1 }
    var markedSize: Int64 { marks.reduce(0) { $0 + songs[$1].size } }

    func automark() {
        guard !songs.isEmpty else { return }
        let s = settings
        var o = tt_automark_options()
        o.precise = s.autoUsePrecise && s.usePrecise ? Float(s.autoPrecise) : -1
        o.content = s.autoUseContent && s.useContent ? Float(s.autoContent) : -1
        o.tags = s.autoUseTags ? Float(s.autoTags) : -1
        let folders = s.autoFolders.map { UnsafePointer(strdup($0)!) as UnsafePointer<CChar>? }, formats = s.autoFormats.map { UnsafePointer(strdup($0)!) as UnsafePointer<CChar>? }
        let pr = s.autoPriorities.map(Int32.init)
        var skip = [UInt8](repeating: 0, count: songs.count), out = skip
        for g in gone { skip[g] = 1 }
        folders.withUnsafeBufferPointer { f in formats.withUnsafeBufferPointer { x in pr.withUnsafeBufferPointer { p in
            o.folders = f.baseAddress; o.folder_count = Int32(f.count); o.formats = x.baseAddress; o.format_count = Int32(x.count); o.priorities = p.baseAddress; o.priority_count = Int32(p.count)
            _ = tt_automark(engine, &o, skip, &out, Int32(skip.count))
        } } }
        (folders + formats).forEach { free(UnsafeMutablePointer(mutating: $0)) }
        marks = Set(out.indices.filter { out[$0] == 1 && !gone.contains($0) })
        // The engine does not know about pairs ignored after the scan: keep only marks that
        // still have an unmarked counterpart.
        let unsafe = withoutCounterpart(); marks.subtract(unsafe)
        status = marks.isEmpty ? L("No file to mark with these criteria", "Nessun file da segnare con questi criteri") : ""; rebuildGroups(); version += 1
    }
    /// Marked songs whose similar songs are all marked as well: removing them loses the song.
    func withoutCounterpart() -> Set<Int> {
        var safe = Set<Int>()
        for m in liveMatches { if !marks.contains(m.a) { safe.insert(m.b) }; if !marks.contains(m.b) { safe.insert(m.a) } }
        return marks.subtracting(safe)
    }

    func ignore(_ list: [PairKey]) {
        for p in list { tt_ignore(engine, songs[p.a].id, songs[p.b].id); ignored.insert(p) }
        rebuildGroups(); version += 1; refreshCacheInfo()
    }
    private func unchanged(_ s: Song) -> Bool { s.path.withCString { p in var t = tt_track(); t.path = p; t.size = s.size; t.mtime = s.mtime; return tt_unchanged(&t) != 0 } }

    // MARK: files
    private func confirm(_ list: [Int], _ verb: String, _ where_: String) -> Bool {
        var text = where_
        if hasDuplicates {                    // whatever the tab: marks are shared
            let lost = withoutCounterpart().intersection(list)
            if !lost.isEmpty { text += L("\n\nNo other copy would be left for \(lost.count) of them:\n", "\n\nPer \(lost.count) di questi non resterebbe nessun'altra copia:\n") + lost.prefix(5).map { "• " + songs[$0].name }.joined(separator: "\n") }
        }
        if !filter.isEmpty {
            let shown = !isDuplicates ? Set(listed) : Set(groups.flatMap { [$0.ref] + $0.items.map(\.song) })
            let hidden = list.filter { !shown.contains($0) }.count
            if hidden > 0 { text += L("\n\n\(hidden) of them are hidden by the filter “\(filter)”.", "\n\nDi questi, \(hidden) sono nascosti dal filtro “\(filter)”.") }
        }
        let size = Fmt.size(list.reduce(0) { $0 + songs[$1].size })
        return showAlert("\(verb): \(Fmt.files(list.count)) (\(size))?", text, buttons: [verb, L("Cancel", "Annulla")], style: .warning) == 0
    }
    private func forEach(_ list: [Int], _ verb: String, trash: Bool, _ body: (Song) throws -> URL?) {
        var done = 0, problems: [String] = [], past: [Past] = []
        let batch = UUID(), now = Date()
        for i in list {
            let s = songs[i]
            // The analysis must still describe the file about to be touched.
            guard edited.contains(i) ? FileManager.default.fileExists(atPath: s.path) : unchanged(s) else { problems.append(s.name + L(": changed or missing since the scan", ": modificato o assente dopo la scansione")); continue }
            do {
                if let to = try body(s) { past.append(Past(batch: batch, date: now, trash: trash, from: s.path, to: to.path, size: s.size)) }
                gone.insert(i); marks.remove(i); done += 1
            } catch { problems.append(s.name + ": " + error.localizedDescription) }
        }
        remember(past); rebuildGroups(); version += 1
        status = verb + ": " + Fmt.files(done)
        if !problems.isEmpty { _ = showAlert(L("\(problems.count) files were left in place", "\(problems.count) file non sono stati toccati"), problems.prefix(12).joined(separator: "\n"), style: .warning) }
    }
    func trashMarked() {
        let list = marks.sorted(); guard !list.isEmpty, confirm(list, L("Move to Trash", "Sposta nel Cestino"), L("Files can be restored from the History window.", "I file si possono ripristinare dalla Cronologia.")) else { return }
        stopPlaying()
        forEach(list, L("Moved to the Trash", "Spostati nel Cestino"), trash: true) { var to: NSURL?; try FileManager.default.trashItem(at: URL(fileURLWithPath: $0.path), resultingItemURL: &to); return to as URL? }
    }
    func moveMarked() {
        let list = marks.sorted(); guard !list.isEmpty else { return }
        let p = NSOpenPanel(); p.canChooseDirectories = true; p.canChooseFiles = false; p.canCreateDirectories = true; p.prompt = L("Move here", "Sposta qui")
        if !settings.moveFolder.isEmpty { p.directoryURL = URL(fileURLWithPath: settings.moveFolder) }
        guard p.runModal() == .OK, let dir = p.url, confirm(list, L("Move", "Sposta"), L("Destination: ", "Destinazione: ") + dir.path) else { return }
        settings.moveFolder = dir.path; stopPlaying(); moveFiles(list, to: dir)
    }
    func moveFiles(_ list: [Int], to dir: URL) {
        forEach(list, L("Moved", "Spostati"), trash: false) { s in
            // Never overwrite: add a number when the name is taken.
            let base = (s.name as NSString).deletingPathExtension, ext = (s.name as NSString).pathExtension
            var to = dir.appendingPathComponent(s.name), n = 2
            while FileManager.default.fileExists(atPath: to.path) { to = dir.appendingPathComponent("\(base) (\(n)).\(ext)"); n += 1 }
            try FileManager.default.moveItem(at: URL(fileURLWithPath: s.path), to: to)
            tt_file_moved(engine, s.path, to.path); return to
        }
    }
    func matchesFilter(_ s: Song) -> Bool {
        let t = (s.path + " " + s.artist + " " + s.title + " " + s.album).lowercased()
        return filter.lowercased().split(separator: " ").allSatisfy { t.contains($0) }
    }
    /// Songs of the page on screen: all of them or one folder.
    var listed: [Int] {
        if let l = listedFor, l.version == version, l.filter == filter, l.page == page { return l.songs }
        let songs = findListed(); listedFor = (version, filter, page, songs); return songs
    }
    private var listedFor: (version: Int, filter: String, page: Page, songs: [Int])?
    private func findListed() -> [Int] {
        var root: String?; if case .folder(let p) = page { root = p }
        return songs.indices.filter { songs[$0].ready && !gone.contains($0) && (root == nil || songs[$0].inside(root!)) && (filter.isEmpty || matchesFilter(songs[$0])) }
    }
    func reveal(_ list: [Int]) { NSWorkspace.shared.activateFileViewerSelecting(list.prefix(20).map { URL(fileURLWithPath: songs[$0].path) }) }

    func export() {
        let p = NSSavePanel(); p.nameFieldStringValue = "twintune.csv"
        guard p.runModal() == .OK, let u = p.url else { return }
        func q(_ s: String) -> String {
            // Neutralise spreadsheet formulas hidden in tags.
            let t = s.first.map { "=+-@".contains($0) } == true ? "'" + s : s
            return "\"" + t.replacingOccurrences(of: "\"", with: "\"\"") + "\"" }
        func pct(_ v: Float?) -> String { v.map { $0 < 0 ? "" : String(format: "%.1f", $0) } ?? "" }
        let stamp = DateFormatter(); stamp.locale = Locale(identifier: "en_US_POSIX"); stamp.dateFormat = "yyyy-MM-dd HH:mm:ss"
        var out = "group,precise,content,tags,marked,path,artist,title,album,duration,bitrate,format,sample_rate,max_freq,clipping,rating,size,modified,folder_group,pairs,speed,other_key,source_bitrate\n"
        let rows = !isDuplicates ? listed.enumerated().map { Row(group: $0.offset, ref: -1, song: $0.element, match: nil) } : groupRows
        for r in rows where !gone.contains(r.song) {
            let s = songs[r.song], m = r.match
            out += "\(r.group + 1),\(pct(m?.precise)),\(pct(m?.content)),\(pct(m?.tags)),\(marks.contains(r.song) ? 1 : 0),\(q(s.path)),\(q(s.artist)),\(q(s.title)),\(q(s.album)),\(String(format: "%.1f", s.duration)),\(s.bitrate),\(s.format),\(s.sampleRate),\(Int(s.maxFreq)),\(s.clipping),\(s.rating),\(s.size),\(stamp.string(from: Date(timeIntervalSince1970: TimeInterval(s.mtime)))),\(s.folderGroup),\(!isDuplicates ? "" : String(pairCounts[r.song])),\(m.map { String(format: "%.4f", $0.pace(r.song)) } ?? ""),\(m.map { $0.repitched ? "1" : "0" } ?? ""),\(s.origin > 0 ? String(s.origin) : "")\n"
        }
        do { try out.write(to: u, atomically: true, encoding: .utf8) } catch { _ = showAlert(L("Export failed", "Esportazione non riuscita"), error.localizedDescription) }
    }

    /// Writes the tags and returns an error message, or nil.
    func writeTags(_ i: Int, _ v: [String]) -> String? {
        let s = songs[i]; var err = [CChar](repeating: 0, count: 512)
        let c = v.map { UnsafePointer(strdup($0)!) as UnsafePointer<CChar>? }
        defer { c.forEach { free(UnsafeMutablePointer(mutating: $0)) } }
        guard tt_write_tags(engine, s.id, s.path, c, &err, 512) != 0 else { return String(cString: err) }
        songs[i].artist = v[0]; songs[i].title = v[1]; songs[i].album = v[2]; songs[i].year = v[3]; songs[i].track = v[4]; songs[i].genre = v[5]; songs[i].comment = v[6]
        edited.insert(i); rebuildGroups(); version += 1
        return nil
    }
    private(set) var edited = Set<Int>()

    // MARK: player
    /// `with` is the reference it is compared to: the player can then switch between the two.
    func play(_ i: Int, with ref: Int? = nil, at second: Double = 0) {
        open(i, ref.flatMap { r in r == i || r < 0 ? nil : Spot(ref: r, song: i) }, second)
    }
    private func open(_ i: Int, _ pair: Spot?, _ second: Double) {
        let s = songs[i]; stopPlaying(); playingSong = i; compared = pair; resume = second
        if let p = try? AVAudioPlayer(contentsOf: URL(fileURLWithPath: s.path)) { begin(p, s.name); return }
        // Formats unknown to the system go through ffmpeg.
        let ff = ["/opt/homebrew/bin/ffmpeg", "/usr/local/bin/ffmpeg"].first { FileManager.default.isExecutableFile(atPath: $0) }
        guard let ff else { _ = showAlert(L("Cannot play this file", "Impossibile riprodurre questo file")); return }
        let out = Place.temp.appendingPathComponent("play.wav"); status = L("Preparing \(s.name)…", "Preparazione di \(s.name)…")
        let t = Process(); t.executableURL = URL(fileURLWithPath: ff); t.arguments = ["-nostdin", "-v", "error", "-y", "-i", "file:" + s.path, "-map", "0:a:0", "-c:a", "pcm_s16le", out.path]
        t.terminationHandler = { _ in Task { @MainActor in if let p = try? AVAudioPlayer(contentsOf: out) { self.begin(p, s.name) } else { self.status = L("Cannot play ", "Impossibile riprodurre ") + s.name } } }
        try? t.run()
    }
    private func begin(_ p: AVAudioPlayer, _ name: String) {
        player = p; if resume > 0 && resume < p.duration - 1 { p.currentTime = resume }; p.volume = volume; p.play(); playing = name
        playTimer = .scheduledTimer(withTimeInterval: 0.25, repeats: true) { _ in Task { @MainActor in
            guard let p = self.player else { return }
            if !p.isPlaying && !self.paused { self.stopPlaying() } else { self.live.position = p.duration > 0 ? p.currentTime / p.duration : 0 }
        } }
    }
    private var playTimer: Timer?, resume = 0.0
    @Published var compared: Spot?
    /// The louder of the two songs being compared is turned down: otherwise it always seems the better one.
    private var volume: Float {
        guard let c = compared, let now = playingSong else { return 1 }
        let mine = songs[now].absMean, other = songs[now == c.song ? c.ref : c.song].absMean
        return mine > 0 && other > 0 ? min(1, max(0.1, other / mine)) : 1
    }
    private var switching = false, corrections: [PairKey: Double] = [:]      // seconds, from the first song of the key to the second
    /// Same moment of the other song of the pair, at the same volume.
    func switchSong() {
        guard let c = compared, let now = playingSong, !switching else { return }
        let other = now == c.song ? c.ref : c.song, key = PairKey(now, other), sign = now < other ? 1.0 : -1.0, id = scan
        guard let p = player, let m = matches.first(where: { $0.key == key }), m.aligned else { open(other, c, player?.currentTime ?? 0); return }
        guard !m.varied else { open(other, c, m.moment(p.currentTime, of: now)); return }
        // The song keeps playing while the exact moment is found.
        switching = true
        let t = p.currentTime, guess = m.moment(t, of: now), (x, y) = (songs[now].path, songs[other].path)
        Task {
            let fine = await Task.detached { Align.refine(x, at: t, y, near: guess) }.value
            switching = false
            guard scan == id, playingSong == now, compared == c, let p = player else { return }
            if let fine { corrections[key] = fine * sign }
            open(other, c, m.moment(p.currentTime, of: now) + (corrections[key] ?? 0) * sign)
        }
    }
    @Published var paused = false
    func togglePlay() { guard let p = player else { return }; if p.isPlaying { p.pause(); paused = true } else { p.play(); paused = false } }
    func seek(_ f: Double) { if let p = player { p.currentTime = f * p.duration; live.position = f } }
    var elapsed: String { Fmt.time(player?.currentTime ?? 0) }
    var left: String { "−" + Fmt.time(max(0, (player?.duration ?? 0) - (player?.currentTime ?? 0))) }
    func stopPlaying() { player?.stop(); player = nil; playTimer?.invalidate(); playing = nil; playingSong = nil; compared = nil; paused = false; live.position = 0; try? FileManager.default.removeItem(at: Place.temp.appendingPathComponent("play.wav")) }
}
