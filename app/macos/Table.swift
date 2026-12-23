// Native table shared by the duplicates and analysis lists. SPDX-License-Identifier: MIT
import AppKit
import SwiftUI

struct Column {
    let id: String, title: String, width: CGFloat
    var right = false
    let text: (Song) -> String
    let less: (Song, Song) -> Bool
}

private func by<T: Comparable>(_ f: @escaping (Song) -> T) -> (Song, Song) -> Bool { { f($0) < f($1) } }
private func byText(_ f: @escaping (Song) -> String) -> (Song, Song) -> Bool { { f($0).localizedStandardCompare(f($1)) == .orderedAscending } }

let columns: [Column] = [
    Column(id: "name", title: L("File", "File"), width: 280, text: \.name, less: byText(\.name)),
    Column(id: "rating", title: L("Quality", "Qualità"), width: 88, text: { Fmt.num($0.rating) }, less: by(\.rating)),
    Column(id: "duration", title: L("Length", "Durata"), width: 54, right: true, text: { Fmt.time($0.duration) }, less: by(\.duration)),
    Column(id: "size", title: L("Size", "Dimensione"), width: 72, right: true, text: { Fmt.size($0.size) }, less: by(\.size)),
    Column(id: "date", title: L("Date", "Data"), width: 110, text: { Fmt.date($0.mtime) }, less: by(\.mtime)),
    Column(id: "bitrate", title: "Kbit/s", width: 52, right: true, text: { "\($0.bitrate)" }, less: by(\.bitrate)),
    Column(id: "format", title: L("Format", "Formato"), width: 54, text: \.format, less: byText(\.format)),
    Column(id: "artist", title: L("Artist", "Artista"), width: 120, text: \.artist, less: byText(\.artist)),
    Column(id: "title", title: L("Title", "Titolo"), width: 140, text: \.title, less: byText(\.title)),
    Column(id: "album", title: "Album", width: 120, text: \.album, less: byText(\.album)),
    Column(id: "maxfreq", title: L("Max freq.", "Freq. max"), width: 70, right: true, text: { Fmt.num($0.maxFreq / 1000) + " kHz" }, less: by(\.maxFreq)),
    Column(id: "clipping", title: "Clipping", width: 60, right: true, text: { $0.clipping == 0 ? "–" : Fmt.num($0.clipping, 3) + "%" }, less: by(\.clipping)),
    Column(id: "spectrum", title: L("Spectrum", "Spettro"), width: 100, text: { _ in "" }, less: by(\.maxFreq)),
    Column(id: "notes", title: L("Notes", "Note"), width: 120, text: { $0.error.isEmpty ? ($0.origin > 0 ? L("made from ~\($0.origin)?", "ricavato da ~\($0.origin)?") : $0.transcode ? L("lossy source?", "sorgente compressa?") : "") : $0.error }, less: by { ($0.error.isEmpty ? 0 : 2) + ($0.transcode ? 1 : 0) }),
    Column(id: "samplerate", title: "Hz", width: 54, right: true, text: { "\($0.sampleRate)" }, less: by(\.sampleRate)),
    Column(id: "bits", title: "Bit", width: 34, right: true, text: { $0.bits > 0 ? "\($0.bits)" : "–" }, less: by(\.bits)),
    // Smallest level difference in the file, full scale = 1. Only meaningful for lossless files.
    Column(id: "step", title: "Step", width: 74, right: true, text: { $0.bits > 0 ? "1/\(1 << ($0.bits - 1))" : "–" }, less: by(\.bits)),
    Column(id: "channels", title: L("Ch.", "Can."), width: 34, right: true, text: { "\($0.channels)" }, less: by(\.channels)),
    Column(id: "clicks", title: "Click", width: 40, right: true, text: { "\($0.clicks)" }, less: by(\.clicks)),
    Column(id: "silence", title: L("Silence", "Silenzio"), width: 56, right: true, text: { Fmt.num($0.silence) + " s" }, less: by(\.silence)),
    Column(id: "absmean", title: L("Mean", "Media"), width: 48, right: true, text: { Fmt.num($0.absMean, 3) }, less: by(\.absMean)),
    Column(id: "absmax", title: L("Peak", "Picco"), width: 48, right: true, text: { Fmt.num($0.absMax, 3) }, less: by(\.absMax)),
    Column(id: "group", title: L("Group", "Gruppo"), width: 52, right: true, text: { $0.folderGroup > 0 ? "\($0.folderGroup)" : "–" }, less: by(\.folderGroup)),
    Column(id: "folder", title: L("Folder", "Cartella"), width: 320, text: \.folder, less: byText(\.folder)),
]
private let columnById = Dictionary(uniqueKeysWithValues: columns.map { ($0.id, $0) })
private let scores = [("precise", "% Precise"), ("content", "% Content"), ("tags", "% Tags")]
/// Columns that can be hidden, in table order.
func optionalColumns(_ duplicates: Bool) -> [(id: String, title: String)] {
    (duplicates ? scores.map { ($0.0, $0.1) } + [("pairs", L("Pairs", "Coppie"))] : []) + columns.filter { $0.id != "name" }.map { ($0.id, $0.title) }
}
private let columnHelp = [
    "precise": L("Same recording", "Stessa registrazione"), "content": L("Similar music", "Musica simile"), "tags": L("Similar artist and title, or file name", "Artista e titolo simili, o nome del file"),
    "pairs": L("Number of similar songs", "Numero di brani simili"), "rating": L("From 0 to 10: real bandwidth, bitrate, clipping and other defects", "Da 0 a 10: banda reale, bitrate, clipping e altri difetti"),
    "maxfreq": L("Highest frequency with real content", "Frequenza più alta con contenuto reale"), "clipping": L("Share of samples cut at full scale", "Percentuale di campioni tagliati al massimo volume"),
    "date": L("Last change of the file", "Ultima modifica del file"), "step": L("Smallest level difference (lossless files only)", "Differenza minima di livello (solo file lossless)"),
    "group": L("Folder group", "Gruppo della cartella"), "mark": L("Marked for the Trash", "Segnato per il Cestino")]

