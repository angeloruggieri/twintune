// Controls for the Touch Bar: what they are depends on the scan and on the selection. SPDX-License-Identifier: MIT
import AppKit
import Combine

private extension NSTouchBarItem.Identifier {
    static let scan = Self("twintune.scan"), stop = Self("twintune.stop"), progress = Self("twintune.progress"), play = Self("twintune.play"), listen = Self("twintune.listen")
    static let position = Self("twintune.position"), mark = Self("twintune.mark"), auto = Self("twintune.auto"), trash = Self("twintune.trash")
}

@MainActor final class TouchBar: NSObject {
    let bar = NSTouchBar()
    private let model: Model
    private var bag = Set<AnyCancellable>()
    private let progress = NSTextField(labelWithString: "")
    private let listen = NSSegmentedControl(labels: [L("Reference", "Riferimento"), L("Copy", "Copia")], trackingMode: .selectOne, target: nil, action: nil)
    private let position = NSSlider(value: 0, minValue: 0, maxValue: 1, target: nil, action: nil)
    private var buttons: [NSTouchBarItem.Identifier: NSButton] = [:]

    init(_ m: Model) {
        model = m; super.init()
        func add(_ id: NSTouchBarItem.Identifier, _ v: NSView, _ name: String) { let i = NSCustomTouchBarItem(identifier: id); i.view = v; i.customizationLabel = name; bar.templateItems.insert(i) }
        func button(_ id: NSTouchBarItem.Identifier, _ title: String, _ icon: String, _ action: Selector, _ color: NSColor? = nil) {
            let b = NSButton(title: title, image: Self.icon(icon), target: self, action: action); b.imagePosition = title.isEmpty ? .imageOnly : .imageLeading; b.bezelColor = color
            buttons[id] = b; add(id, b, title)
        }
        button(.scan, L("Find Duplicates", "Trova duplicati"), "magnifyingglass", #selector(scan), .controlAccentColor)
        button(.stop, L("Stop", "Interrompi"), "stop.fill", #selector(stop))
        button(.play, "", "play.fill", #selector(play))
        button(.mark, L("Mark", "Segna"), "trash", #selector(mark))
        button(.auto, L("Mark Duplicates…", "Segna i duplicati…"), "wand.and.stars", #selector(auto))
        button(.trash, "", "trash.fill", #selector(trash), .systemRed)
        progress.font = .monospacedDigitSystemFont(ofSize: 15, weight: .regular); add(.progress, progress, L("Progress", "Avanzamento"))
        listen.target = self; listen.action = #selector(choose); add(.listen, listen, L("Listen", "Ascolta"))
        position.widthAnchor.constraint(greaterThanOrEqualToConstant: 100).isActive = true; position.target = self; position.action = #selector(seek); add(.position, position, L("Position", "Posizione"))
        // The notification comes before the change: look at the model right after it.
        m.objectWillChange.debounce(for: .milliseconds(30), scheduler: DispatchQueue.main).sink { [weak self] in self?.refresh() }.store(in: &bag)
        m.live.objectWillChange.throttle(for: .milliseconds(200), scheduler: DispatchQueue.main, latest: true).sink { [weak self] in self?.tick() }.store(in: &bag)
        refresh()
    }
    private static func icon(_ n: String) -> NSImage { NSImage(systemSymbolName: n, accessibilityDescription: nil) ?? NSImage() }

    private func refresh() {
        let one = model.selected.count == 1 ? model.selected.first : nil, pair = model.compared ?? one.flatMap { $0.ref >= 0 && $0.ref != $0.song ? $0 : nil }
        var ids: [NSTouchBarItem.Identifier] = []
        if model.running { ids.append(.stop); if model.selected.isEmpty && model.playing == nil { ids.append(.progress) } }
        else if model.selected.isEmpty && model.playing == nil { ids.append(.scan) }
        if one != nil || model.playing != nil { ids.append(.play) }
        if pair != nil { ids.append(.listen) }
        if model.playing != nil { ids.append(.position) }
        if !model.selected.isEmpty { ids.append(.mark) } else if model.playing == nil && model.isDuplicates && !model.groups.isEmpty && model.marks.isEmpty { ids.append(.auto) }
        if !model.marks.isEmpty { ids += [.flexibleSpace, .trash] }
        if bar.defaultItemIdentifiers != ids { bar.defaultItemIdentifiers = ids }

        // Short of room, the words leave their place to the controls of the song.
        buttons[.stop]!.imagePosition = ids.contains(.progress) ? .imageLeading : .imageOnly; buttons[.stop]!.setAccessibilityLabel(L("Stop", "Interrompi"))
        buttons[.scan]!.isEnabled = !model.settings.folders.isEmpty
        buttons[.play]!.image = Self.icon(model.playing != nil && !model.paused ? "pause.fill" : "play.fill"); buttons[.play]!.setAccessibilityLabel(L("Play or pause", "Riproduci o pausa"))
        let on = !model.selected.isEmpty && model.targets.allSatisfy(model.marks.contains)
        buttons[.mark]!.title = on ? L("Keep", "Tieni") : L("Mark", "Segna"); buttons[.mark]!.image = Self.icon(on ? "arrow.uturn.backward" : "trash")
        buttons[.trash]!.title = L("Trash \(model.marks.count)…", "Cestina \(model.marks.count)…"); buttons[.trash]!.imagePosition = .imageLeading
        if let p = pair { listen.selectedSegment = model.playingSong == p.ref ? 0 : model.playingSong == p.song ? 1 : -1 }
        tick()
    }
    private func tick() {
        progress.stringValue = model.live.line + (model.live.fraction > 0 ? " · \(Int(model.live.fraction * 100))%" : "")
        if model.playing != nil { position.doubleValue = model.live.position }
    }

    @objc private func scan() { model.page = .duplicates; model.start(.duplicates) }
    @objc private func stop() { model.stop() }
    @objc private func play() { if model.playing != nil { model.togglePlay() } else { model.playSelection() } }
    @objc private func choose() {
        if let c = model.compared { if (model.playingSong == c.song) != (listen.selectedSegment == 1) { model.switchSong() } }
        else if let s = model.selected.first {
            model.play(s.song, with: s.ref); if listen.selectedSegment == 0 { model.switchSong() }
        }
    }
    @objc private func seek() { model.seek(position.doubleValue) }
    @objc private func mark() { model.markSelection() }
    @objc private func auto() { model.showAuto = true }
    @objc private func trash() { model.trashMarked() }          // always asks first
}
