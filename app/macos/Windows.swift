// Tag editor, spectrogram and application entry point. SPDX-License-Identifier: MIT
import AppKit
import CTwintune
import SwiftUI

@MainActor func tt_prune(_ m: Model) -> Int64 { let n = tt_prune_cache(m.engine); m.refreshCacheInfo(); return n }
@MainActor func tt_clear(_ m: Model) { tt_clear_cache(m.engine); m.refreshCacheInfo() }
@MainActor func tt_forget(_ m: Model) { tt_clear_ignores(m.engine); m.refreshCacheInfo() }

@MainActor enum Windows {
    static var open: [NSWindow] = []
    static func show<V: View>(_ title: String, _ v: V, size: NSSize) {
        let w = NSWindow(contentRect: NSRect(origin: .zero, size: size), styleMask: [.titled, .closable, .resizable, .miniaturizable], backing: .buffered, defer: false)
        w.title = title; w.isReleasedWhenClosed = false; w.isRestorable = false; w.contentViewController = NSHostingController(rootView: v); w.setContentSize(size); w.center(); w.makeKeyAndOrderFront(nil)
        open.removeAll { !$0.isVisible }; open.append(w)
    }
    private static var preferences: NSWindow?
    static func settings(_ m: Model) {
        if preferences == nil {
            let w = NSWindow(contentViewController: settingsController(m)); w.styleMask = [.titled, .closable]; w.toolbarStyle = .preference; w.isReleasedWhenClosed = false; w.isRestorable = false; w.center(); preferences = w
        }
        preferences!.makeKeyAndOrderFront(nil)
    }
    private static var past: NSWindow?
    static func history(_ m: Model) {
        if past == nil || !past!.isVisible { show(L("History", "Cronologia"), HistoryView(model: m), size: NSSize(width: 680, height: 460)); past = open.last }
        past!.makeKeyAndOrderFront(nil)
    }
    static func tags(_ m: Model, _ songs: [Int]) { show(L("Edit tags", "Modifica tag"), TagEditor(model: m, songs: songs, scan: m.scan), size: NSSize(width: 860, height: 440)) }
    static func spectrogram(_ m: Model, _ songs: [Int]) { show(L("Spectrogram", "Spettrogramma"), SpectrogramView(songs: songs.map { m.songs[$0] }), size: NSSize(width: 980, height: 620)) }
}

struct TagEditor: View {
    @ObservedObject var model: Model
    let songs: [Int], scan: Int
    @Local private var target = 0
    @Local private var v = [String](repeating: "", count: 7)
    @Local private var message = ""
    @Local private var failed = false
    private let names = [L("Artist", "Artista"), L("Title", "Titolo"), "Album", L("Year", "Anno"), L("Track", "Traccia"), L("Genre", "Genere"), L("Comment", "Commento")]
    private func values(_ i: Int) -> [String] { let s = model.songs[i]; return [s.artist, s.title, s.album, s.year, s.track, s.genre, s.comment] }

    private func save() -> Bool { let e = model.writeTags(songs[target], v); failed = e != nil; message = e ?? L("Saved.", "Salvato."); return e == nil }
    private func change(_ to: Int) {
        if to != target, v != values(songs[target]) {
            switch showAlert(L("Save the changes?", "Salvare le modifiche?"), model.songs[songs[target]].name, buttons: [L("Save", "Salva"), L("Cancel", "Annulla"), L("Discard", "Non salvare")]) { case 0: if !save() { return }; case 1: return; default: break }
        }
        target = to
    }