final class BarCell: NSView {
    var value: CGFloat = 0, label = ""
    var spectrum: [UInt8]? { didSet { needsDisplay = true } }
    var scale: CGFloat = 100
    override func draw(_ r: NSRect) {
        let b = bounds.insetBy(dx: 1, dy: 2)
        if let s = spectrum {
            NSColor.controlAccentColor.withAlphaComponent(0.75).setFill()
            let w = b.width / CGFloat(max(1, s.count))
            for (i, v) in s.enumerated() { NSRect(x: b.minX + CGFloat(i) * w, y: b.minY, width: max(1, w - 0.5), height: b.height * CGFloat(v) / 255).fill() }
            return
        }
        guard !label.isEmpty else { return }
        let f = max(0, min(1, value / scale))
        let onAccent = (superview as? NSTableRowView)?.interiorBackgroundStyle == .emphasized
        let a: [NSAttributedString.Key: Any] = [.font: NSFont.monospacedDigitSystemFont(ofSize: 12, weight: .regular), .foregroundColor: onAccent ? NSColor.alternateSelectedControlTextColor : NSColor.labelColor]
        let z = label.size(withAttributes: a); label.draw(at: NSPoint(x: b.maxX - z.width, y: b.midY - z.height / 2), withAttributes: a)
        let bar = NSRect(x: b.minX, y: b.midY - 2, width: b.width - 40, height: 4); guard bar.width > 8 else { return }
        (onAccent ? NSColor.white.withAlphaComponent(0.3) : .quaternaryLabelColor).setFill(); NSBezierPath(roundedRect: bar, xRadius: 2, yRadius: 2).fill()
        (onAccent ? NSColor.white : .controlAccentColor).setFill(); NSBezierPath(roundedRect: NSRect(x: bar.minX, y: bar.minY, width: max(4, bar.width * f), height: 4), xRadius: 2, yRadius: 2).fill()
    }
}

