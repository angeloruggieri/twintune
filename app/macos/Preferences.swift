// Settings window and the panel that marks duplicates. SPDX-License-Identifier: MIT
import AppKit
import SwiftUI

struct Threshold: View {
    let name: String
    var help = ""
    @Binding var on: Bool
    @Binding var value: Double
    var body: some View {
        HStack(spacing: 12) {
            Toggle(name, isOn: $on).labelsHidden().toggleStyle(.switch).controlSize(.mini)
            VStack(alignment: .leading, spacing: 2) {
                Text(name)
                if !help.isEmpty { Text(help).font(.subheadline).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true) }
            }.frame(maxWidth: .infinity, alignment: .leading)
            Slider(value: $value, in: 1...100).frame(width: 160).disabled(!on).accessibilityLabel(name)
            Text("\(Int(value.rounded()))%").monospacedDigit().foregroundStyle(on ? .primary : .secondary).frame(width: 44, alignment: .trailing)
        }
    }
}

let methodNames = (precise: L("Same recording (Precise)", "Stessa registrazione (Precise)"), content: L("Similar music (Content)", "Musica simile (Content)"), tags: L("Artist and title (Tags)", "Artista e titolo (Tags)"))

/// Settings as in the system apps: one pane per icon in the toolbar.
@MainActor func settingsController(_ m: Model) -> NSTabViewController {
    let t = NSTabViewController(); t.tabStyle = .toolbar
    func add<V: View>(_ title: String, _ icon: String, _ v: V) {
        let h = NSHostingController(rootView: v.formStyle(.grouped).scrollDisabled(true).frame(width: 560).fixedSize()); h.sizingOptions = .preferredContentSize; h.title = title
        let i = NSTabViewItem(viewController: h); i.label = title; i.image = NSImage(systemSymbolName: icon, accessibilityDescription: nil); t.addTabViewItem(i)
    }
    add(L("Search", "Ricerca"), "magnifyingglass", SearchPane(model: m))
    add(L("Cache", "Cache"), "internaldrive", CachePane(model: m))
    add(L("Advanced", "Avanzate"), "gearshape.2", AdvancedPane(model: m))
    return t
}

struct SearchPane: View {
    @ObservedObject var model: Model
    var body: some View {
        Form {
            Section {
                Threshold(name: methodNames.precise, help: L("Regardless of format, bitrate and volume", "Indipendente da formato, bitrate e volume"), on: $model.settings.usePrecise, value: $model.settings.precise)
                Threshold(name: methodNames.content, help: L("Includes covers, live versions and remasters", "Include cover, versioni dal vivo e rimasterizzazioni"), on: $model.settings.useContent, value: $model.settings.content)
                Threshold(name: methodNames.tags, help: L("Uses the file name when tags are missing. The percentage is always shown", "Usa il nome del file se mancano i tag. La percentuale è sempre visibile"), on: $model.settings.useTags, value: $model.settings.tags)
            } footer: { note(L("A pair is listed when it reaches at least one threshold. Lower thresholds give more results and more false positives.", "Una coppia viene elencata se raggiunge almeno una soglia. Soglie più basse aumentano i risultati e i falsi positivi.")) }
            Section {
                Toggle(isOn: $model.settings.useSpeed) { Text(L("Other speeds and keys", "Altre velocità e tonalità")); Text(L("Recognises the same recording at speeds up to ±10% or in another key", "Riconosce la stessa registrazione con velocità fino a ±10% o in un'altra tonalità")) }.toggleStyle(.switch).controlSize(.mini).disabled(!model.settings.usePrecise && !model.settings.useContent)
                Threshold(name: L("Similar length only", "Solo durata simile"), help: L("Maximum difference in length between two songs", "Differenza di durata massima tra due brani"), on: $model.settings.useDuration, value: $model.settings.duration)
            } footer: { note(L("Changes apply from the next search.", "Le modifiche si applicano dalla ricerca successiva.")) }
        }.disabled(model.running)
    }
}
private func note(_ t: String) -> some View { Text(t).font(.subheadline).foregroundStyle(.secondary).frame(maxWidth: .infinity, alignment: .leading) }

