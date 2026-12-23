// Main window: sidebar, results, player. SPDX-License-Identifier: MIT
import SwiftUI
import UniformTypeIdentifiers

/// Same as @State. In recent SDKs @State is a macro whose plugin ships only with the full Xcode;
/// this keeps the project buildable with the Command Line Tools alone.
@MainActor @propertyWrapper struct Local<V>: DynamicProperty {
    @MainActor final class Box: ObservableObject { @Published var v: V; init(_ v: V) { self.v = v } }
    @StateObject private var box: Box
    init(wrappedValue: V) { _box = StateObject(wrappedValue: Box(wrappedValue)) }
    var wrappedValue: V { get { box.v } nonmutating set { box.v = newValue } }
    var projectedValue: Binding<V> { Binding(get: { box.v }, set: { box.v = $0 }) }
}

// MARK: sidebar

struct Sidebar: View {
    @ObservedObject var model: Model
    var body: some View {
        List(selection: Binding<Page?>(get: { model.page }, set: { if let p = $0 { model.page = p } })) {
            Section(L("Library", "Libreria")) {
                Label(L("Duplicates", "Duplicati"), systemImage: "square.on.square").badge(model.hasDuplicates ? model.groups.count : 0).tag(Page.duplicates)
                Label(L("Quality", "Qualità"), systemImage: "waveform").badge(model.analysed - model.gone.count).tag(Page.analysis)
            }
            Section(L("Folders", "Cartelle")) {
                ForEach(model.settings.folders) { f in
                    let there = FileManager.default.fileExists(atPath: f.path)
                    Label {
                        Text((f.path as NSString).lastPathComponent).lineLimit(1)
                        if f.group > 0 { Text(L("Group \(f.group)", "Gruppo \(f.group)")).font(.caption).foregroundStyle(.secondary) }
                    } icon: { if there { Image(systemName: "folder") } else { Image(systemName: "exclamationmark.triangle").foregroundStyle(.orange) } }
                        .badge(model.folderCounts[f.path] ?? 0).tag(Page.folder(f.path))
                        .help(there ? f.path : L("Folder not reachable. Check that the disk is connected.\n", "Cartella non raggiungibile. Verifica che il disco sia collegato.\n") + f.path)
                        .contextMenu { FolderMenu(model: model, path: f.path) }
                }
                Button { model.pickFolders() } label: { Label(L("Add Folder…", "Aggiungi cartella…"), systemImage: "plus") }.buttonStyle(.plain).foregroundStyle(.secondary).disabled(model.running)
            }
        }
        .listStyle(.sidebar)
        .safeAreaInset(edge: .bottom, spacing: 0) { if model.running { ScanProgress(model: model, live: model.live) } }
        .animation(.default, value: model.running)
    }
}

struct ScanProgress: View {
    let model: Model
    @ObservedObject var live: Live
    var body: some View {
        VStack(alignment: .leading, spacing: 6) {
            HStack {
                Text(L("Analysing", "Analisi in corso")).font(.callout.weight(.semibold)); Spacer()
                Button { model.stop() } label: { Image(systemName: "xmark.circle.fill").foregroundStyle(.secondary) }.buttonStyle(.plain).help(L("Stop and keep the results (⌘.)", "Interrompi e conserva i risultati (⌘.)")).accessibilityLabel("Stop")
            }
            ProgressView(value: live.fraction).controlSize(.small)
            Text(live.line).font(.caption).monospacedDigit().foregroundStyle(.secondary).lineLimit(1)
            if !live.remaining.isEmpty { Text(live.remaining).font(.callout).monospacedDigit().contentTransition(.numericText()) }
        }.padding(.horizontal, 16).padding(.vertical, 12).help(live.current)
    }
}

struct FolderMenu: View {
    @ObservedObject var model: Model
    let path: String
    var body: some View {
        Button(L("Show in Finder", "Mostra nel Finder")) { NSWorkspace.shared.activateFileViewerSelecting([URL(fileURLWithPath: path)]) }
        GroupPicker(model: model, path: path)
        Divider()
        Button(L("Remove from Twintune", "Rimuovi da Twintune"), role: .destructive) { if model.page == .folder(path) { model.page = .duplicates }; model.settings.folders.removeAll { $0.path == path } }.disabled(model.running)
    }
}
struct GroupPicker: View {
    @ObservedObject var model: Model
    let path: String
    var body: some View {
        Picker(L("Comparison Group", "Gruppo di confronto"), selection: Binding(get: { model.settings.folders.first { $0.path == path }?.group ?? 0 }, set: { g in if let i = model.settings.folders.firstIndex(where: { $0.path == path }) { model.settings.folders[i].group = g } })) {
            Text(L("None", "Nessuno")).tag(0); ForEach(1..<10) { Text(L("Group \($0)", "Gruppo \($0)")).tag($0) }
        }.disabled(model.running)
            .help(L("Folders in the same group are not compared with each other.", "Le cartelle dello stesso gruppo non vengono confrontate tra loro."))
    }
}