/// Single line of text centred in the row, like the bars beside it.
private final class CentredCell: NSTextFieldCell {
    override func drawInterior(withFrame f: NSRect, in v: NSView) {
        let h = min(f.height, cellSize(forBounds: f).height)
        super.drawInterior(withFrame: NSRect(x: f.minX, y: f.minY + ((f.height - h) / 2).rounded(), width: f.width, height: h), in: v)
    }
}

final class SongTableView: NSTableView {
    var onKey: ((NSEvent) -> Bool)?
    override func keyDown(with e: NSEvent) { if onKey?(e) != true { super.keyDown(with: e) } }
}

struct SongTable: NSViewRepresentable {
    @ObservedObject var model: Model
    let duplicates: Bool

    func makeCoordinator() -> Coordinator { Coordinator(model, duplicates) }
    func makeNSView(context: Context) -> NSScrollView {
        let c = context.coordinator, t = SongTableView()
        t.dataSource = c; t.delegate = c; t.usesAlternatingRowBackgroundColors = false; t.allowsMultipleSelection = true
        t.rowHeight = 24; t.style = .inset; t.columnAutoresizingStyle = .noColumnAutoresizing; t.gridStyleMask = []
        t.target = c; t.doubleAction = #selector(Coordinator.doubleClick)
        func add(_ id: String, _ title: String, _ w: CGFloat, sortable: Bool = true) {
            let k = NSTableColumn(identifier: .init(id)); k.title = title; k.width = w; k.minWidth = 26; k.headerToolTip = columnHelp[id]
            if sortable { k.sortDescriptorPrototype = NSSortDescriptor(key: id, ascending: !(id == "rating" || id == "pairs" || scores.contains { $0.0 == id })) }
            t.addTableColumn(k)
        }
        add("mark", "", 26, sortable: false)
        if duplicates { scores.forEach { add($0.0, $0.1, 88) }; add("pairs", L("Pairs", "Coppie"), 50) }
        columns.forEach { add($0.id, $0.title, $0.width) }
        let m = NSMenu(); m.delegate = c; t.menu = m
        let h = NSMenu(); h.delegate = c; t.headerView?.menu = h
        c.table = t; c.headerMenu = h
        t.onKey = { [weak c] e in c?.key(e) ?? false }; t.setAccessibilityLabel(duplicates ? L("Duplicates", "Duplicati") : L("Songs", "Brani"))
        let s = NSScrollView(); s.documentView = t; s.hasVerticalScroller = true; s.hasHorizontalScroller = true
        return s
    }
    func updateNSView(_ v: NSScrollView, context: Context) { context.coordinator.update() }

    @MainActor final class Coordinator: NSObject, NSTableViewDataSource, NSTableViewDelegate, NSMenuDelegate {
        let model: Model, duplicates: Bool
        weak var table: SongTableView?
        var headerMenu: NSMenu?
        var rows: [Row] = []
        private var syncing = false, seenPage: Page?, seen = -1, seenFilter = "", seenHidden: [String]?, seenOrder: GroupSort?, sort: NSSortDescriptor?, shape = [-1]
        init(_ m: Model, _ d: Bool) { model = m; duplicates = d }