struct CachePane: View {
    @ObservedObject var model: Model
    @Local private var message = ""
    var body: some View {
        Form {
            Section {
                LabeledContent(L("Contents", "Contenuto"), value: model.cacheInfo)
                LabeledContent(L("Missing files", "File inesistenti")) { HStack { if !message.isEmpty { Text(message).foregroundStyle(.secondary) }; Button(L("Remove", "Rimuovi")) { let n = tt_prune(model); message = n == 1 ? L("1 removed", "1 rimosso") : L("\(n) removed", "\(n) rimossi") } } }
                LabeledContent(L("Analysed songs", "Brani analizzati")) { Button(L("Clear…", "Svuota…")) { if showAlert(L("Clear the cache?", "Svuotare la cache?"), L("All songs will be analysed again at the next search. Ignored pairs are kept.", "Alla prossima ricerca tutti i brani verranno rianalizzati. Le coppie ignorate vengono conservate."), buttons: [L("Clear", "Svuota"), L("Cancel", "Annulla")], style: .warning) == 0 { tt_clear(model) } } }
                LabeledContent(L("Ignored pairs", "Coppie ignorate")) { Button(L("Forget…", "Dimentica…")) { if showAlert(L("Forget all ignored pairs?", "Dimenticare tutte le coppie ignorate?"), L("The pairs will be listed again from the next search.", "Le coppie compariranno di nuovo dalla prossima ricerca."), buttons: [L("Forget", "Dimentica"), L("Cancel", "Annulla")], style: .warning) == 0 { tt_forget(model) } } }
            } footer: { note(L("Stores the results of the song analysis.", "Conserva i risultati dell'analisi dei brani.")) }
            Section { LabeledContent { Button(L("Show", "Mostra")) { NSWorkspace.shared.activateFileViewerSelecting([Place.data]) } } label: { Text(L("Location", "Posizione")); Text(Place.data.path).lineLimit(2).truncationMode(.middle).textSelection(.enabled) } }
        }.disabled(model.running).onAppear { model.refreshCacheInfo() }
    }
}

struct AdvancedPane: View {
    @ObservedObject var model: Model
    var body: some View {
        Form {
            Section {
                Picker(L("Processor cores used", "Core del processore usati"), selection: $model.settings.threads) { Text(L("All", "Tutti")).tag(0); ForEach(1...max(1, ProcessInfo.processInfo.processorCount), id: \.self) { Text("\($0)").tag($0) } }
                LabeledContent(L("Original settings", "Impostazioni iniziali")) {
                    Button(L("Restore…", "Ripristina…")) {
                        guard showAlert(L("Restore the default settings?", "Ripristinare le impostazioni predefinite?"), L("Thresholds, columns and marking criteria will be reset. Folders are kept.", "Verranno ripristinati soglie, colonne e criteri per segnare i duplicati. Le cartelle vengono conservate."), buttons: [L("Restore", "Ripristina"), L("Cancel", "Annulla")], style: .warning) == 0 else { return }
                        var s = Settings(); s.folders = model.settings.folders; s.window = model.settings.window; model.settings = s
                    }
                }
            }
        }.disabled(model.running)
    }
}

let priorityNames = [L("Folder order", "Ordine cartelle"), L("Format order", "Ordine formati"), L("Higher quality", "Qualità più alta"), L("Higher bitrate", "Bitrate più alto"), L("Longer", "Più lungo"),
                     L("Larger file", "File più grande"), L("Older file", "File più vecchio"), L("Newer file", "File più recente"), L("Higher sample rate", "Frequenza di campionamento più alta"), L("More complete tags", "Tag più completi")]

