// The three columns of the main window and its toolbar. SPDX-License-Identifier: MIT
import AppKit
import Combine
import SwiftUI

private extension NSToolbarItem.Identifier {
    static let scan = Self("scan"), view = Self("view"), auto = Self("auto"), trash = Self("trash"), search = Self("search")
}

/// Observes the model itself: a sheet bound from outside a view does not notice when it has to open.
private struct Results: View {
    @ObservedObject var model: Model
    var body: some View {
        Detail(model: model).modifier(FolderDrop(model: model)).sheet(isPresented: $model.showAuto) { AutomarkView(model: model) { model.showAuto = false } }
    }
}

/// Sidebar, results and inspector. The toolbar follows their edges, so no control crosses a border.
@MainActor final class Shell: NSSplitViewController, NSToolbarDelegate, NSMenuDelegate, NSSearchFieldDelegate {
    private let model: Model
    private var bag = Set<AnyCancellable>(), items: [NSToolbarItem.Identifier: NSToolbarItem] = [:]
    private let search = NSSearchToolbarItem(itemIdentifier: .search)
    private var inspector: NSSplitViewItem!

    init(_ m: Model) {
        model = m; super.init(nibName: nil, bundle: nil)
        let side = NSSplitViewItem(sidebarWithViewController: host(Sidebar(model: m).modifier(FolderDrop(model: m))))
        side.minimumThickness = 200; side.maximumThickness = 320
        let list = NSSplitViewItem(viewController: host(Results(model: m)))
        list.minimumThickness = 440
        inspector = NSSplitViewItem(inspectorWithViewController: host(Inspector(model: m)))
        inspector.minimumThickness = 270; inspector.maximumThickness = 380; inspector.isCollapsed = !m.settings.inspector
        [side, list, inspector].forEach(addSplitViewItem)
        // The user can also drag the column closed.
        inspector.publisher(for: \.isCollapsed).dropFirst().receive(on: DispatchQueue.main).sink { [weak self] c in if let self, self.model.settings.inspector == c { self.model.settings.inspector = !c } }.store(in: &bag)
        // With the sidebar closed the progress moves to the title.
        m.live.$remaining.removeDuplicates().receive(on: DispatchQueue.main).sink { [weak self] _ in self?.titles() }.store(in: &bag)
        side.publisher(for: \.isCollapsed).receive(on: DispatchQueue.main).sink { [weak self] _ in self?.titles() }.store(in: &bag)
        m.objectWillChange.debounce(for: .milliseconds(20), scheduler: DispatchQueue.main).sink { [weak self] in self?.refresh() }.store(in: &bag)
    }
    required init?(coder: NSCoder) { nil }
    private func host<V: View>(_ v: V) -> NSViewController { let h = NSHostingController(rootView: v); h.sizingOptions = []; h.sceneBridgingOptions = []; return h }

    override func viewDidLoad() { super.viewDidLoad(); splitView.setPosition(230, ofDividerAt: 0) }
    func attach(_ w: NSWindow) {
        w.contentViewController = self
        let t = NSToolbar(identifier: "main"); t.delegate = self; t.displayMode = .iconOnly; t.allowsUserCustomization = false; t.autosavesConfiguration = false
        w.toolbar = t; w.toolbarStyle = .unified; refresh()
    }