        func update() {
            guard let t = table else { return }
            defer { follow() }
            let filter = model.filter
            if seenHidden != model.settings.hiddenColumns {
                seenHidden = model.settings.hiddenColumns
                for c in t.tableColumns { c.isHidden = model.settings.hiddenColumns.contains(c.identifier.rawValue) }
            }
            // Choosing an order for the groups replaces the sort by column.
            if seenOrder != model.settings.groupSort { if seenOrder != nil && sort != nil { t.sortDescriptors = [] }; seenOrder = model.settings.groupSort }
            guard seen != model.version || seenFilter != filter || seenPage != model.page || shape.last != model.layout else { return }
            let now = [model.songs.count, model.matches.count, model.gone.count, model.ignored.count, model.layout]
            let same = shape == now && seenFilter == filter && seenPage == model.page && seen >= 0
            seen = model.version; seenFilter = filter; seenPage = model.page; shape = now
            if same { t.reloadData(forRowIndexes: IndexSet(integersIn: t.rows(in: t.visibleRect).lowerBound..<max(t.rows(in: t.visibleRect).lowerBound, min(rows.count, t.rows(in: t.visibleRect).upperBound + 5))), columnIndexes: IndexSet(t.tableColumns.indices)); return }
            rebuild()
        }

        func rebuild() {
            let songs = model.songs
            let asc = sort?.ascending ?? true, key = sort?.key
            if !duplicates {
                var idx = model.listed
                if let c = key.flatMap({ columnById[$0] }) { idx.sort { asc ? c.less(songs[$0], songs[$1]) : c.less(songs[$1], songs[$0]) } }
                rows = idx.enumerated().map { Row(group: $0.offset, ref: -1, song: $0.element, match: nil) }
            } else {
                // The same groups as the list: same references, same order.
                var groups = model.groups.enumerated().map { n, g in [Row(group: n, ref: g.ref, song: g.ref, match: nil)] + g.items.map { Row(group: n, ref: g.ref, song: $0.song, match: $0.match) } }
                func score(_ r: Row, _ k: String) -> Float { guard let m = r.match else { return -1 }; return k == "precise" ? m.precise : k == "content" ? m.content : m.tags }
                if let k = key, scores.contains(where: { $0.0 == k }) {
                    groups = groups.map { [$0[0]] + $0.dropFirst().sorted { asc ? score($0, k) < score($1, k) : score($0, k) > score($1, k) } }
                    let top = groups.map { g in g.dropFirst().map { score($0, k) }.max() ?? 0 }
                    groups = groups.indices.sorted { asc ? top[$0] < top[$1] : top[$0] > top[$1] }.map { groups[$0] }
                } else if key == "pairs" {
                    let n = model.pairCounts
                    groups.sort { let x = n[$0[0].song], y = n[$1[0].song]; return x != y ? (x < y) == asc : $0[0].group < $1[0].group }
                } else if let c = key.flatMap({ columnById[$0] }) {
                    groups.sort { asc ? c.less(songs[$0[0].song], songs[$1[0].song]) : c.less(songs[$1[0].song], songs[$0[0].song]) }
                }
                rows = groups.enumerated().flatMap { g in g.element.map { Row(group: g.offset, ref: $0.ref, song: $0.song, match: $0.match) } }
            }
            guard let t = table else { return }
            // New results must not move what the user is looking at.
            let visible = t.rows(in: t.visibleRect), before = t.visibleRect.minY
            let anchor = shownRows.indices.contains(visible.location) && before > 0 ? (shownRows[visible.location].spot, t.rect(ofRow: visible.location).minY - before) : nil
            shownRows = rows; syncing = true; t.reloadData(); select(); syncing = false
            if let a = anchor, let r = rows.firstIndex(where: { $0.spot == a.0 }) { t.scroll(NSPoint(x: t.visibleRect.minX, y: t.rect(ofRow: r).minY - a.1)) }
        }
        private var shownRows: [Row] = []
        private func select() { table?.selectRowIndexes(IndexSet(rows.indices.filter { model.selected.contains(rows[$0].spot) }), byExtendingSelection: false) }
        /// Follows a selection made elsewhere, for example by choosing another reference.
        private func follow() {
            guard let t = table else { return }
            if Set(selected.map(\.spot)) != model.selected { syncing = true; select(); syncing = false }
            if let g = model.scrollTarget, let r = rows.firstIndex(where: { $0.spot == g }) { t.scrollRowToVisible(r); DispatchQueue.main.async { self.model.scrollTarget = nil } }
        }

