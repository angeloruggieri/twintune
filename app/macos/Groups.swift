// Duplicates as one continuous list: each reference song with all its similar songs. SPDX-License-Identifier: MIT
import AppKit
import SwiftUI

/// A song similar to the reference of the group it is listed in.
struct Similar { let song: Int, match: Match, score: Float, duplicate: Bool }
struct SimilarGroup: Identifiable {
    let ref: Int, items: [Similar]        // most similar first
    var id: Int { ref }
    var top: Float { items[0].score }
}
/// One similar song inside one group. The same song can be similar to several references.
struct Spot: Hashable { let ref: Int, song: Int }

enum GroupSort: String, CaseIterable, Codable {
    case similarity, count, space, quality, title
    var name: String {
        switch self {
        case .similarity: L("Most similar first", "Più simili prima")
        case .count: L("Most similar songs", "Più brani simili")
        case .space: L("Most space to recover", "Più spazio recuperabile")
        case .quality: L("Largest quality gap", "Maggiore differenza di qualità")
        case .title: L("Title", "Titolo")
        }
    }
}

extension Song { var shown: String { title.isEmpty ? (name as NSString).deletingPathExtension : title } }

extension Model {
    /// Groups the matches. Every group lists all the songs directly similar to its reference. A song
    /// gets a group of its own only for a match that no other group already shows side by side.
    /// Unless `resort` is set, groups already on screen stay where they are and new ones go to the end.
    func rebuildGroups(resort: Bool = false) {
        // Groups the user is working on keep their reference.
        let busy = resort ? [] : Set(groups.filter { g in g.items.contains { marks.contains($0.song) } || selected.contains { $0.ref == g.ref } }.map(\.ref))
        var near = [[Similar]](repeating: [], count: songs.count)
        for m in matches where !ignored.contains(m.key) && !gone.contains(m.a) && !gone.contains(m.b) {
            let dup = m.precise >= Float(settings.precise) && !m.varied
            near[m.a].append(Similar(song: m.b, match: m, score: m.best, duplicate: dup))
            near[m.b].append(Similar(song: m.a, match: m, score: m.best, duplicate: dup))
        }
        pairCounts = near.map(\.count)
        // Who is offered as reference: the user's choice, then songs that stay, then the best copy.
        struct Rank { let song, pin, out, rating, tags: Int, size: Int64 }
        let ranks = songs.indices.filter { !near[$0].isEmpty }.map { i -> Rank in
            let s = songs[i]
            return Rank(song: i, pin: pinned.firstIndex(of: i) ?? (busy.contains(i) ? pinned.count : Int.max), out: marks.contains(i) ? 1 : 0, rating: -Int((s.rating * 5).rounded()),
                        tags: -[s.artist, s.title, s.album, s.year, s.track, s.genre].filter { !$0.isEmpty }.count, size: -s.size)
        }.sorted { ($0.out, $0.pin, $0.rating, $0.tags, $0.size, $0.song) < ($1.out, $1.pin, $1.rating, $1.tags, $1.size, $1.song) }

        let slack: Float = 5                  // points a hidden match may exceed the shown ones by
        var seenIn = [[Int: Float]](repeating: [:], count: songs.count), out: [SimilarGroup] = []
        hubs = []
        for r in ranks {
            let i = r.song
            let needed = near[i].contains { n in
                !hubs.contains(n.song) && !seenIn[i].contains { hub, v in !marks.contains(hub) && n.score <= min(v, seenIn[n.song][hub] ?? -100) + slack }
            }
            if !needed { continue }
            hubs.insert(i)
            for n in near[i] { seenIn[n.song][i] = n.score }
            out.append(SimilarGroup(ref: i, items: near[i].sorted { $0.score != $1.score ? $0.score > $1.score : $0.song < $1.song }))
        }

        func order<K: Comparable>(_ key: (SimilarGroup) -> K) {        // largest key first, then most similar
            let k = Dictionary(uniqueKeysWithValues: out.map { ($0.ref, key($0)) })
            out.sort { let x = k[$0.ref]!, y = k[$1.ref]!; return x != y ? x > y : $0.top != $1.top ? $0.top > $1.top : $0.ref < $1.ref }
        }
        switch settings.groupSort {
        case .similarity: order { $0.top }
        case .count: order { $0.items.count }
        case .space: order { g in g.items.filter(\.duplicate).reduce(Int64(0)) { $0 + songs[$1.song].size } }
        case .quality: order { g in songs[g.ref].rating - g.items.map { songs[$0.song].rating }.min()! }
        case .title: order { $0.top }; out = out.map { ($0, songs[$0.ref].shown) }.sorted { $0.1.localizedStandardCompare($1.1) == .orderedAscending }.map(\.0)
        }
        if resort { unsorted = false } else if !placed.isEmpty {
            func place(_ g: SimilarGroup) -> Int { placed[g.ref] ?? g.items.compactMap { placed[$0.song] }.min() ?? Int.max }
            out = out.enumerated().map { (place($0.element), $0.offset, $0.element) }.sorted { ($0.0, $0.1) < ($1.0, $1.1) }.map(\.2)
        }
        placed = Dictionary(uniqueKeysWithValues: out.enumerated().map { ($0.element.ref, $0.offset) })
        if !filter.isEmpty { out = out.filter { matchesFilter(songs[$0.ref]) || $0.items.contains { matchesFilter(songs[$0.song]) } } }
        groups = out; if resort { layout += 1 }
        if isDuplicates && !selected.isEmpty {
            let there = Set(out.flatMap { g in [Spot(ref: g.ref, song: g.ref)] + g.items.map { Spot(ref: g.ref, song: $0.song) } })
            let still = selected.intersection(there); if still != selected { selected = still }
        }
    }
    var groupRows: [Row] {
        groups.enumerated().flatMap { n, g in [Row(group: n, ref: g.ref, song: g.ref, match: nil)] + g.items.map { Row(group: n, ref: g.ref, song: $0.song, match: $0.match) } }
    }
    func match(_ s: Spot) -> Similar? { s.ref == s.song ? nil : groups.first { $0.ref == s.ref }?.items.first { $0.song == s.song } }