    // MARK: toolbar
    func toolbarDefaultItemIdentifiers(_ t: NSToolbar) -> [NSToolbarItem.Identifier] { [.toggleSidebar, .sidebarTrackingSeparator, .scan, .view, .space, .auto, .trash, .space, .search, .inspectorTrackingSeparator, .flexibleSpace, .toggleInspector] }
    func toolbarAllowedItemIdentifiers(_ t: NSToolbar) -> [NSToolbarItem.Identifier] { toolbarDefaultItemIdentifiers(t) }
    func toolbar(_ t: NSToolbar, itemForItemIdentifier id: NSToolbarItem.Identifier, willBeInsertedIntoToolbar f: Bool) -> NSToolbarItem? {
        let item: NSToolbarItem
        switch id {
        case .search:
            search.searchField.delegate = self; search.searchField.placeholderString = L("Search", "Cerca"); search.preferredWidthForSearchField = 200; search.label = L("Search", "Cerca")
            return search
        case .view, .trash:
            let m = NSMenuToolbarItem(itemIdentifier: id); m.menu = NSMenu(); m.menu.delegate = self; m.menu.autoenablesItems = false; m.showsIndicator = true; item = m
            if id == .trash { m.target = self; m.action = #selector(trash) }
        case .scan, .auto: item = NSToolbarItem(itemIdentifier: id); item.target = self; item.action = id == .scan ? #selector(scan) : #selector(auto)
        default: return nil
        }
        item.isBordered = true; item.autovalidates = false; item.visibilityPriority = id == .scan || id == .trash ? .high : .standard; items[id] = item; DispatchQueue.main.async { self.refresh() }
        return item
    }
    private func titles() {
        guard let w = viewIfLoaded?.window else { return }
        let closed = splitViewItems.first?.isCollapsed ?? false, progress = model.running && closed ? model.live.remaining : ""
        w.title = model.pageTitle; w.subtitle = [model.pageSubtitle, progress].filter { !$0.isEmpty }.joined(separator: " · ")
    }
    private func refresh() {
        guard viewIfLoaded?.window != nil else { return }
        titles()
        if inspector.isCollapsed == model.settings.inspector { inspector.animator().isCollapsed = !model.settings.inspector }
        if search.searchField.currentEditor() == nil && search.searchField.stringValue != model.filter { search.searchField.stringValue = model.filter }
        func set(_ id: NSToolbarItem.Identifier, _ icon: String, _ label: String, _ help: String, _ on: Bool) {
            guard let i = items[id] else { return }
            if i.label != label || i.image?.name() != icon { let g = NSImage(systemSymbolName: icon, accessibilityDescription: label); g?.setName(icon); i.image = g }
            i.label = label; i.toolTip = help; i.isEnabled = on
        }
        let dup = model.isDuplicates, n = model.marks.count
        if model.running { set(.scan, "stop.fill", L("Stop", "Interrompi"), L("Stop and keep the results (⌘.)", "Interrompi e conserva i risultati (⌘.)"), true) }
        else { set(.scan, "arrow.clockwise", dup ? L("Find Duplicates", "Trova duplicati") : L("Analyse", "Analizza"), dup ? L("Find duplicates (⌘R)", "Trova i duplicati (⌘R)") : L("Check the quality (⇧⌘R)", "Controlla la qualità (⇧⌘R)"), !model.settings.folders.isEmpty) }
        set(.view, dup && !model.settings.tableView ? "list.bullet" : "tablecells", L("View", "Vista"), L("View and order", "Vista e ordine"), true)
        set(.auto, "wand.and.stars", L("Mark Duplicates…", "Segna i duplicati…"), L("Mark the lower-quality copies", "Segna le copie di qualità inferiore"), dup && !model.groups.isEmpty)
        set(.trash, n == 0 ? "trash" : "trash.fill", L("Move to the Trash…", "Sposta nel Cestino…"), n == 0 ? L("No songs marked", "Nessun brano segnato") : L("Move \(Fmt.files(n)) to the Trash (⌘⌫)", "Sposta \(Fmt.files(n)) nel Cestino (⌘⌫)"), n > 0)
    }
    @objc private func scan() { if model.running { model.stop() } else { model.start(model.isDuplicates || model.hasDuplicates ? .duplicates : .analysis) } }
    @objc private func auto() { model.showAuto = true }
    @objc private func trash() { model.trashMarked() }
    func find() { search.beginSearchInteraction() }
    func controlTextDidChange(_ n: Notification) { model.filter = search.searchField.stringValue }

    // MARK: menus
    private final class Act { let f: () -> Void; init(_ f: @escaping () -> Void) { self.f = f } }
    @objc private func run(_ i: NSMenuItem) { (i.representedObject as? Act)?.f() }
    func menuNeedsUpdate(_ menu: NSMenu) {
        menu.removeAllItems()
        func add(_ m: NSMenu, _ title: String, _ icon: String? = nil, on: Bool = false, _ f: @escaping () -> Void) {
            let i = NSMenuItem(title: title, action: #selector(run), keyEquivalent: ""); i.target = self; i.representedObject = Act(f); i.state = on ? .on : .off; i.image = icon.flatMap { NSImage(systemSymbolName: $0, accessibilityDescription: nil) }; m.addItem(i)
        }
        let model = model
        if menu === (items[.trash] as? NSMenuToolbarItem)?.menu {
            add(menu, L("Move to the Trash…", "Sposta nel Cestino…")) { model.trashMarked() }
            add(menu, L("Move to a Folder…", "Sposta in una cartella…")) { model.moveMarked() }
            menu.addItem(.separator()); add(menu, L("Unmark All", "Togli tutti i segni")) { model.unmarkAll() }; return
        }
        if model.isDuplicates {
            add(menu, L("As a List", "Come elenco"), "list.bullet", on: !model.settings.tableView) { model.settings.tableView = false }
            add(menu, L("As a Table", "Come tabella"), "tablecells", on: model.settings.tableView) { model.settings.tableView = true }
            menu.addItem(.sectionHeader(title: L("Sort By", "Ordina per")))
            for g in GroupSort.allCases { add(menu, g.name, on: model.settings.groupSort == g) { if model.settings.groupSort == g { model.rebuildGroups(resort: true) } else { model.settings.groupSort = g } } }
        }
        if !model.isDuplicates || model.settings.tableView {
            let sub = NSMenu(), h = NSMenuItem(title: L("Columns", "Colonne"), action: nil, keyEquivalent: ""); h.submenu = sub
            for c in optionalColumns(model.isDuplicates) {
                let on = !model.settings.hiddenColumns.contains(c.id)
                add(sub, c.title, on: on) { if on { model.settings.hiddenColumns.append(c.id) } else { model.settings.hiddenColumns.removeAll { $0 == c.id } } }
            }
            if menu.numberOfItems > 0 { menu.addItem(.separator()) }; menu.addItem(h)
        }
    }
}

/// Folders can be dropped anywhere.
struct FolderDrop: ViewModifier {
    @ObservedObject var model: Model
    @Local private var over = false
    func body(content: Content) -> some View {
        content.onDrop(of: [.fileURL], isTargeted: $over) { items in
            for i in items { _ = i.loadObject(ofClass: URL.self) { u, _ in
                guard let u, (try? u.resourceValues(forKeys: [.isDirectoryKey]).isDirectory) == true else { return }
                Task { @MainActor in if !model.running { model.addFolders([u.path]) } } } }
            return true
        }.overlay { if over && !model.running { RoundedRectangle(cornerRadius: 12, style: .continuous).strokeBorder(Color.accentColor, lineWidth: 3).padding(4).allowsHitTesting(false) } }
    }
}