    var body: some View {
        // The list is emptied when a new scan starts.
        if scan == model.scan && songs.allSatisfy({ $0 < model.songs.count }) { content } else { Text(L("The list has changed. Close this window.", "L'elenco è cambiato. Chiudi questa finestra.")).padding(40) }
    }
    private var content: some View {
        VStack(alignment: .leading, spacing: 12) {
            Picker(L("File to edit", "File da modificare"), selection: Binding(get: { target }, set: change)) { ForEach(songs.indices, id: \.self) { Text(model.songs[songs[$0]].name).tag($0) } }
            HStack(alignment: .top, spacing: 20) {
                Grid(alignment: .leading, verticalSpacing: 7) { ForEach(names.indices, id: \.self) { k in GridRow { Text(names[k]); TextField("", text: $v[k]).textFieldStyle(.roundedBorder).accessibilityLabel(names[k]) } } }
                if songs.count > 1 {
                    VStack(alignment: .leading, spacing: 6) {
                        Text(L("Copy from the similar songs", "Copia dai brani simili")).font(.callout).foregroundStyle(.secondary)
                        ScrollView { VStack(alignment: .leading, spacing: 8) { ForEach(songs.indices.filter { $0 != target }, id: \.self) { i in
                            let o = values(songs[i])
                            VStack(alignment: .leading, spacing: 2) {
                                HStack { Text(model.songs[songs[i]].name).lineLimit(1).truncationMode(.middle).font(.callout.bold()); Button(L("Copy all", "Copia tutto")) { v = o }.controlSize(.small) }
                                ForEach(names.indices.filter { !o[$0].isEmpty }, id: \.self) { k in Button("\(names[k]): \(o[k])") { v[k] = o[k] }.buttonStyle(.link).lineLimit(1) }
                            }
                        } }.frame(maxWidth: .infinity, alignment: .leading) }
                    }.frame(width: 330)
                }
            }
            Spacer(minLength: 0)
            HStack { Text(message).foregroundStyle(failed ? Color.red : Color.secondary); Spacer(); Button(L("Save", "Salva")) { _ = save() }.keyboardShortcut(.defaultAction).disabled(v == values(songs[target])) }
        }.padding(16).onAppear { v = values(songs[target]) }.onChange(of: target) { v = values(songs[target]); message = "" }
    }
}

struct SpectrogramView: View {
    let songs: [Song]
    @Local private var fft = 4096
    @Local private var log = false
    @Local private var a = 0
    @Local private var b = 1
    var body: some View {
        VStack(spacing: 10) {
            HStack {
                Picker(L("Detail (FFT)", "Dettaglio (FFT)"), selection: $fft) { ForEach([1024, 2048, 4096, 8192], id: \.self) { Text("\($0)").tag($0) } }.fixedSize()
                Toggle(L("Logarithmic scale", "Scala logaritmica"), isOn: $log); Spacer()
            }
            pane($a); if songs.count > 1 { pane($b) }
        }.padding(12)
    }
    private func pane(_ i: Binding<Int>) -> some View {
        VStack(spacing: 4) {
            HStack { Picker("", selection: i) { ForEach(songs.indices, id: \.self) { Text(songs[$0].name).tag($0) } }.labelsHidden(); let s = songs[i.wrappedValue]; Text("\(s.format) \(s.bitrate) kbit/s – max \(Fmt.num(s.maxFreq / 1000)) kHz – \(L("quality", "qualità")) \(Fmt.num(s.rating))").foregroundStyle(.secondary).fixedSize() }
            Spectro(path: songs[i.wrappedValue].path, fft: fft, log: log)
        }
    }
}

struct Spectro: View {
    let path: String, fft: Int, log: Bool
    @Local private var image: CGImage?
    @Local private var top = 0.0
    @Local private var error = ""
    struct Key: Equatable { let p: String, f: Int, l: Bool }
    var body: some View {
        ZStack {
            Color.black
            if let image { Image(decorative: image, scale: 1).resizable().interpolation(.medium) } else if error.isEmpty { ProgressView() } else { Text(error).foregroundStyle(.white) }
            GeometryReader { g in if image != nil { ForEach(marks, id: \.self) { f in Text("\(Int(f / 1000))k").font(.caption2).foregroundStyle(.white.opacity(0.8)).position(x: 14, y: g.size.height * (1 - place(f))) } } }
        }.task(id: Key(p: path, f: fft, l: log)) {
            image = nil; error = ""
            let (p, f, l) = (path, fft, log)
            let r = await Task.detached { Spectro.render(p, f, l) }.value
            if !Task.isCancelled { image = r.0; top = r.1; error = r.2 }
        }.accessibilityLabel(L("Spectrogram", "Spettrogramma"))
    }
    private var marks: [Double] { (log ? [1000, 2000, 5000, 10000, 16000, 20000] : [5000, 10000, 15000, 20000]).filter { $0 < top } }
    private func place(_ f: Double) -> Double { log ? Darwin.log(f / 40) / Darwin.log(top / 40) : f / top }