// MARK: detail

extension Model {
    var pageTitle: String {
        switch page { case .duplicates: L("Duplicates", "Duplicati"); case .analysis: L("Quality", "Qualità"); case .folder(let p): (p as NSString).lastPathComponent }
    }
    var pageSubtitle: String {
        var o: [String] = []
        if isDuplicates && hasDuplicates { let n = groups.count; o.append(n == 1 ? L("1 song with copies or similar songs", "1 brano con copie o simili") : L("\(n.formatted()) songs with copies or similar songs", "\(n.formatted()) brani con copie o simili")) }
        else if !isDuplicates && analysed > 0 { let n = listed.count; o.append(n == 1 ? L("1 song", "1 brano") : L("\(n.formatted()) songs", "\(n.formatted()) brani")) }
        let m = marks.count
        if m > 0 { o.append(L("\(m) marked, \(Fmt.size(markedSize))", "\(m) \(m == 1 ? "segnato" : "segnati"), \(Fmt.size(markedSize))")) }
        else if !running && !status.isEmpty { o.append(status) }
        return o.joined(separator: " · ")
    }
}

struct Detail: View {
    @ObservedObject var model: Model
    var body: some View {
        content
            .frame(maxWidth: .infinity, maxHeight: .infinity)
            .safeAreaInset(edge: .bottom, spacing: 0) { if model.playing != nil && model.playingSong != nil { PlayerBar(model: model, live: model.live).transition(.move(edge: .bottom).combined(with: .opacity)) } }
            .animation(.snappy, value: model.playing != nil)
    }
    @ViewBuilder private var content: some View {
        if model.settings.folders.isEmpty && model.songs.isEmpty {
            ContentUnavailableView {
                Label(L("No Folders", "Nessuna cartella"), systemImage: "music.note.list")
            } description: { Text(L("Add or drop here the folders to search for duplicates.", "Aggiungi o trascina qui le cartelle in cui cercare i duplicati.")) }
            actions: { Button(L("Add Folder…", "Aggiungi cartella…")) { model.pickFolders() }.buttonStyle(.borderedProminent).controlSize(.large) }
        } else if model.isDuplicates {
            if !model.groups.isEmpty { if model.settings.tableView { SongTable(model: model, duplicates: true).id(true) } else { GroupsView(model: model) } }
            else if !model.filter.isEmpty && model.hasDuplicates { nothing }
            else if model.running { waiting(L("Looking for duplicates", "Ricerca dei duplicati"), "square.on.square", L("Duplicates appear here during the analysis.", "I duplicati compaiono qui durante l'analisi.")) }
            else if model.hasDuplicates {
                ContentUnavailableView { Label(L("No Duplicates", "Nessun duplicato"), systemImage: "checkmark.circle") } description: { Text(L("Songs analysed: \(model.analysed.formatted()). No pair reaches the current thresholds.", "Brani analizzati: \(model.analysed.formatted()). Nessuna coppia raggiunge le soglie impostate.")) }
                    actions: { Button(L("Search Settings…", "Impostazioni di ricerca…")) { Windows.settings(model) } }
            } else { start(.duplicates, L("Find Duplicates", "Trova i duplicati"), "square.on.square", L("Compares the audio of the songs in the added folders.", "Confronta l'audio dei brani nelle cartelle aggiunte.")) }
        } else {
            VStack(spacing: 0) {
                if case .folder(let p) = model.page { folderBar(p) }
                if !model.listed.isEmpty { SongTable(model: model, duplicates: false).id(false) }
                else if !model.filter.isEmpty && model.analysed > 0 { nothing }
                else if model.running { waiting(L("Analysing the songs", "Analisi dei brani"), "waveform", L("Songs appear here during the analysis.", "I brani compaiono qui durante l'analisi.")) }
                else { start(.analysis, L("Check the Quality", "Controlla la qualità"), "waveform", L("Detects low quality, distortion, clicks and files made from compressed sources.", "Rileva bassa qualità, distorsione, click e file ricavati da sorgenti compresse.")) }
            }
        }
    }
    private var nothing: some View {
        ContentUnavailableView { Label(L("No Results for “\(model.filter)”", "Nessun risultato per “\(model.filter)”"), systemImage: "magnifyingglass") } description: { Text(L("Try another term.", "Prova con un altro termine.")) }
    }
    private func waiting(_ t: String, _ icon: String, _ text: String) -> some View {
        ContentUnavailableView { Label { Text(t) } icon: { Image(systemName: icon).symbolEffect(.pulse) } } description: { Text(text) }
    }
    private func start(_ mode: Mode, _ t: String, _ icon: String, _ text: String) -> some View {
        ContentUnavailableView { Label(t, systemImage: icon) } description: { Text(text) }
            actions: { Button(mode == .duplicates ? L("Find Duplicates", "Trova duplicati") : L("Analyse", "Analizza")) { model.start(mode) }.buttonStyle(.borderedProminent).controlSize(.large).disabled(model.settings.folders.isEmpty) }
    }
    private func folderBar(_ p: String) -> some View {
        HStack(spacing: 8) {
            Text(p).foregroundStyle(.secondary).lineLimit(1).truncationMode(.middle).help(p); Spacer()
            GroupPicker(model: model, path: p).fixedSize()
        }.font(.callout).controlSize(.small).padding(.horizontal, 16).padding(.vertical, 8).overlay(alignment: .bottom) { Divider() }
    }
}

