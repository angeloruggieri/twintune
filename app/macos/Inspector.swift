// Details of the selection, compared with the reference song. SPDX-License-Identifier: MIT
import SwiftUI

struct Inspector: View {
    @ObservedObject var model: Model
    var body: some View {
        let spots = model.selected.filter { $0.song < model.songs.count && $0.ref < model.songs.count }
        if spots.count > 1 { many(spots) }
        else if let s = spots.first { if let m = model.match(s) { pair(s, m) } else { single(s) } }
        else { ContentUnavailableView(L("No Selection", "Nessuna selezione"), systemImage: "music.note", description: Text(L("Select a song to see its details.", "Seleziona un brano per vederne i dettagli."))) }
    }

    private func pair(_ s: Spot, _ m: Similar) -> some View {
        let a = model.songs[s.ref], b = model.songs[s.song]
        return Form {
            Section {
                HStack(alignment: .top, spacing: 12) { side(s.ref, a, L("Reference", "Riferimento"), s); side(s.song, b, L("Copy", "Copia"), s) }.frame(maxWidth: .infinity)
            }.listRowBackground(Color.clear).listRowInsets(EdgeInsets())
            Section(L("Similarity", "Similarità")) {
                level(L("Recording", "Registrazione"), "Precise", m.match.precise, L("Same recording, even in another format", "Stessa registrazione, anche in un altro formato"))
                level(L("Music", "Musica"), "Content", m.match.content, L("Similar music, including covers and live versions", "Musica simile, comprese cover e versioni dal vivo"))
                level(L("Artist and title", "Artista e titolo"), "Tags", m.match.tags, L("Artist and title, or the file name", "Artista e titolo, oppure il nome del file"))
            }
            if let v = m.match.variation(s.song) {
                Section {
                    LabeledContent { Text(v).fontWeight(.medium) } label: { Text(L("Different speed or key", "Velocità o tonalità diversa")); Text(L("Copy compared with the reference", "Copia rispetto al riferimento")) }
                } footer: { Text(L("Excluded from “Mark Duplicates”.", "Esclusa da “Segna i duplicati”.")).font(.subheadline).foregroundStyle(.secondary) }
            }
            Section(L("Differences", "Differenze")) {
                let all = facts(a, b), diff = all.filter { $0.1 != $0.2 }
                Grid(alignment: .leading, horizontalSpacing: 10, verticalSpacing: 7) {
                    ForEach(diff, id: \.0) { f in GridRow { Text(f.0).foregroundStyle(.secondary); Text(f.1).lineLimit(2).frame(maxWidth: .infinity, alignment: .leading); Text(f.2).fontWeight(.medium).lineLimit(2).frame(maxWidth: .infinity, alignment: .leading) } }
                    if diff.isEmpty { Text(L("None", "Nessuna")).foregroundStyle(.secondary) }
                }.font(.callout)
            }
            Section {
                Button(L("Use as Reference", "Usa come riferimento")) { model.makeReference(s.song, insteadOf: s.ref) }
                Button(L("Ignore This Pair", "Ignora questa coppia")) { model.ignore([PairKey(s.ref, s.song)]) }.help(L("Never list this pair again", "Non mostrare più questa coppia"))
                Button(L("Compare Spectrograms…", "Confronta gli spettrogrammi…")) { Windows.spectrogram(model, [s.ref, s.song]) }
                Button(L("Edit Tags…", "Modifica tag…")) { Windows.tags(model, [s.song, s.ref]) }
            }.buttonStyle(.link)
        }.formStyle(.grouped)
    }
    private func side(_ i: Int, _ s: Song, _ role: String, _ spot: Spot) -> some View {
        VStack(spacing: 6) {
            Artwork(model: model, song: i, ref: i == spot.ref ? nil : spot.ref, size: 116)
            Text(role).font(.caption).foregroundStyle(.secondary)
            Text(s.name).font(.callout.weight(.medium)).multilineTextAlignment(.center).lineLimit(3).truncationMode(.middle).help(s.path)
            MarkButton(model: model, song: i)
        }.frame(maxWidth: .infinity)
    }
    private func level(_ t: String, _ method: String, _ v: Float, _ help: String) -> some View {
        LabeledContent { HStack(spacing: 8) { ProgressView(value: Double(max(0, v)), total: 100).frame(width: 64).accessibilityHidden(true); Text(v < 0 ? "–" : "\(Int(v.rounded()))%").monospacedDigit().frame(width: 40, alignment: .trailing) } } label: { Text(t); Text(method) }.help(help)
    }
    private func facts(_ a: Song, _ b: Song) -> [(String, String, String)] {
        func source(_ s: Song) -> String { s.origin > 0 ? "~\(s.origin) kbit/s" : s.transcode ? L("compressed", "compresso") : "–" }
        return zip(details(a), details(b)).map { ($0.0, $0.1, $1.1) } + [(L("Made from", "Ricavato da"), source(a), source(b))]
    }
    private func details(_ s: Song) -> [(String, String)] {
        func t(_ x: String) -> String { x.isEmpty ? "–" : x }
        return [(L("Quality", "Qualità"), s.error.isEmpty ? Fmt.num(s.rating) : "–"), (L("Format", "Formato"), s.format), ("Bitrate", "\(s.bitrate) kbit/s"), (L("Bandwidth", "Banda reale"), Fmt.num(s.maxFreq / 1000) + " kHz"),
                (L("Length", "Durata"), Fmt.time(s.duration)), (L("Size", "Dimensione"), Fmt.size(s.size)), (L("Modified", "Modificato"), Fmt.date(s.mtime)), (L("Title", "Titolo"), t(s.title)), (L("Artist", "Artista"), t(s.artist)), ("Album", t(s.album)),
                (L("Folder", "Cartella"), (s.folder as NSString).lastPathComponent)]
    }