    nonisolated static func render(_ path: String, _ fft: Int, _ log: Bool) -> (CGImage?, Double, String) {
        var w: Int32 = 0, h: Int32 = 0, rate: Int32 = 0, dur = 0.0, err = [CChar](repeating: 0, count: 256)
        guard let d = tt_spectrogram(path, Int32(fft), 1000, &w, &h, &rate, &dur, &err, 256) else { return (nil, 0, String(cString: err)) }
        defer { tt_free(d) }
        let W = Int(w), H = 512, bins = Int(h), top = Double(rate) / 2
        var px = [UInt8](repeating: 255, count: W * H * 4)
        for y in 0..<H {
            let f0 = Double(H - 1 - y) / Double(H), f1 = Double(H - y) / Double(H)
            func bin(_ f: Double) -> Int { min(bins - 1, Int((log ? 40 * pow(top / 40, f) / top : f) * Double(bins))) }
            let lo = bin(f0), hi = max(lo, bin(f1) - 1)
            for x in 0..<W {
                var v: Float = -200; for k in lo...hi { v = max(v, d[x * bins + k]) }
                let t = max(0, min(1, (v + 115) / 100)), i = (y * W + x) * 4
                px[i] = UInt8(255 * min(1, max(0, 2.2 * t - 0.5))); px[i + 1] = UInt8(255 * max(0, min(1, 2.4 * t - 1.25))); px[i + 2] = UInt8(255 * (t < 0.45 ? t * 1.5 : max(0, 0.68 - (t - 0.45) * 1.6) + max(0, (t - 0.85) * 4)).clamped)
            }
        }
        let img = CGDataProvider(data: Data(px) as CFData).flatMap { CGImage(width: W, height: H, bitsPerComponent: 8, bitsPerPixel: 32, bytesPerRow: W * 4, space: CGColorSpaceCreateDeviceRGB(), bitmapInfo: CGBitmapInfo(rawValue: CGImageAlphaInfo.noneSkipLast.rawValue), provider: $0, decode: nil, shouldInterpolate: true, intent: .defaultIntent) }
        return (img, top, img == nil ? "?" : "")
    }
}
private extension Float { var clamped: Float { min(1, max(0, self)) } }

@MainActor final class AppDelegate: NSObject, NSApplicationDelegate, NSWindowDelegate, NSMenuItemValidation {
    var model: Model!
    var window: NSWindow!
    private var keys: Any?, touch: TouchBar!, shell: Shell!
    func applicationDidFinishLaunching(_ n: Notification) {
        guard let m = Model() else { NSApp.terminate(nil); return }
        model = m; menus()
        window = NSWindow(contentRect: NSRect(x: 0, y: 0, width: 1240, height: 740), styleMask: [.titled, .closable, .resizable, .miniaturizable, .fullSizeContentView], backing: .buffered, defer: false)
        window.title = "Twintune"; window.isRestorable = false; window.isReleasedWhenClosed = false; window.delegate = self
        shell = Shell(m); shell.attach(window); window.setContentSize(NSSize(width: 1240, height: 740)); window.minSize = NSSize(width: 980, height: 600); window.center()
        let saved = NSRectFromString(m.settings.window)
        if saved.width >= 980, NSScreen.screens.contains(where: { $0.visibleFrame.intersection(saved).width > 300 && $0.visibleFrame.intersection(saved).height > 200 }) { window.setFrame(saved, display: false) }
        m.undo = window.undoManager; touch = TouchBar(m); window.touchBar = touch.bar
        window.makeKeyAndOrderFront(nil); NSApp.activate(ignoringOtherApps: true)
        keys = NSEvent.addLocalMonitorForEvents(matching: .keyDown) { [weak self] e in
            guard let self, e.window === self.window, self.window.attachedSheet == nil, !(self.window.firstResponder is NSText) else { return e }
            return self.model.listKey(e) ? nil : e
        }
        if let i = CommandLine.arguments.firstIndex(of: "--demo"), i + 1 < CommandLine.arguments.count { m.settings.folders = [Folder(path: CommandLine.arguments[i + 1])]; m.start(.duplicates) }
        if let i = CommandLine.arguments.firstIndex(of: "--self-test"), i + 2 < CommandLine.arguments.count { selfTest(CommandLine.arguments[i + 1], CommandLine.arguments[i + 2]) }
    }
    func applicationShouldTerminateAfterLastWindowClosed(_ a: NSApplication) -> Bool { true }
    func windowWillClose(_ n: Notification) { NSApp.terminate(nil) }
    func applicationWillTerminate(_ n: Notification) { guard let m = model else { return }; m.stopPlaying(); if !window.styleMask.contains(.fullScreen) { m.settings.window = NSStringFromRect(window.frame) }; m.save(); if m.running { tt_cancel(m.engine) } else { tt_close(m.engine) } }