struct AutomarkView: View {
    @ObservedObject var model: Model
    let close: () -> Void
    var body: some View {
        let s = model.settings
        VStack(alignment: .leading, spacing: 14) {
            Text(L("Mark Duplicates", "Segna i duplicati")).font(.title3.weight(.semibold))
            Text(L("Marks the lower-quality copies and keeps the best one. Current marks are replaced.", "Segna le copie di qualità inferiore e conserva la migliore. I segni attuali vengono sostituiti.")).foregroundStyle(.secondary).fixedSize(horizontal: false, vertical: true)
            VStack(alignment: .leading, spacing: 10) {
                Text(L("Required conditions", "Condizioni richieste")).font(.headline)
                Threshold(name: methodNames.precise, on: $model.settings.autoUsePrecise, value: $model.settings.autoPrecise).disabled(!s.usePrecise)
                Threshold(name: methodNames.content, on: $model.settings.autoUseContent, value: $model.settings.autoContent).disabled(!s.useContent)
                Threshold(name: methodNames.tags, on: $model.settings.autoUseTags, value: $model.settings.autoTags)
            }
            Text(L("Criteria for the file to keep, in order of priority", "Criteri per scegliere il file da tenere, in ordine di priorità")).font(.headline)
            HStack(alignment: .top, spacing: 12) {
                order(L("Criteria", "Criteri"), $model.settings.autoPriorities, empty: "") { priorityNames[$0] } add: { ForEach(priorityNames.indices.filter { !s.autoPriorities.contains($0) }, id: \.self) { i in Button(priorityNames[i]) { model.settings.autoPriorities.append(i) } } }
                order(L("Preferred folders", "Cartelle preferite"), $model.settings.autoFolders, empty: L("No preference", "Nessuna preferenza")) { ($0 as NSString).lastPathComponent } add: { ForEach(s.folders.filter { !s.autoFolders.contains($0.path) }) { f in Button(f.path) {
                    model.settings.autoFolders.append(f.path)
                    // Without this criterion the list of folders would have no effect.
                    if !model.settings.autoPriorities.contains(0) { model.settings.autoPriorities.insert(0, at: 0) }
                } } }
                order(L("Preferred formats", "Formati preferiti"), $model.settings.autoFormats, empty: L("No preference", "Nessuna preferenza")) { $0.uppercased() } add: { ForEach(["flac", "m4a", "wav", "aiff", "ape", "wv", "opus", "ogg", "mp3", "wma", "aac", "tta", "mpc"].filter { !s.autoFormats.contains($0) }, id: \.self) { f in Button(f.uppercased()) { model.settings.autoFormats.append(f) } } }
            }.frame(height: 210)
            HStack {
                Text(L("Drag to change the order.", "Trascina per cambiare l'ordine.")).font(.callout).foregroundStyle(.secondary)
                Spacer(); Button(L("Cancel", "Annulla"), action: close).keyboardShortcut(.cancelAction)
                Button(L("Mark", "Segna")) { model.automark(); close() }.keyboardShortcut(.defaultAction).disabled(!(s.autoUsePrecise && s.usePrecise || s.autoUseContent && s.useContent || s.autoUseTags))
            }
        }.padding(20).frame(width: 760)
    }
    private func order<T: Hashable, M: View>(_ title: String, _ list: Binding<[T]>, empty: String, name: @escaping (T) -> String, @ViewBuilder add: () -> M) -> some View {
        VStack(alignment: .leading, spacing: 4) {
            HStack { Text(title); Spacer(); Menu { add() } label: { Image(systemName: "plus") }.menuIndicator(.hidden).fixedSize().accessibilityLabel(L("Add", "Aggiungi")) }
            List {
                ForEach(list.wrappedValue, id: \.self) { x in
                    HStack {
                        Text("\((list.wrappedValue.firstIndex(of: x) ?? 0) + 1)").monospacedDigit().foregroundStyle(.secondary).frame(width: 18, alignment: .trailing)
                        Text(name(x)).lineLimit(1).truncationMode(.middle); Spacer()
                        Button { list.wrappedValue.removeAll { $0 == x } } label: { Image(systemName: "xmark") }.buttonStyle(.borderless).accessibilityLabel(L("Remove", "Rimuovi"))
                    }
                }.onMove { list.wrappedValue.move(fromOffsets: $0, toOffset: $1) }
            }.scrollContentBackground(.hidden).background(.quinary, in: RoundedRectangle(cornerRadius: 8, style: .continuous)).overlay { if list.wrappedValue.isEmpty { Text(empty).foregroundStyle(.secondary) } }
        }
    }
}