// MARK: duplicates as a list

struct GroupsView: View {
    @ObservedObject var model: Model
    var body: some View {
        ScrollViewReader { proxy in
            List(selection: $model.selected) {
                if model.unsorted {
                    HStack { Text(L("New results added at the end of the list.", "Nuovi risultati aggiunti in fondo all'elenco.")).foregroundStyle(.secondary); Spacer(); Button(L("Sort Now", "Riordina")) { model.rebuildGroups(resort: true) } }
                        .font(.callout).padding(.vertical, 4).selectionDisabled()
                }
                ForEach(model.groups) { g in
                    // Results are replaced when a new scan starts.
                    if g.ref < model.songs.count {
                        Section {
                            ReferenceRow(model: model, song: g.ref).tag(Spot(ref: g.ref, song: g.ref)).id(Spot(ref: g.ref, song: g.ref))
                            ForEach(g.items, id: \.song) { i in SimilarRow(model: model, ref: g.ref, item: i).tag(Spot(ref: g.ref, song: i.song)).id(Spot(ref: g.ref, song: i.song)) }
                        } header: { GroupHeader(model: model, group: g) }
                    }
                }
            }
            .listStyle(.inset).environment(\.defaultMinListRowHeight, 52)
            .contextMenu(forSelectionType: Spot.self) { SongMenu(model: model, spots: $0) } primaryAction: { if let s = $0.first { model.play(s.song, with: s.ref) } }
            .onChange(of: model.scrollTarget) { if let t = model.scrollTarget { withAnimation { proxy.scrollTo(t) }; model.scrollTarget = nil } }
        }
    }
}

struct GroupHeader: View {
    @ObservedObject var model: Model
    let group: SimilarGroup
    // A row can be drawn once more after a new search has emptied the songs.
    var body: some View { if group.ref < model.songs.count { content } }
    @ViewBuilder private var content: some View {
        let s = model.songs[group.ref], dups = group.items.filter(\.duplicate).map(\.song), chosen = !dups.isEmpty && dups.allSatisfy(model.marks.contains)
        HStack(alignment: .firstTextBaseline, spacing: 6) {
            Text(s.shown).font(.headline).foregroundStyle(.primary).lineLimit(1)
            if !s.artist.isEmpty { Text(s.artist).font(.subheadline).foregroundStyle(.secondary).lineLimit(1) }
            Spacer(minLength: 12)
            if !dups.isEmpty {
                Button(chosen ? L("Unmark", "Togli il segno") : dups.count == 1 ? L("Mark Duplicate", "Segna il duplicato") : L("Mark \(dups.count) Duplicates", "Segna \(dups.count) duplicati")) { model.mark(dups, !chosen) }
                    .buttonStyle(.borderless).font(.subheadline).foregroundStyle(.tint).fixedSize()
                    .help(L("Marks the files for the Trash without moving them", "Segna i file per il Cestino, senza spostarli"))
            }
        }.padding(.vertical, 4)
    }
}