    func mark(_ list: [Int], _ on: Bool) {
        for s in list { if on { marks.insert(s) } else { marks.remove(s) } }
        version += 1
        // The list is rebuilt only when a reference changes, so that rows do not move under the pointer.
        if list.contains(where: hubs.contains) { rebuildGroups() }
    }
    /// `song` takes the place of `ref` at the head of the group and is no longer to be trashed.
    func makeReference(_ song: Int, insteadOf ref: Int) {
        pinned.removeAll { $0 == song || $0 == ref }; pinned.insert(song, at: 0); marks.remove(song)
        rebuildGroups(); version += 1
        layout += 1; let s = Spot(ref: song, song: song); selected = [s]; scrollTarget = s
    }
    /// Pairs of the selection, for the command that ignores them.
    var chosenPairs: [PairKey] { selected.filter { $0.ref >= 0 && $0.ref != $0.song }.map { PairKey($0.ref, $0.song) } }
    /// Songs the commands act on: the selection.
    var targets: [Int] { Array(Set(selected.map(\.song))).sorted() }
    func markSelection() { let t = targets; if !t.isEmpty { mark(t, !t.allSatisfy(marks.contains)) } }
    func playSelection() {
        if let c = compared, let s = selected.first, selected.count == 1, c == s || playingSong == s.song { switchSong(); return }
        guard let s = selected.first, selected.count == 1 else { if playing != nil { togglePlay() }; return }
        if playingSong == s.song { togglePlay() } else { play(s.song, with: s.ref) }
    }
    /// Space listens (and switches between song and reference), backspace marks for the Trash, R makes it the reference.
    func listKey(_ e: NSEvent) -> Bool {
        guard e.modifierFlags.intersection([.command, .control, .option]).isEmpty else { return false }
        switch e.keyCode {
        case 49: guard !selected.isEmpty || playing != nil else { return false }; playSelection(); return true
        case 51: guard !selected.isEmpty else { return false }; markSelection(); return true
        default:
            guard e.charactersIgnoringModifiers?.lowercased() == "r", isDuplicates, selected.count == 1, let s = selected.first, s.ref != s.song else { return false }
            makeReference(s.song, insteadOf: s.ref); return true
        }
    }
}

// MARK: colours

extension Color {
    private static func dynamic(_ light: NSColor, _ dark: NSColor) -> Color { Color(nsColor: NSColor(name: nil) { $0.bestMatch(from: [.aqua, .darkAqua]) == .darkAqua ? dark : light }) }
    // The system teal and orange are too pale for text on white.
    static let duplicate = dynamic(NSColor(srgbRed: 0, green: 0.42, blue: 0.47, alpha: 1), .systemTeal)
    static let similar = dynamic(NSColor(srgbRed: 0.66, green: 0.30, blue: 0, alpha: 1), .systemOrange)
}

// MARK: glass

extension View {
    /// Liquid Glass on macOS 26 and later, a standard material before.
    @ViewBuilder func glassPanel() -> some View {
        if #available(macOS 26, *) { glassEffect(.regular, in: .capsule) } else { background(.regularMaterial, in: Capsule()).overlay(Capsule().strokeBorder(.quaternary)) }
    }
    @ViewBuilder func glassButton(prominent: Bool = false) -> some View {
        if #available(macOS 26, *) { if prominent { buttonStyle(.glassProminent) } else { buttonStyle(.glass) } }
        else { if prominent { buttonStyle(.borderedProminent) } else { buttonStyle(.bordered) } }
    }
}