    private func single(_ spot: Spot) -> some View {
        let s = model.songs[spot.song]
        return Form {
            Section {
                VStack(spacing: 8) {
                    Artwork(model: model, song: spot.song, size: 180)
                    Text(s.shown).font(.title3.weight(.semibold)).multilineTextAlignment(.center).lineLimit(3)
                    if !s.artist.isEmpty { Text(s.artist).foregroundStyle(.secondary).lineLimit(2) }
                }.frame(maxWidth: .infinity)
            }.listRowBackground(Color.clear)
            Section {
                ForEach(details(s).filter { $0.1 != "–" && $0.0 != L("Title", "Titolo") && $0.0 != L("Artist", "Artista") }, id: \.0) { d in LabeledContent(d.0, value: d.1) }
                LabeledContent(L("Sampling", "Campionamento"), value: "\(s.sampleRate.formatted()) Hz" + (s.bits > 0 ? " · \(s.bits) bit" : ""))
                if s.clipping > 0 { LabeledContent("Clipping", value: Fmt.num(s.clipping, 3) + "%") }
                if s.clicks > 0 { LabeledContent("Click", value: "\(s.clicks)") }
                if s.transcode { Label(s.origin > 0 ? L("Probably made from a file at about \(s.origin) kbit/s", "Probabilmente ricavato da un file a circa \(s.origin) kbit/s") : L("Probably made from a compressed file", "Probabilmente creato da un file compresso"), systemImage: "exclamationmark.triangle").foregroundStyle(Color.similar) }
                if !s.error.isEmpty { Label(s.error, systemImage: "xmark.octagon").foregroundStyle(.red) }
            }
            Section(L("Spectrum", "Spettro")) {
                HStack(alignment: .bottom, spacing: 1.5) { ForEach(s.spectrum.indices, id: \.self) { k in Capsule().fill(.tint).frame(height: max(2, 48 * CGFloat(s.spectrum[k]) / 255)) } }.frame(height: 48).accessibilityHidden(true)
            }
            Section {
                Button(L("Show in Finder", "Mostra nel Finder")) { model.reveal([spot.song]) }
                Button(L("Spectrogram…", "Spettrogramma…")) { Windows.spectrogram(model, [spot.song]) }
                Button(L("Edit Tags…", "Modifica tag…")) { Windows.tags(model, model.group([spot])) }
            }.buttonStyle(.link)
        }.formStyle(.grouped)
    }
    private func many(_ spots: Set<Spot>) -> some View {
        let songs = Set(spots.map(\.song)), all = songs.allSatisfy(model.marks.contains)
        return ContentUnavailableView {
            Label(L("\(songs.count) songs selected", "\(songs.count) brani selezionati"), systemImage: "music.note.list")
        } description: { Text(Fmt.size(songs.reduce(0) { $0 + model.songs[$1].size })) } actions: {
            Button(all ? L("Keep", "Tieni") : L("Mark for the Trash", "Segna per il Cestino")) { model.mark(Array(songs), !all) }
        }
    }
}