/// Format, quality and size: what tells copies apart.
func facts(_ s: Song) -> String {
    [s.format, "\(s.bitrate) kbit/s" + (s.origin > 0 ? L(" (from ~\(s.origin))", " (da ~\(s.origin))") : ""), Fmt.time(s.duration), Fmt.size(s.size)].joined(separator: " · ")
}

struct ReferenceRow: View {
    @ObservedObject var model: Model
    let song: Int
    // A row can be drawn once more after a new search has emptied the songs.
    var body: some View { if song < model.songs.count { content } }
    @ViewBuilder private var content: some View {
        let s = model.songs[song], out = model.marks.contains(song)
        HStack(spacing: 12) {
            Artwork(model: model, song: song)
            VStack(alignment: .leading, spacing: 2) {
                Text(s.name).lineLimit(1).truncationMode(.middle).foregroundStyle(out ? .secondary : .primary)
                Text(facts(s)).font(.callout).foregroundStyle(.secondary).lineLimit(1)
            }.help(s.path)
            Spacer(minLength: 8)
            Text(L("Reference", "Riferimento")).font(.callout).foregroundStyle(.secondary).help(L("Song the copies are compared with", "Brano con cui vengono confrontate le copie"))
            MarkButton(model: model, song: song)
        }.padding(.vertical, 4)
    }
}

struct SimilarRow: View {
    @ObservedObject var model: Model
    let ref: Int, item: Similar
    // A row can be drawn once more after a new search has emptied the songs.
    var body: some View { if max(ref, item.song) < model.songs.count { content } }
    @ViewBuilder private var content: some View {
        let s = model.songs[item.song], r = model.songs[ref], out = model.marks.contains(item.song)
        HStack(spacing: 12) {
            Artwork(model: model, song: item.song, ref: ref)
            VStack(alignment: .leading, spacing: 2) {
                Text(s.name).lineLimit(1).truncationMode(.middle).foregroundStyle(out ? .secondary : .primary)
                Text(facts(s)).font(.callout).foregroundStyle(.secondary).lineLimit(1)
            }.help(s.path)
            Spacer(minLength: 8)
            VStack(alignment: .trailing, spacing: 2) {
                Text("\(Int(item.score.rounded()))%").monospacedDigit().fontWeight(.medium)
                Text(note(s, r)).font(.callout).foregroundStyle(.secondary).lineLimit(1)
            }.accessibilityElement(children: .combine)
            MarkButton(model: model, song: item.song)
        }.padding(.vertical, 4)
    }
    private func note(_ s: Song, _ r: Song) -> String {
        let d = Int((s.duration - r.duration).rounded()), q = s.rating - r.rating
        if let v = item.match.variation(item.song) { return v }
        if !item.duplicate { return L("Similar", "Simile") }
        if abs(d) >= 2 { return d < 0 ? L("\(-d) s shorter", "\(-d) s in meno") : L("\(d) s longer", "\(d) s in più") }
        if s.error.isEmpty && r.error.isEmpty && abs(q) >= 0.3 { return q < 0 ? L("Lower quality", "Qualità inferiore") : L("Higher quality", "Qualità superiore") }
        return L("Same quality", "Stessa qualità")
    }
}

struct MarkButton: View {
    @ObservedObject var model: Model
    let song: Int
    var body: some View {
        let on = model.marks.contains(song)
        Button { model.mark([song], !on) } label: { Image(systemName: on ? "trash.circle.fill" : "trash.circle").font(.system(size: 20)).symbolRenderingMode(on ? .palette : .hierarchical).foregroundStyle(on ? AnyShapeStyle(.white) : AnyShapeStyle(.secondary), on ? AnyShapeStyle(Color.red) : AnyShapeStyle(.secondary)).contentTransition(.symbolEffect(.replace)) }
            .buttonStyle(.plain).frame(width: 28, height: 28).contentShape(Rectangle())
            .help(on ? L("Marked for the Trash. Click to keep it (⌫)", "Segnato per il Cestino. Fai clic per tenerlo (⌫)") : L("Mark for the Trash (⌫)", "Segna per il Cestino (⌫)"))
            .accessibilityLabel(L("Marked for the Trash", "Segnato per il Cestino")).accessibilityValue(on ? L("Yes", "Sì") : "No")
    }
}