        func numberOfRows(in t: NSTableView) -> Int { rows.count }
        func tableView(_ t: NSTableView, sortDescriptorsDidChange old: [NSSortDescriptor]) { sort = t.sortDescriptors.first; rebuild() }
        func tableView(_ t: NSTableView, didAdd v: NSTableRowView, forRow r: Int) {
            guard r < rows.count else { return }
            // One shade per group, so that similar songs read as a block.
            v.backgroundColor = NSColor.alternatingContentBackgroundColors[rows[r].group % 2]
        }
        func tableView(_ t: NSTableView, viewFor c: NSTableColumn?, row r: Int) -> NSView? {
            guard let c, r < rows.count else { return nil }
            let row = rows[r], s = model.songs[row.song], id = c.identifier.rawValue
            if id == "mark" {
                let b = t.makeView(withIdentifier: c.identifier, owner: nil) as? NSButton ?? { let b = NSButton(image: NSImage(), target: self, action: #selector(check)); b.isBordered = false; b.identifier = c.identifier; b.setAccessibilityRole(.checkBox); return b }()
                let on = model.marks.contains(row.song)
                b.image = NSImage(systemSymbolName: on ? "trash.circle.fill" : "trash.circle", accessibilityDescription: nil)?.withSymbolConfiguration(.init(pointSize: 14, weight: .regular))
                b.contentTintColor = on ? .systemRed : .tertiaryLabelColor; b.setAccessibilityValue(on ? 1 : 0); b.tag = r; b.toolTip = L("Mark for the Trash (⌫)", "Segna per il Cestino (⌫)"); b.setAccessibilityLabel(L("Mark ", "Segna ") + s.name); return b
            }
            let isScore = scores.contains { $0.0 == id }
            if isScore || id == "rating" || id == "spectrum" {
                let v = t.makeView(withIdentifier: c.identifier, owner: nil) as? BarCell ?? { let v = BarCell(); v.identifier = c.identifier; return v }()
                if isScore {
                    let x = row.match.map { id == "precise" ? $0.precise : id == "content" ? $0.content : $0.tags } ?? -1
                    v.value = CGFloat(x); v.label = x < 0 ? "" : "\(Int(x.rounded()))%"; v.scale = 100
                } else if id == "rating" { v.value = CGFloat(s.rating); v.scale = 10; v.label = s.error.isEmpty ? Fmt.num(s.rating) : "" }
                v.spectrum = id == "spectrum" ? s.spectrum : nil; v.needsDisplay = true
                v.setAccessibilityLabel(v.label); return v
            }
            let col = columnById[id]
            guard col != nil || id == "pairs" else { return nil }
            let right = col?.right ?? true
            let f = t.makeView(withIdentifier: c.identifier, owner: nil) as? NSTextField ?? {
                let f = NSTextField(labelWithString: ""); f.cell = CentredCell(textCell: ""); f.identifier = c.identifier; f.lineBreakMode = .byTruncatingMiddle; f.cell?.usesSingleLineMode = true
                f.font = right ? .monospacedDigitSystemFont(ofSize: 12, weight: .regular) : .systemFont(ofSize: 12); f.alignment = right ? .right : .left; return f }()
            let variation = id == "notes" ? row.match?.variation(row.song) : nil
            f.stringValue = variation.map { [$0, col!.text(s)].filter { !$0.isEmpty }.joined(separator: " · ") } ?? col?.text(s) ?? "\(model.pairCounts[row.song])"; f.toolTip = f.stringValue
            let ref = duplicates && row.match == nil
            if id == "name" { f.font = .systemFont(ofSize: 12, weight: ref ? .semibold : .regular) }
            let out = model.marks.contains(row.song)
            f.textColor = id == "notes" ? .systemOrange : out ? .secondaryLabelColor : .labelColor
            return f
        }
        func tableViewSelectionDidChange(_ n: Notification) { if !syncing { model.selected = Set(selected.map(\.spot)) } }
        var selected: [Row] { table?.selectedRowIndexes.compactMap { $0 < rows.count ? rows[$0] : nil } ?? [] }

        @objc func check(_ b: NSButton) { if b.tag < rows.count { model.toggle([rows[b.tag].song]) } }
        @objc func doubleClick() { if let t = table, t.clickedRow >= 0, t.clickedRow < rows.count { model.play(rows[t.clickedRow].song, with: rows[t.clickedRow].ref) } }
        func key(_ e: NSEvent) -> Bool {
            guard e.keyCode == 36, let s = selected.first, e.modifierFlags.intersection([.command, .control, .option]).isEmpty else { return false }
            model.play(s.song, with: s.ref); return true
        }

        // MARK: menus
        func menuNeedsUpdate(_ menu: NSMenu) {
            menu.removeAllItems()
            if menu === headerMenu {
                for c in table?.tableColumns ?? [] where !["mark", "name"].contains(c.identifier.rawValue) {
                    let i = NSMenuItem(title: c.title, action: #selector(toggleColumn), keyEquivalent: ""); i.target = self; i.representedObject = c.identifier.rawValue; i.state = c.isHidden ? .off : .on; menu.addItem(i)
                }
                return
            }
            guard let t = table, t.clickedRow >= 0, t.clickedRow < rows.count else { return }
            if !t.selectedRowIndexes.contains(t.clickedRow) { t.selectRowIndexes([t.clickedRow], byExtendingSelection: false) }
            let sel = selected, songs = sel.map(\.song), first = rows[t.clickedRow]
            var actions: [(String, () -> Void)?] = [
                (L("Play", "Riproduci"), { self.model.play(first.song, with: first.ref) }),
                (L("Show in Finder", "Mostra nel Finder"), { self.model.reveal(songs) }),
                (L("Edit Tags…", "Modifica tag…"), { Windows.tags(self.model, self.model.group(self.model.selected)) }),
                (L("Spectrogram…", "Spettrogramma…"), { Windows.spectrogram(self.model, self.model.group(self.model.selected)) }), nil,
                (songs.allSatisfy(model.marks.contains) ? L("Keep", "Tieni") : L("Mark for the Trash", "Segna per il Cestino"), { self.model.toggle(songs) }),
                (L("Invert All Marks", "Inverti tutti i segni"), { self.model.invert(self.rows.map(\.song)) }),
                (L("Unmark All", "Togli tutti i segni"), { self.model.unmarkAll() })]
            if duplicates {
                let pairs = sel.compactMap { $0.match?.key }
                if sel.count == 1, sel[0].match != nil { actions += [nil, (L("Use as Reference", "Usa come riferimento"), { self.model.makeReference(sel[0].song, insteadOf: sel[0].ref) })] }
                if !pairs.isEmpty { actions += [nil, (pairs.count == 1 ? L("Ignore This Pair", "Ignora questa coppia") : L("Ignore \(pairs.count) Pairs", "Ignora \(pairs.count) coppie"), { self.model.ignore(pairs) })] }
            }
            for a in actions {
                guard let a else { menu.addItem(.separator()); continue }
                let i = NSMenuItem(title: a.0, action: #selector(run), keyEquivalent: ""); i.target = self; i.representedObject = Action(a.1); menu.addItem(i)
            }
        }
        final class Action { let f: () -> Void; init(_ f: @escaping () -> Void) { self.f = f } }
        @objc func run(_ i: NSMenuItem) { (i.representedObject as? Action)?.f() }
        @objc func toggleColumn(_ i: NSMenuItem) {
            guard let id = i.representedObject as? String else { return }
            if let k = model.settings.hiddenColumns.firstIndex(of: id) { model.settings.hiddenColumns.remove(at: k) } else { model.settings.hiddenColumns.append(id) }
        }
    }
}