    private func menus() {
        let bar = NSMenu()
        typealias Item = (String, Selector?, String, NSEvent.ModifierFlags)
        let sep: Item = ("-", nil, "", [])
        func menu(_ title: String, _ items: [Item]) -> NSMenu {
            let m = NSMenu(title: title)
            for i in items { if i.0 == "-" { m.addItem(.separator()) } else { m.addItem(withTitle: i.0, action: i.1, keyEquivalent: i.2).keyEquivalentModifierMask = i.3 } }
            let h = NSMenuItem(); h.submenu = m; bar.addItem(h); return m
        }
        _ = menu("Twintune", [(L("About Twintune", "Informazioni su Twintune"), #selector(NSApplication.orderFrontStandardAboutPanel(_:)), "", .command), sep, (L("Settings…", "Impostazioni…"), #selector(settings), ",", .command), sep,
            (L("Hide Twintune", "Nascondi Twintune"), #selector(NSApplication.hide(_:)), "h", .command), (L("Hide Others", "Nascondi altre"), #selector(NSApplication.hideOtherApplications(_:)), "h", [.command, .option]), (L("Show All", "Mostra tutte"), #selector(NSApplication.unhideAllApplications(_:)), "", .command), sep, (L("Quit Twintune", "Esci da Twintune"), #selector(NSApplication.terminate(_:)), "q", .command)])
        _ = menu("File", [(L("Add Folder…", "Aggiungi cartella…"), #selector(add), "o", .command), sep, (L("Find Duplicates", "Trova duplicati"), #selector(scan), "r", .command), (L("Check the Quality", "Controlla la qualità"), #selector(quality), "r", [.command, .shift]), (L("Stop", "Interrompi"), #selector(stop), ".", .command), sep,
            (L("Move Marked Files to the Trash…", "Sposta i file segnati nel Cestino…"), #selector(trash), "\u{8}", .command), (L("Move Marked Files to a Folder…", "Sposta i file segnati in una cartella…"), #selector(move), "", .command), (L("Export List…", "Esporta elenco…"), #selector(export), "e", .command), sep, (L("History", "Cronologia"), #selector(history), "y", .command), sep, (L("Close Window", "Chiudi finestra"), #selector(NSWindow.performClose(_:)), "w", .command)])
        _ = menu(L("Edit", "Modifica"), [(L("Undo", "Annulla"), Selector(("undo:")), "z", .command), (L("Redo", "Ripeti"), Selector(("redo:")), "z", [.command, .shift]), sep, (L("Cut", "Taglia"), #selector(NSText.cut(_:)), "x", .command), (L("Copy", "Copia"), #selector(NSText.copy(_:)), "c", .command), (L("Paste", "Incolla"), #selector(NSText.paste(_:)), "v", .command), (L("Select All", "Seleziona tutto"), #selector(NSText.selectAll(_:)), "a", .command), sep, (L("Find", "Cerca"), #selector(find), "f", .command)])
        _ = menu(L("Song", "Brano"), [(L("Play or Pause", "Riproduci o pausa"), #selector(play), "p", .command), (L("Switch Copy and Reference", "Passa da copia a riferimento"), #selector(switchSong), "p", [.command, .shift]), sep,
            (L("Mark or Keep", "Segna o tieni"), #selector(mark), "d", .command), (L("Mark Duplicates…", "Segna i duplicati…"), #selector(auto), "d", [.command, .shift]), (L("Unmark All", "Togli tutti i segni"), #selector(unmark), "", .command), sep,
            (L("Use as Reference", "Usa come riferimento"), #selector(reference), "", .command), (L("Ignore This Pair", "Ignora questa coppia"), #selector(ignore), "", .command), sep,
            (L("Edit Tags…", "Modifica tag…"), #selector(tags), "", .command), (L("Spectrogram…", "Spettrogramma…"), #selector(spectrogram), "", .command), (L("Show in Finder", "Mostra nel Finder"), #selector(finder), "r", [.command, .option])])
        _ = menu(L("View", "Vista"), [(L("Duplicates", "Duplicati"), #selector(duplicates), "1", .command), (L("Quality", "Qualità"), #selector(songs), "2", .command), sep, (L("Duplicates as a Table", "Duplicati come tabella"), #selector(table), "t", .command), (L("Inspector", "Informazioni"), #selector(inspector), "i", .command), sep, (L("Sidebar", "Barra laterale"), #selector(NSSplitViewController.toggleSidebar(_:)), "s", [.command, .control]), (L("Full Screen", "Schermo intero"), #selector(NSWindow.toggleFullScreen(_:)), "f", [.command, .control])])
        NSApp.windowsMenu = menu(L("Window", "Finestra"), [(L("Minimize", "Contrai"), #selector(NSWindow.performMiniaturize(_:)), "m", .command), (L("Zoom", "Ridimensiona"), #selector(NSWindow.performZoom(_:)), "", .command)])
        NSApp.mainMenu = bar
    }
    @objc func add() { model.pickFolders() }
    @objc func scan() { model.page = .duplicates; model.start(.duplicates) }
    @objc func quality() { if model.isDuplicates { model.page = .analysis }; model.start(model.hasDuplicates ? .duplicates : .analysis) }
    @objc func stop() { model.stop() }
    @objc func trash() { model.trashMarked() }
    @objc func move() { model.moveMarked() }
    @objc func export() { model.export() }
    @objc func history() { Windows.history(model) }
    @objc func settings() { Windows.settings(model) }
    @objc func duplicates() { model.page = .duplicates; window.makeKeyAndOrderFront(nil) }
    @objc func songs() { model.page = .analysis; window.makeKeyAndOrderFront(nil) }
    @objc func table() { model.settings.tableView.toggle() }
    @objc func inspector() { model.settings.inspector.toggle() }
    @objc func play() { if model.playing != nil { model.togglePlay() } else { model.playSelection() } }
    @objc func switchSong() { model.switchSong() }
    @objc func mark() { model.markSelection() }
    @objc func auto() { model.showAuto = true }
    @objc func unmark() { model.unmarkAll() }
    @objc func reference() { if let s = model.selected.first { model.makeReference(s.song, insteadOf: s.ref) } }
    @objc func ignore() { model.ignore(model.chosenPairs) }
    @objc func tags() { Windows.tags(model, model.group(model.selected)) }
    @objc func spectrogram() { Windows.spectrogram(model, model.group(model.selected)) }
    @objc func finder() { model.reveal(model.targets) }
    @objc func find() { window.makeKeyAndOrderFront(nil); shell.find() }
    func validateMenuItem(_ i: NSMenuItem) -> Bool {
        guard window?.attachedSheet == nil else { return false }
        let one = model.selected.count == 1 ? model.selected.first : nil
        switch i.action {
        case #selector(add): return !model.running
        case #selector(scan), #selector(quality): return !model.running && !model.settings.folders.isEmpty
        case #selector(stop): return model.running
        // Not while typing: there ⌘⌫ deletes text.
        case #selector(trash): return !model.marks.isEmpty && window.isKeyWindow && !(window.firstResponder is NSText)
        case #selector(move), #selector(unmark): return !model.marks.isEmpty
        case #selector(export): return model.analysed > 0
        case #selector(play): return model.playing != nil || one != nil
        case #selector(switchSong): return model.compared != nil
        case #selector(mark), #selector(tags), #selector(spectrogram), #selector(finder): return !model.selected.isEmpty
        case #selector(auto): return model.isDuplicates && !model.groups.isEmpty
        case #selector(reference): return one != nil && one!.ref >= 0 && one!.ref != one!.song
        case #selector(ignore): return !model.chosenPairs.isEmpty
        case #selector(duplicates): i.state = model.isDuplicates ? .on : .off; return true
        case #selector(songs): i.state = model.page == .analysis ? .on : .off; return true
        case #selector(table): i.state = model.settings.tableView ? .on : .off; return model.isDuplicates
        case #selector(inspector): i.state = model.settings.inspector ? .on : .off; return true
        default: return true
        }
    }

    /// Used by the automated check: scans a folder, saves a picture of every screen, quits.
    private func selfTest(_ folder: String, _ out: String) {
        model.settings.folders = [Folder(path: folder)]
        func shot(_ name: String, _ w: NSWindow) {
            // What the window server shows: drawing the views off screen misses the glass.
            typealias Grab = @convention(c) (CGRect, UInt32, UInt32, UInt32) -> Unmanaged<CGImage>?
            guard let f = dlsym(UnsafeMutableRawPointer(bitPattern: -2), "CGWindowListCreateImage"), let g = unsafeBitCast(f, to: Grab.self)(.null, 8, UInt32(w.windowNumber), 1)?.takeRetainedValue() else { print("no picture of", name); return }
            try? NSBitmapImageRep(cgImage: g).representation(using: .png, properties: [:])?.write(to: URL(fileURLWithPath: out + "/" + name + ".png"))
        }
        func wait(_ s: Double) async { try? await Task.sleep(nanoseconds: UInt64(s * 1e9)) }
        Task { @MainActor in
            await wait(0.7); shot("1-folders", window)
            await withCheckedContinuation { c in model.start(.duplicates) { c.resume() } }
            // Ranking, complete groups, no match lost from the list, decisions by hand.
            let gs = model.groups, of = Dictionary(uniqueKeysWithValues: gs.map { ($0.ref, Set($0.items.map(\.song))) })
            let ranked = zip(gs, gs.dropFirst()).allSatisfy { $0.top >= $1.top } && gs.allSatisfy { g in zip(g.items, g.items.dropFirst()).allSatisfy { $0.score >= $1.score } }
            let complete = gs.allSatisfy { g in g.items.count == model.matches.filter { $0.a == g.ref || $0.b == g.ref }.count }
            let lost = model.matches.filter { m in !(of[m.a]?.contains(m.b) ?? false) && !(of[m.b]?.contains(m.a) ?? false) && !of.values.contains { $0.contains(m.a) && $0.contains(m.b) } }.count
            let big = gs.max { $0.items.count < $1.items.count }!, first = big.items[0].song
            model.mark([first], true); let choice = model.marks == [first]
            model.makeReference(first, insteadOf: big.ref)
            let swapped = model.marks.isEmpty && model.groups.contains { $0.ref == first && $0.items.contains { $0.song == big.ref } }
            print("list \(gs.count) references for \(model.matches.count) matches, largest \(big.items.count) similar, ranked \(ranked), complete \(complete), lost \(lost), choice \(choice), swap \(swapped), top \(gs.prefix(3).map(\.top)) last \(gs.last!.top)")
            model.pinned = []
            model.showAuto = true; await wait(0.8); let sheet = window.attachedSheet != nil; model.showAuto = false; await wait(0.6)
            print("panel to mark duplicates opens \(sheet), closes \(window.attachedSheet == nil)")
            model.automark(); let marked = model.marks.count, unsafe = model.withoutCounterpart().count
            await wait(0.7); shot("2-duplicates", window)
            let g = model.groups.first.map { [$0.ref] + $0.items.map(\.song) } ?? []
            if !g.isEmpty { Windows.spectrogram(model, g); await wait(2.5); shot("3-spectrogram", Windows.open.last!); Windows.tags(model, g); await wait(0.7); shot("4-tags", Windows.open.last!) }
            model.page = .analysis; await wait(0.7); shot("5-quality", window)
            Windows.settings(model); await wait(0.7); shot("6-settings", NSApp.keyWindow ?? window)
            print("songs \(model.songs.count) pairs \(model.matches.count) marked \(marked) unsafe \(unsafe)"); fflush(stdout)
            // Only on throw-away copies: ignores a pair, moves the marked files, scans again.
            if let i = CommandLine.arguments.firstIndex(of: "--self-test-move"), i + 1 < CommandLine.arguments.count {
                let before = model.matches.count, moved = model.marks.count
                if let k = model.matches.first(where: { !model.marks.contains($0.a) && !model.marks.contains($0.b) }) { model.ignore([k.key]) }
                model.moveFiles(model.marks.sorted(), to: URL(fileURLWithPath: CommandLine.arguments[i + 1]))
                let left = model.marks.count
                await withCheckedContinuation { c in model.start(.duplicates) { c.resume() } }
                print("move: \(moved) files, \(left) left behind; pairs \(before) -> \(model.matches.count)"); fflush(stdout)
            }
            NSApp.terminate(nil)
        }
    }
}

@main enum Main {
    @MainActor static func main() {
        let app = NSApplication.shared, d = AppDelegate()
        app.setActivationPolicy(.regular); app.delegate = d
        withExtendedLifetime(d) { app.run() }
    }
}