struct SongMenu: View {
    @ObservedObject var model: Model
    let spots: Set<Spot>
    var body: some View {
        let songs = Array(Set(spots.map(\.song))).sorted(), one = spots.count == 1 ? spots.first : nil
        if let first = songs.first {
            Button(L("Play", "Riproduci")) { model.play(one?.song ?? first, with: one?.ref) }.disabled(one == nil)
            Button(L("Show in Finder", "Mostra nel Finder")) { model.reveal(songs) }
            Divider()
            Button(songs.allSatisfy(model.marks.contains) ? L("Keep", "Tieni") : L("Mark for the Trash", "Segna per il Cestino")) { model.mark(songs, !songs.allSatisfy(model.marks.contains)) }
            if let s = one, s.ref >= 0, s.ref != s.song { Button(L("Use as Reference", "Usa come riferimento")) { model.makeReference(s.song, insteadOf: s.ref) } }
            let pairs = spots.filter { $0.ref >= 0 && $0.ref != $0.song }.map { PairKey($0.ref, $0.song) }
            if !pairs.isEmpty { Button(pairs.count == 1 ? L("Ignore This Pair", "Ignora questa coppia") : L("Ignore \(pairs.count) Pairs", "Ignora \(pairs.count) coppie")) { model.ignore(pairs) } }
            Divider()
            Button(L("Edit Tags…", "Modifica tag…")) { Windows.tags(model, model.group(spots)) }
            Button(L("Spectrogram…", "Spettrogramma…")) { Windows.spectrogram(model, model.group(spots)) }
        }
    }
}
extension Model {
    /// The chosen songs plus, for a single one, those to compare it with.
    func group(_ spots: Set<Spot>) -> [Int] {
        guard spots.count == 1, let s = spots.first else { return Array(Array(Set(spots.map(\.song))).sorted().prefix(8)) }
        guard let g = groups.first(where: { $0.ref == s.ref }) else { return [s.song] }
        return Array(([s.song, g.ref] + g.items.map(\.song)).reduce(into: [Int]()) { if !$0.contains($1) { $0.append($1) } }.prefix(8))
    }
}

// MARK: player

struct PlayerBar: View {
    @ObservedObject var model: Model
    @ObservedObject var live: Live
    var body: some View {
        if let i = model.playingSong, i < model.songs.count {
            let s = model.songs[i]
            HStack(spacing: 12) {
                Button { model.togglePlay() } label: { Image(systemName: model.paused ? "play.fill" : "pause.fill").font(.title2).frame(width: 28, height: 28).contentTransition(.symbolEffect(.replace)) }.buttonStyle(.plain).accessibilityLabel(L("Play or pause", "Riproduci o pausa"))
                Artwork(model: model, song: i, size: 36, playable: false)
                VStack(alignment: .leading, spacing: 3) {
                    Text(s.shown).font(.callout.weight(.medium)).lineLimit(1)
                    HStack(spacing: 8) {
                        Text(model.elapsed); Slider(value: Binding(get: { live.position }, set: { model.seek($0) })).controlSize(.mini).accessibilityLabel(L("Position", "Posizione")); Text(model.left)
                    }.font(.caption).monospacedDigit().foregroundStyle(.secondary)
                }
                if let c = model.compared {
                    Picker("", selection: Binding(get: { i == c.song }, set: { if $0 != (i == c.song) { model.switchSong() } })) { Text(L("Reference", "Riferimento")).tag(false); Text(L("Copy", "Copia")).tag(true) }
                        .pickerStyle(.segmented).labelsHidden().fixedSize().help(L("Switch to the other song at the same moment, with matched volume (space)", "Passa all'altro brano nello stesso punto, a volume pareggiato (spazio)"))
                }
                Button { model.stopPlaying() } label: { Image(systemName: "xmark").font(.callout.weight(.semibold)).foregroundStyle(.secondary).frame(width: 24, height: 24) }.buttonStyle(.plain).accessibilityLabel(L("Close the player", "Chiudi il lettore"))
            }
            .padding(.leading, 16).padding(.trailing, 12).padding(.vertical, 8).frame(maxWidth: 640).glassPanel().padding(.horizontal, 20).padding(.vertical, 12)
        }
    }
}
