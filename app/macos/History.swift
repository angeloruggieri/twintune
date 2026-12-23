// What was moved or put in the Trash, and how to bring it back. SPDX-License-Identifier: MIT
import AppKit
import CTwintune
import SwiftUI

/// One file. Those of the same operation share `batch`.
struct Past: Codable, Identifiable, Equatable {
    var id = UUID()
    let batch: UUID, date: Date, trash: Bool, from, to: String, size: Int64
    var name: String { (from as NSString).lastPathComponent }
    /// Only a definite "does not exist" counts: the Trash may not be readable.
    var lost: Bool { var s = stat(); return lstat(to, &s) != 0 && (errno == ENOENT || errno == ENOTDIR) }
}

extension Model {
    static func loadHistory() -> [Past] { (try? Data(contentsOf: Place.history)).flatMap { try? JSONDecoder().decode([Past].self, from: $0) } ?? [] }
    private func saveHistory() {
        do { try JSONEncoder().encode(history).write(to: Place.history, options: .atomic) }
        catch { _ = showAlert(L("The history could not be saved", "Impossibile salvare la cronologia"), error.localizedDescription, style: .warning) }
    }
    func remember(_ new: [Past]) {
        guard let first = new.first else { return }
        history = Array((new + history).prefix(20000)); saveHistory()
        let batch = first.batch
        undo?.registerUndo(withTarget: self) { m in MainActor.assumeIsolated { m.restore(m.history.filter { $0.batch == batch }) } }
        undo?.setActionName(first.trash ? L("Move to Trash", "Sposta nel Cestino") : L("Move", "Sposta"))
    }
    /// Puts files back where they were. Never overwrites.
    func restore(_ list: [Past]) {
        guard !list.isEmpty else { status = L("Already restored", "Già ripristinati"); return }
        let fm = FileManager.default
        var back = Set<UUID>(), problems: [String] = [], refused: [URL] = []
        for p in list {
            if p.lost { problems.append(p.name + (p.trash ? L(": no longer in the Trash", ": non è più nel Cestino") : L(": not found in the destination folder", ": non si trova nella cartella di destinazione"))); continue }
            if fm.fileExists(atPath: p.from) { problems.append(p.name + L(": a file with this name already exists in the original folder", ": nella cartella originale esiste già un file con questo nome")); continue }
            guard fm.fileExists(atPath: (p.from as NSString).deletingLastPathComponent) else { problems.append(p.name + L(": original folder not reachable", ": cartella originale non raggiungibile")); continue }
            do { try fm.moveItem(atPath: p.to, toPath: p.from); back.insert(p.id); if !p.trash { tt_file_moved(engine, p.to, p.from) } }
            catch {
                let code = (error as NSError).code
                if p.trash && (code == NSFileReadNoPermissionError || code == NSFileWriteNoPermissionError) { refused.append(URL(fileURLWithPath: p.to)) }
                problems.append(p.name + ": " + error.localizedDescription)
            }
        }
        let paths = Set(list.filter { back.contains($0.id) }.map(\.from))
        gone = gone.filter { !paths.contains(songs[$0].path) }
        history.removeAll { back.contains($0.id) }; if !back.isEmpty { saveHistory() }
        rebuildGroups(); version += 1
        status = L("Restored: ", "Ripristinati: ") + Fmt.files(back.count)
        guard !problems.isEmpty else { return }
        let title = L("\(problems.count) files were not restored", problems.count == 1 ? "1 file non è stato ripristinato" : "\(problems.count) file non sono stati ripristinati"), text = problems.prefix(12).joined(separator: "\n")
        if refused.isEmpty { _ = showAlert(title, text, style: .warning) }
        else if showAlert(title, text + L("\n\nmacOS does not let Twintune take files out of the Trash. In the Finder, select them and choose File > Put Back.", "\n\nmacOS non permette a Twintune di prelevare file dal Cestino. Nel Finder selezionali e scegli File > Ripristina."), buttons: [L("Show in the Trash", "Mostra nel Cestino"), L("Cancel", "Annulla")]) == 0 { NSWorkspace.shared.activateFileViewerSelecting(Array(refused.prefix(50))) }
    }
    func clearHistory() { history = []; undo?.removeAllActions(withTarget: self); saveHistory() }
}

struct HistoryView: View {
    @ObservedObject var model: Model
    var body: some View {
        let batches = Dictionary(grouping: model.history, by: \.batch).values.sorted { $0[0].date > $1[0].date }
        VStack(spacing: 0) {
            if batches.isEmpty {
                ContentUnavailableView(L("No History", "Cronologia vuota"), systemImage: "clock.arrow.circlepath", description: Text(L("Files moved to the Trash or to a folder appear here.", "I file spostati nel Cestino o in una cartella compaiono qui."))).frame(maxHeight: .infinity)
            } else {
                List { ForEach(batches, id: \.[0].batch) { b in Section { ForEach(b) { row($0) } } header: { header(b) } } }.listStyle(.inset)
                Divider()
                HStack {
                    Text(L("Restoring returns files to their original folder.", "Il ripristino riporta i file nella cartella originale.")).font(.callout).foregroundStyle(.secondary)
                    Spacer()
                    Button(L("Clear History…", "Svuota cronologia…")) { if showAlert(L("Clear the history?", "Svuotare la cronologia?"), L("Twintune will no longer be able to restore the moved files.", "I file spostati non potranno più essere ripristinati da Twintune."), buttons: [L("Clear", "Svuota"), L("Cancel", "Annulla")], style: .warning) == 0 { model.clearHistory() } }
                }.padding(12)
            }
        }.frame(minWidth: 520, minHeight: 320)
    }
    private func header(_ b: [Past]) -> some View {
        HStack(alignment: .firstTextBaseline) {
            Text(b[0].trash ? L("Moved to the Trash", "Spostati nel Cestino") : L("Moved to ", "Spostati in ") + ((b[0].to as NSString).deletingLastPathComponent as NSString).lastPathComponent).font(.headline).foregroundStyle(.primary).lineLimit(1)
            Text(Fmt.date(Int64(b[0].date.timeIntervalSince1970)) + " · " + Fmt.files(b.count) + " · " + Fmt.size(b.reduce(0) { $0 + $1.size })).font(.subheadline).foregroundStyle(.secondary).lineLimit(1)
            Spacer(minLength: 12)
            Button(b.count == 1 ? L("Restore", "Ripristina") : L("Restore All", "Ripristina tutti")) { model.restore(b) }.buttonStyle(.borderless).font(.subheadline).foregroundStyle(.tint).fixedSize()
        }.padding(.vertical, 4)
    }
    private func row(_ p: Past) -> some View {
        let lost = p.lost
        return HStack(spacing: 12) {
            VStack(alignment: .leading, spacing: 2) {
                Text(p.name).lineLimit(1).truncationMode(.middle).foregroundStyle(lost ? .secondary : .primary)
                Text((p.from as NSString).deletingLastPathComponent).font(.callout).foregroundStyle(.secondary).lineLimit(1).truncationMode(.head)
            }.help(p.from)
            Spacer(minLength: 8)
            if lost { Text(p.trash ? L("No longer in the Trash", "Non è più nel Cestino") : L("Not found", "Non trovato")).font(.callout).foregroundStyle(.secondary) }
            else { Button(L("Restore", "Ripristina")) { model.restore([p]) }.controlSize(.small) }
        }.padding(.vertical, 2)
    }
}
