// Main window: sidebar, results, inspector, player (Views, Table, Inspector, Shell). SPDX-License-Identifier: MIT
'use strict';
const WINDOW = new URLSearchParams(location.search).get('window') || 'main';

let V = null;                  // the state sent by the app
let S = [];                    // songs
const selected = new Map();    // key -> spot
const marks = new Set(), gone = new Set();
let anchor = null, cursor = null, playing = null, progress = null, automarkOpen = false;
let sort = null, seenOrder = null;
const widths = {};
const key = (ref, song) => `${ref}:${song}`;

async function load() {
  const v = await invoke('view', { songsVersion: V ? V.songsVersion : null });
  if (V && v.version < V.version) return;
  if (v.songs) S = v.songs;
  V = v;
  IT = v.it;
  marks.clear(); v.marks.forEach((i) => marks.add(i));
  gone.clear(); v.gone.forEach((i) => gone.add(i));
  selected.clear(); v.selected.forEach((s) => selected.set(key(s.ref, s.song), s));
}

const act = async (action) => answer(await invoke('act', { action }), action);

// What the app answers: a question, a message or nothing.
async function answer(r, action) {
  if (!r) return true;
  if (r.alert) await showAlert(r.alert.title, r.alert.text);
  if (r.open === 'settings') openSettings();
  if (r.ask) {
    if ((await showAlert(r.ask.title, r.ask.text, r.ask.buttons, r.ask.danger)) !== 0) return false;
    if (action.type === 'start') return act({ ...action, force: true });
    if (action.type === 'planTrash') return act({ type: 'trash', list: r.list });
    if (action.type === 'planMove') return act({ type: 'move', list: r.list, dir: action.dir });
  }
  return r;
}

const settings = (change) => act({ type: 'settings', settings: { ...V.settings, ...change } });
const isDuplicates = () => V.page === 'duplicates';

// ---------- commands ----------
async function pickFolders() {
  if (V.running) return;
  const p = await T.dialog.open({ directory: true, multiple: true });
  if (p) act({ type: 'addFolders', paths: [].concat(p) });
}
const start = (duplicates) => act({ type: 'start', duplicates, force: false });
const startHere = () => start(isDuplicates() || V.hasDuplicates);
async function moveMarked() {
  if (!marks.size) return;
  const dir = await T.dialog.open({ directory: true, defaultPath: V.settings.moveFolder || undefined, title: L('Move here', 'Sposta qui') });
  if (dir) act({ type: 'planMove', dir });
}
const trashMarked = () => marks.size && act({ type: 'planTrash' });
async function exportList() {
  if (!V.analysed) return;
  const path = await T.dialog.save({ defaultPath: 'twintune.csv', filters: [{ name: 'CSV', extensions: ['csv'] }] });
  if (path) act({ type: 'export', path, rows: allRows().map((r) => [r.group, { ref: r.ref, song: r.song }]) });
}
const openWindow = (kind, title, width, height, query = '') => invoke('open_window', { kind, title, width, height, query });
const openSettings = () => openWindow('settings', L('Search', 'Ricerca'), 600, 560);
const openHistory = () => openWindow('history', L('History', 'Cronologia'), 680, 460);
const openTags = (songs) => songs.length && openWindow('tags', L('Edit tags', 'Modifica tag'), 860, 440, `&songs=${songs.join(',')}&scan=${V.scan}`);
const openSpectrogram = (songs) => songs.length && openWindow('spectrogram', L('Spectrogram', 'Spettrogramma'), 980, 620, `&songs=${songs.join(',')}`);
const SHOW_IN_FOLDER = () => (WINDOWS ? L('Show in File Explorer', 'Mostra in Esplora file') : L('Show in Folder', 'Mostra nella cartella'));
const reveal = (songs) => T.opener.revealItemInDir(songs.slice(0, 20).map((i) => S[i].path));
const play = (song, ref = -1) => act({ type: 'play', song, reference: ref });
const togglePlay = () => act({ type: 'togglePlay' });

const chosenSongs = () => [...new Set([...selected.values()].map((s) => s.song))].sort((a, b) => a - b);
const chosenPairs = () => [...selected.values()].filter((s) => s.ref >= 0 && s.ref !== s.song).map((s) => [s.ref, s.song]);
const allMarked = (songs) => songs.every((i) => marks.has(i));
function markSelection() {
  const t = chosenSongs();
  if (t.length) act({ type: 'mark', songs: t, on: !allMarked(t) });
}
const oneSelected = () => (selected.size === 1 ? selected.values().next().value : null);
const canBeReference = () => { const s = oneSelected(); return isDuplicates() && s && s.ref >= 0 && s.ref !== s.song ? s : null; };
const useAsReference = () => { const s = canBeReference(); if (s) act({ type: 'reference', song: s.song, old: s.ref }); };
const ignorePairs = () => { const p = chosenPairs(); if (p.length) act({ type: 'ignore', pairs: p }); };
// The chosen songs plus, for a single one, those to compare it with.
function comparisonGroup() {
  const s = oneSelected();
  if (!s) return chosenSongs().slice(0, 8);
  const g = V.groups.find((g) => g.ref === s.ref);
  if (!g) return [s.song];
  return [...new Set([s.song, g.ref, ...g.items.map((i) => i.song)])].slice(0, 8);
}

// ---------- rows ----------
const SCORES = [['precise', '% Precise'], ['content', '% Content'], ['tags', '% Tags']];
const by = (f) => (a, b) => (f(a) < f(b) ? -1 : f(a) > f(b) ? 1 : 0);
const collator = new Intl.Collator(undefined, { numeric: true, sensitivity: 'base' });
const byText = (f) => (a, b) => collator.compare(f(a), f(b));
const notes = (s) => (s.error ? s.error : s.origin > 0 ? L(`made from ~${s.origin}?`, `ricavato da ~${s.origin}?`) : s.transcode ? L('lossy source?', 'sorgente compressa?') : '');

function columns() {
  const c = (id, title, width, text, less, right = false) => ({ id, title, width, text, less, right });
  return [
    c('name', L('File', 'File'), 280, (s) => s.name, byText((s) => s.name)),
    c('rating', L('Quality', 'Qualità'), 88, (s) => Fmt.num(s.rating), by((s) => s.rating)),
    c('duration', L('Length', 'Durata'), 54, (s) => Fmt.time(s.duration), by((s) => s.duration), true),
    c('size', L('Size', 'Dimensione'), 80, (s) => Fmt.size(s.size), by((s) => s.size), true),
    c('date', L('Date', 'Data'), 118, (s) => Fmt.date(s.mtime), by((s) => s.mtime)),
    c('bitrate', 'Kbit/s', 56, (s) => `${s.bitrate}`, by((s) => s.bitrate), true),
    c('format', L('Format', 'Formato'), 60, (s) => s.format, byText((s) => s.format)),
    c('artist', L('Artist', 'Artista'), 120, (s) => s.artist, byText((s) => s.artist)),
    c('title', L('Title', 'Titolo'), 140, (s) => s.title, byText((s) => s.title)),
    c('album', 'Album', 120, (s) => s.album, byText((s) => s.album)),
    c('maxfreq', L('Max freq.', 'Freq. max'), 74, (s) => `${Fmt.num(s.maxFreq / 1000)} kHz`, by((s) => s.maxFreq), true),
    c('clipping', 'Clipping', 64, (s) => (s.clipping === 0 ? '–' : `${Fmt.num(s.clipping, 3)}%`), by((s) => s.clipping), true),
    c('spectrum', L('Spectrum', 'Spettro'), 100, () => '', by((s) => s.maxFreq)),
    c('notes', L('Notes', 'Note'), 120, notes, by((s) => (s.error ? 2 : 0) + (s.transcode ? 1 : 0))),
    c('samplerate', 'Hz', 58, (s) => `${s.sampleRate}`, by((s) => s.sampleRate), true),
    c('bits', 'Bit', 38, (s) => (s.bits > 0 ? `${s.bits}` : '–'), by((s) => s.bits), true),
    // Smallest level difference in the file, full scale = 1. Only meaningful for lossless files.
    c('step', 'Step', 74, (s) => (s.bits > 0 ? `1/${2 ** (s.bits - 1)}` : '–'), by((s) => s.bits), true),
    c('channels', L('Ch.', 'Can.'), 38, (s) => `${s.channels}`, by((s) => s.channels), true),
    c('clicks', 'Click', 44, (s) => `${s.clicks}`, by((s) => s.clicks), true),
    c('silence', L('Silence', 'Silenzio'), 60, (s) => `${Fmt.num(s.silence)} s`, by((s) => s.silence), true),
    c('absmean', L('Mean', 'Media'), 52, (s) => Fmt.num(s.absMean, 3), by((s) => s.absMean), true),
    c('absmax', L('Peak', 'Picco'), 52, (s) => Fmt.num(s.absMax, 3), by((s) => s.absMax), true),
    c('group', L('Group', 'Gruppo'), 56, (s) => (s.folderGroup > 0 ? `${s.folderGroup}` : '–'), by((s) => s.folderGroup), true),
    c('folder', L('Folder', 'Cartella'), 320, (s) => s.folder, byText((s) => s.folder)),
  ];
}
const columnHelp = () => ({
  precise: L('Same recording', 'Stessa registrazione'), content: L('Similar music', 'Musica simile'), tags: L('Similar artist and title, or file name', 'Artista e titolo simili, o nome del file'),
  pairs: L('Number of similar songs', 'Numero di brani simili'), rating: L('From 0 to 10: real bandwidth, bitrate, clipping and other defects', 'Da 0 a 10: banda reale, bitrate, clipping e altri difetti'),
  maxfreq: L('Highest frequency with real content', 'Frequenza più alta con contenuto reale'), clipping: L('Share of samples cut at full scale', 'Percentuale di campioni tagliati al massimo volume'),
  date: L('Last change of the file', 'Ultima modifica del file'), step: L('Smallest level difference (lossless files only)', 'Differenza minima di livello (solo file lossless)'),
  group: L('Folder group', 'Gruppo della cartella'), mark: L('Marked for the Trash', 'Segnato per il Cestino'),
});
function optionalColumns() {
  const extra = isDuplicates() ? [...SCORES, ['pairs', L('Pairs', 'Coppie')]] : [];
  return [...extra, ...columns().filter((c) => c.id !== 'name').map((c) => [c.id, c.title])];
}
function toggleColumn(id) {
  const hidden = V.settings.hiddenColumns;
  settings({ hiddenColumns: hidden.includes(id) ? hidden.filter((h) => h !== id) : [...hidden, id] });
}

const groupRows = () => V.groups.flatMap((g, n) => [{ group: n, ref: g.ref, song: g.ref, match: null }, ...g.items.map((i) => ({ group: n, ref: g.ref, song: i.song, match: i.m }))]);

// The rows of the page, in the order of the table.
function allRows() {
  if (!isDuplicates()) {
    const idx = [...V.listed];
    const col = sort && columns().find((c) => c.id === sort.id);
    if (col) idx.sort((a, b) => (sort.asc ? col.less(S[a], S[b]) : col.less(S[b], S[a])));
    return idx.map((song, i) => ({ group: i, ref: -1, song, match: null }));
  }
  if (!sort) return groupRows();
  let groups = V.groups.map((g, n) => [{ group: n, ref: g.ref, song: g.ref, match: null }, ...g.items.map((i) => ({ group: n, ref: g.ref, song: i.song, match: i.m }))]);
  const dir = sort.asc ? 1 : -1;
  if (SCORES.some((s) => s[0] === sort.id)) {
    const score = (r) => (r.match ? r.match[sort.id] : -1);
    groups = groups.map((g) => [g[0], ...g.slice(1).sort((a, b) => dir * (score(a) - score(b)))]);
    const top = (g) => Math.max(0, ...g.slice(1).map(score));
    groups.sort((a, b) => dir * (top(a) - top(b)));
  } else if (sort.id === 'pairs') {
    groups.sort((a, b) => dir * (V.pairCounts[a[0].song] - V.pairCounts[b[0].song]) || a[0].group - b[0].group);
  } else {
    const col = columns().find((c) => c.id === sort.id);
    if (col) groups.sort((a, b) => dir * col.less(S[a[0].song], S[b[0].song]));
  }
  return groups.flatMap((g, n) => g.map((r) => ({ ...r, group: n })));
}

// ---------- selection ----------
let rowSpots = [];             // spots in the order on screen
function select(list, keep = false) {
  if (!keep) selected.clear();
  list.forEach((s) => selected.set(key(s.ref, s.song), { ref: s.ref, song: s.song }));
  invoke('act', { action: { type: 'select', spots: [...selected.values()] } });
  drawRows();
  drawInspector();
  drawToolbar();
}
function clickRow(spot, e) {
  const k = key(spot.ref, spot.song);
  const extend = e.ctrlKey || e.metaKey;
  if (e.shiftKey && anchor) {
    const a = rowSpots.findIndex((s) => key(s.ref, s.song) === anchor), b = rowSpots.findIndex((s) => key(s.ref, s.song) === k);
    cursor = k;
    if (a >= 0 && b >= 0) return select(rowSpots.slice(Math.min(a, b), Math.max(a, b) + 1), extend);
  }
  anchor = cursor = k;
  if (extend && selected.has(k)) {
    selected.delete(k);
    return select([], true);
  }
  select([spot], extend);
}

// ---------- layout ----------
const sidebarEl = h('aside', { class: 'sidebar' });
const toolbarEl = h('header', { class: 'head toolbar', 'data-tauri-drag-region': '' });
const contentEl = h('div', { class: 'content' });
const playerEl = h('div');
const mainEl = h('main', { class: 'main' }, toolbarEl, contentEl, playerEl);
const inspectorEl = h('aside', { class: 'inspector' });
let scroller = null, drawRows = () => {};

function draw() {
  mainEl.classList.toggle('last', !V.settings.inspector);
  sidebarEl.style.display = V.settings.sidebar ? '' : 'none';
  inspectorEl.style.display = V.settings.inspector ? '' : 'none';
  drawSidebar();
  drawToolbar();
  drawContent();
  drawInspector();
  drawPlayer();
  drawAutomark();
}

// ---------- sidebar ----------
const sideButton = () => h('button', { class: 'tool', tip: L('Sidebar (Ctrl+Alt+S)', 'Barra laterale (Ctrl+Alt+S)'), onclick: () => settings({ sidebar: !V.settings.sidebar }) }, icon('sidebar'));
const moreButton = () => h('button', { class: 'tool', tip: L('All commands', 'Tutti i comandi'), onclick: (e) => { const r = e.currentTarget.getBoundingClientRect(); menu(mainMenu(), r.left, r.bottom + 4); } }, icon('more'));
const progressBox = h('div', { class: 'progress-box' });

function drawProgress() {
  progressBox.style.display = V.running ? '' : 'none';
  if (!V.running) return;
  const p = progress || { line: L('Listing files…', 'Elenco dei file…'), remaining: '', current: '', fraction: 0 };
  progressBox.dataset.tip = p.current;
  progressBox.replaceChildren(
    h('div', { class: 'row-flex' }, h('span', { class: 'callout semi grow' }, L('Analysing', 'Analisi in corso')),
      h('button', { class: 'icon-btn', tip: L('Stop and keep the results (Ctrl+.)', 'Interrompi e conserva i risultati (Ctrl+.)'), onclick: () => act({ type: 'stop' }) }, icon('xcircle'))),
    h('div', { class: 'meter' }, h('i', { style: `width:${p.fraction * 100}%` })),
    h('div', { class: 'caption second one' }, p.line),
    p.remaining && h('div', { class: 'callout' }, p.remaining));
}

function folderMenu(f) {
  return [
    { title: SHOW_IN_FOLDER(), run: () => T.opener.revealItemInDir(f.path) },
    { title: L('Comparison Group', 'Gruppo di confronto'), off: V.running, sub: groupChoices(f) },
    '-',
    { title: L('Remove from Twintune', 'Rimuovi da Twintune'), off: V.running, run: () => act({ type: 'removeFolder', path: f.path }) },
  ];
}
const groupName = (n) => (n ? L(`Group ${n}`, `Gruppo ${n}`) : L('None', 'Nessuno'));
const groupChoices = (f) => [...Array(10).keys()].map((n) => ({ title: groupName(n), on: f.group === n, run: () => act({ type: 'folderGroup', path: f.path, group: n }) }));

function drawSidebar() {
  const item = (page, name, title, count, folder, extra = {}) => h('div', {
    class: `side-item${V.page === page && (!folder || V.folder === folder) ? ' on' : ''}${extra.warn ? ' warn' : ''}`,
    tip: extra.tip, role: 'button', 'aria-current': V.page === page && (!folder || V.folder === folder) ? 'page' : null, oncontextmenu: extra.menu,
    onclick: () => act({ type: 'page', page, folder }),
  }, icon(name), h('span', { class: 'one' }, title), extra.note && h('span', { class: 'caption second one' }, extra.note), h('span', { class: 'grow' }), count > 0 && h('span', { class: 'badge' }, `${count}`));
  const scrollTop = sidebarEl.querySelector('.side-list')?.scrollTop || 0;
  sidebarEl.replaceChildren(
    h('div', { class: 'head', 'data-tauri-drag-region': '' }, h('span', { class: 'brand grow', 'data-tauri-drag-region': '' }, 'Twintune'), moreButton(), sideButton()),
    h('div', { class: 'side-list' },
      h('div', { class: 'side-title' }, L('Library', 'Libreria')),
      item('duplicates', 'copies', L('Duplicates', 'Duplicati'), V.hasDuplicates ? V.groups.length : 0),
      item('analysis', 'wave', L('Quality', 'Qualità'), V.analysed - gone.size),
      h('div', { class: 'side-title' }, L('Folders', 'Cartelle')),
      V.folders.map((f) => item('folder', f.there ? 'folder' : 'warning', baseName(f.path), f.count, f.path, {
        warn: !f.there,
        note: f.group > 0 && groupName(f.group),
        tip: f.there ? f.path : L('Folder not reachable. Check that the disk is connected.\n', 'Cartella non raggiungibile. Verifica che il disco sia collegato.\n') + f.path,
        menu: (e) => menu(folderMenu(f), e.clientX, e.clientY),
      })),
      h('div', { class: `side-item add${V.running ? ' off' : ''}`, role: 'button', onclick: pickFolders }, icon('plus'), L('Add Folder…', 'Aggiungi cartella…'))),
    progressBox);
  sidebarEl.querySelector('.side-list').scrollTop = scrollTop;
  drawProgress();
}

// ---------- toolbar ----------
const pageTitle = () => (V.page === 'duplicates' ? L('Duplicates', 'Duplicati') : V.page === 'analysis' ? L('Quality', 'Qualità') : baseName(V.folder));
function pageSubtitle() {
  const o = [];
  if (isDuplicates() && V.hasDuplicates) {
    const n = V.groups.length;
    o.push(n === 1 ? L('1 song with copies or similar songs', '1 brano con copie o simili') : L(`${Fmt.int(n)} songs with copies or similar songs`, `${Fmt.int(n)} brani con copie o simili`));
  } else if (!isDuplicates() && V.analysed > 0) {
    const n = V.listed.length;
    o.push(n === 1 ? L('1 song', '1 brano') : L(`${Fmt.int(n)} songs`, `${Fmt.int(n)} brani`));
  }
  const m = marks.size;
  if (m > 0) o.push(L(`${m} marked, ${Fmt.size(V.markedSize)}`, `${m} ${m === 1 ? 'segnato' : 'segnati'}, ${Fmt.size(V.markedSize)}`));
  else if (!V.running && V.status) o.push(V.status);
  if (!V.settings.sidebar && V.running && progress?.remaining) o.push(progress.remaining);
  return o.join(' · ');
}

function viewMenu() {
  const list = [];
  if (isDuplicates()) {
    list.push({ title: L('As a List', 'Come elenco'), icon: 'list', on: !V.settings.tableView, run: () => settings({ tableView: false }) },
      { title: L('As a Table', 'Come tabella'), icon: 'table', on: V.settings.tableView, run: () => settings({ tableView: true }) },
      { section: L('Sort By', 'Ordina per') });
    const names = [['similarity', L('Most similar first', 'Più simili prima')], ['count', L('Most similar songs', 'Più brani simili')], ['space', L('Most space to recover', 'Più spazio recuperabile')], ['quality', L('Largest quality gap', 'Maggiore differenza di qualità')], ['title', L('Title', 'Titolo')]];
    for (const [id, title] of names) {
      list.push({ title, on: V.settings.groupSort === id, run: () => { sort = null; if (V.settings.groupSort === id) act({ type: 'resort' }); else settings({ groupSort: id }); } });
    }
  }
  if (!isDuplicates() || V.settings.tableView) {
    if (list.length) list.push('-');
    list.push({ title: L('Columns', 'Colonne'), sub: optionalColumns().map(([id, title]) => ({ title, on: !V.settings.hiddenColumns.includes(id), run: () => toggleColumn(id) })) });
  }
  return list;
}

const trashMenu = () => [
  { title: L('Move to the Trash…', 'Sposta nel Cestino…'), off: !marks.size, run: trashMarked },
  { title: L('Move to a Folder…', 'Sposta in una cartella…'), off: !marks.size, run: moveMarked },
  '-',
  { title: L('Unmark All', 'Togli tutti i segni'), off: !marks.size, run: () => act({ type: 'unmarkAll' }) },
];

// Every command of the menu bar of the macOS app.
function mainMenu() {
  const none = !selected.size, noScan = V.running || !V.folders.length;
  const item = (title, run, k, off, on) => ({ title, run, key: k, off, ...(on === undefined ? {} : { on }) });
  return [
    { title: 'File', sub: [
      item(L('Add Folder…', 'Aggiungi cartella…'), pickFolders, 'Ctrl+O', V.running), '-',
      item(L('Find Duplicates', 'Trova duplicati'), () => { act({ type: 'page', page: 'duplicates' }); start(true); }, 'Ctrl+R', noScan),
      item(L('Check the Quality', 'Controlla la qualità'), () => start(V.hasDuplicates), 'Ctrl+Shift+R', noScan),
      item(L('Stop', 'Interrompi'), () => act({ type: 'stop' }), 'Ctrl+.', !V.running), '-',
      item(L('Move Marked Files to the Trash…', 'Sposta i file segnati nel Cestino…'), trashMarked, 'Ctrl+⌫', !marks.size),
      item(L('Move Marked Files to a Folder…', 'Sposta i file segnati in una cartella…'), moveMarked, '', !marks.size),
      item(L('Export List…', 'Esporta elenco…'), exportList, 'Ctrl+E', !V.analysed), '-',
      item(L('History', 'Cronologia'), openHistory, 'Ctrl+Y'),
    ] },
    { title: L('Edit', 'Modifica'), sub: [
      item(L('Undo', 'Annulla'), () => act({ type: 'undo' }), 'Ctrl+Z', !V.history), '-',
      item(L('Select All', 'Seleziona tutto'), () => select(rowSpots), 'Ctrl+A'),
      item(L('Find', 'Cerca'), () => searchInput.focus(), 'Ctrl+F'),
    ] },
    { title: L('Song', 'Brano'), sub: [
      item(L('Play or Pause', 'Riproduci o pausa'), () => (playing ? togglePlay() : act({ type: 'playSelection' })), 'Ctrl+P', !playing && !oneSelected()),
      item(L('Switch Copy and Reference', 'Passa da copia a riferimento'), () => act({ type: 'switch' }), 'Ctrl+Shift+P', !playing?.compared), '-',
      item(L('Mark or Keep', 'Segna o tieni'), markSelection, 'Ctrl+D', none),
      item(L('Mark Duplicates…', 'Segna i duplicati…'), openAutomark, 'Ctrl+Shift+D', !isDuplicates() || !V.groups.length),
      item(L('Unmark All', 'Togli tutti i segni'), () => act({ type: 'unmarkAll' }), '', !marks.size), '-',
      item(L('Use as Reference', 'Usa come riferimento'), useAsReference, '', !canBeReference()),
      item(L('Ignore This Pair', 'Ignora questa coppia'), ignorePairs, '', !chosenPairs().length), '-',
      item(L('Edit Tags…', 'Modifica tag…'), () => openTags(comparisonGroup()), '', none),
      item(L('Spectrogram…', 'Spettrogramma…'), () => openSpectrogram(comparisonGroup()), '', none),
      item(SHOW_IN_FOLDER(), () => reveal(chosenSongs()), 'Ctrl+Alt+R', none),
    ] },
    { title: L('View', 'Vista'), sub: [
      item(L('Duplicates', 'Duplicati'), () => act({ type: 'page', page: 'duplicates' }), 'Ctrl+1', false, isDuplicates()),
      item(L('Quality', 'Qualità'), () => act({ type: 'page', page: 'analysis' }), 'Ctrl+2', false, V.page === 'analysis'), '-',
      item(L('Duplicates as a Table', 'Duplicati come tabella'), () => settings({ tableView: !V.settings.tableView }), 'Ctrl+T', !isDuplicates(), V.settings.tableView),
      item(L('Inspector', 'Informazioni'), () => settings({ inspector: !V.settings.inspector }), 'Ctrl+I', false, V.settings.inspector), '-',
      item(L('Sidebar', 'Barra laterale'), () => settings({ sidebar: !V.settings.sidebar }), 'Ctrl+Alt+S'),
      item(L('Full Screen', 'Schermo intero'), fullScreen, 'F11'),
    ] },
    '-',
    item(L('Settings…', 'Impostazioni…'), openSettings, 'Ctrl+,'),
    item(L('About Twintune', 'Informazioni su Twintune'), about),
    item(L('Quit Twintune', 'Esci da Twintune'), () => appWindow.close(), 'Ctrl+Q'),
  ];
}
const fullScreen = async () => appWindow.setFullscreen(!(await appWindow.isFullscreen()));
const about = async () => showAlert('Twintune', `${L('Version', 'Versione')} ${await T.app.getVersion()}\n${L('Finds duplicate and similar songs by comparing their audio.', "Trova i brani duplicati e simili confrontandone l'audio.")}\nMIT`);

const searchInput = h('input', { type: 'text', spellcheck: false });
let filterTimer;
searchInput.addEventListener('input', () => {
  clearTimeout(filterTimer);
  filterTimer = setTimeout(() => act({ type: 'filter', text: searchInput.value }), 120);
});
searchInput.addEventListener('keydown', (e) => {
  if (e.key === 'Escape') {
    searchInput.value = '';
    searchInput.blur();
    act({ type: 'filter', text: '' });
  }
});
const searchBox = h('div', { class: 'search' }, icon('search'), searchInput);
const titleEl = h('div', { class: 'title one', 'data-tauri-drag-region': '' });
const subtitleEl = h('div', { class: 'sub second one', 'data-tauri-drag-region': '' });
const titleBox = h('div', { class: 'grow', 'data-tauri-drag-region': '' }, titleEl, subtitleEl);
const toolsEl = h('div', { class: 'row-flex' });
const trailEl = h('div', { class: 'row-flex' });
const leadEl = h('div', { class: 'row-flex' });
toolbarEl.append(leadEl, titleBox, toolsEl, searchBox, trailEl);

const inspectorButton = () => h('button', { class: 'tool', tip: L('Inspector (Ctrl+I)', 'Informazioni (Ctrl+I)'), onclick: () => settings({ inspector: !V.settings.inspector }) }, icon('inspector'));
const tool = (name, tip, on, run) => h('button', { class: `tool${on ? '' : ' off'}`, tip, onclick: run }, icon(name));

function drawToolbar() {
  leadEl.replaceChildren(...(V.settings.sidebar ? [] : [moreButton(), sideButton()]));
  titleEl.textContent = pageTitle();
  subtitleEl.textContent = pageSubtitle();
  appWindow.setTitle(pageTitle());
  const dup = isDuplicates(), n = marks.size;
  const under = (e) => e.currentTarget.getBoundingClientRect();
  const scan = V.running
    ? tool('stop', L('Stop and keep the results (Ctrl+.)', 'Interrompi e conserva i risultati (Ctrl+.)'), true, () => act({ type: 'stop' }))
    : tool('refresh', dup ? L('Find duplicates (Ctrl+R)', 'Trova i duplicati (Ctrl+R)') : L('Check the quality (Ctrl+Shift+R)', 'Controlla la qualità (Ctrl+Shift+R)'), V.folders.length > 0, startHere);
  toolsEl.replaceChildren(
    scan,
    h('button', { class: 'tool', tip: L('View and order', 'Vista e ordine'), onclick: (e) => { const r = under(e); menu(viewMenu(), r.left, r.bottom + 4); } },
      icon(dup && !V.settings.tableView ? 'list' : 'table'), icon('chevron', 'chev')),
    tool('wand', L('Mark the lower-quality copies', 'Segna le copie di qualità inferiore'), dup && V.groups.length > 0, openAutomark),
    h('div', { class: 'tool split' },
      h('span', { class: n ? '' : 'off', role: 'button', tip: n ? L(`Move ${Fmt.files(n)} to the Trash (Ctrl+⌫)`, `Sposta ${Fmt.files(n)} nel Cestino (Ctrl+⌫)`) : L('No songs marked', 'Nessun brano segnato'), onclick: trashMarked }, icon(n ? 'trashfill' : 'trash')),
      h('span', { role: 'button', tip: L('More actions for the marked songs', 'Altre azioni sui brani segnati'), onclick: (e) => { const r = under(e); menu(trashMenu(), r.left - 120, r.bottom + 4); } }, icon('chevron', 'chev'))));
  searchInput.placeholder = L('Search', 'Cerca');
  searchInput.setAttribute('aria-label', searchInput.placeholder);
  if (document.activeElement !== searchInput && searchInput.value !== V.filter) searchInput.value = V.filter;
  trailEl.replaceChildren(...(V.settings.inspector ? [] : [inspectorButton()]));
}

// ---------- content ----------
let contentKind = '';
function emptyState(name, title, text, button, pulse) {
  return h('div', { class: 'empty' }, icon(name, pulse ? 'pulse' : ''), h('h2', {}, title), h('p', {}, text), button);
}
const bigButton = (title, run, off) => h('button', { class: `btn primary large${off ? ' off' : ''}`, onclick: run }, title);
const nothing = () => emptyState('search', L(`No Results for “${V.filter}”`, `Nessun risultato per “${V.filter}”`), L('Try another term.', 'Prova con un altro termine.'));

function contentState() {
  if (!V.folders.length && !S.length) {
    return emptyState('notelist', L('No Folders', 'Nessuna cartella'), L('Add or drop here the folders to search for duplicates.', 'Aggiungi o trascina qui le cartelle in cui cercare i duplicati.'), bigButton(L('Add Folder…', 'Aggiungi cartella…'), pickFolders));
  }
  if (isDuplicates()) {
    if (V.groups.length) return V.settings.tableView ? 'table' : 'list';
    if (V.filter && V.hasDuplicates) return nothing();
    if (V.running) return emptyState('copies', L('Looking for duplicates', 'Ricerca dei duplicati'), L('Duplicates appear here during the analysis.', "I duplicati compaiono qui durante l'analisi."), null, true);
    if (V.hasDuplicates) {
      return emptyState('checkcircle', L('No Duplicates', 'Nessun duplicato'), L(`Songs analysed: ${Fmt.int(V.analysed)}. No pair reaches the current thresholds.`, `Brani analizzati: ${Fmt.int(V.analysed)}. Nessuna coppia raggiunge le soglie impostate.`), bigButton(L('Search Settings…', 'Impostazioni di ricerca…'), openSettings));
    }
    return emptyState('copies', L('Find Duplicates', 'Trova i duplicati'), L('Compares the audio of the songs in the added folders.', "Confronta l'audio dei brani nelle cartelle aggiunte."), bigButton(L('Find Duplicates', 'Trova duplicati'), () => start(true), !V.folders.length));
  }
  if (V.listed.length) return 'table';
  if (V.filter && V.analysed > 0) return nothing();
  if (V.running) return emptyState('wave', L('Analysing the songs', 'Analisi dei brani'), L('Songs appear here during the analysis.', "I brani compaiono qui durante l'analisi."), null, true);
  return emptyState('wave', L('Check the Quality', 'Controlla la qualità'), L('Detects low quality, distortion, clicks and files made from compressed sources.', 'Rileva bassa qualità, distorsione, click e file ricavati da sorgenti compresse.'), bigButton(L('Analyse', 'Analizza'), () => start(false), !V.folders.length));
}

function drawContent() {
  const state = contentState();
  const kind = typeof state === 'string' ? `${state}:${V.page}:${V.folder}` : '';
  // Same page: keep what the user is looking at where it is.
  const keep = kind && kind === contentKind && scroller ? { top: scroller.scrollTop, left: scroller.scrollLeft, anchor: scroller.anchorRow?.() } : null;
  contentKind = kind;
  const bars = [];
  if (V.page === 'folder') {
    const f = V.folders.find((f) => f.path === V.folder);
    if (f) {
      bars.push(h('div', { class: 'folder-bar row-flex callout' }, h('span', { class: 'second one grow', tip: f.path }, f.path), h('span', {}, L('Comparison Group', 'Gruppo di confronto')),
        popup([...Array(10).keys()].map((n) => [n, groupName(n)]), f.group, (group) => act({ type: 'folderGroup', path: f.path, group }), V.running)));
    }
  }
  if (state === 'list' && V.unsorted) {
    bars.push(h('div', { class: 'banner row-flex callout' }, h('span', { class: 'second grow' }, L('New results added at the end of the list.', "Nuovi risultati aggiunti in fondo all'elenco.")), h('button', { class: 'btn small', onclick: () => act({ type: 'resort' }) }, L('Sort Now', 'Riordina'))));
  }
  if (typeof state !== 'string') {
    scroller = null;
    drawRows = () => {};
    rowSpots = [];
    contentEl.replaceChildren(...bars, state);
    return;
  }
  const focused = document.activeElement === scroller;
  scroller = h('div', { class: 'scroll', tabIndex: 0 });
  contentEl.replaceChildren(...bars, scroller);
  if (state === 'list') buildList();
  else buildTable();
  if (keep) {
    scroller.scrollTop = keep.anchor ? scroller.topOf(keep.anchor.key) + keep.anchor.offset : keep.top;
    scroller.scrollLeft = keep.left;
  }
  if (focused || !keep) scroller.focus({ preventScroll: true });
  drawRows();
}

// Only the rows on screen are built: libraries have tens of thousands of songs.
function virtual(box, items, build) {
  const tops = new Float64Array(items.length + 1);
  items.forEach((it, i) => { tops[i + 1] = tops[i] + it.height; });
  const total = tops[items.length];
  box.style.height = `${total}px`;
  const at = (y) => {
    let lo = 0, hi = items.length - 1;
    while (lo < hi) { const mid = (lo + hi + 1) >> 1; if (tops[mid] <= y) lo = mid; else hi = mid - 1; }
    return Math.max(0, lo);
  };
  rowSpots = items.filter((i) => i.spot).map((i) => i.spot);
  const index = new Map(items.map((it, i) => [it.spot ? key(it.spot.ref, it.spot.song) : `h${i}`, i]));
  drawRows = () => {
    const from = at(scroller.scrollTop - 200), to = at(scroller.scrollTop + scroller.clientHeight + 200);
    const out = [];
    for (let i = from; i <= to && i < items.length; i++) {
      const el = build(items[i]);
      el.style.top = `${tops[i]}px`;
      out.push(el);
    }
    box.replaceChildren(...out);
  };
  scroller.topOf = (k) => (index.has(k) ? tops[index.get(k)] : scroller.scrollTop);
  scroller.anchorRow = () => {
    if (scroller.scrollTop <= 0) return null;
    const i = at(scroller.scrollTop);
    const it = items.slice(i).find((x) => x.spot);
    if (!it) return null;
    const k = key(it.spot.ref, it.spot.song);
    return { key: k, offset: scroller.scrollTop - tops[index.get(k)] };
  };
  scroller.reveal = (k) => {
    if (!index.has(k)) return;
    const i = index.get(k), head = scroller.querySelector('.thead') ? 28 : 0;
    if (tops[i] < scroller.scrollTop) scroller.scrollTop = tops[i];
    else if (tops[i + 1] + head > scroller.scrollTop + scroller.clientHeight) scroller.scrollTop = tops[i + 1] + head - scroller.clientHeight;
  };
  let waiting = false;
  scroller.addEventListener('scroll', () => {
    if (waiting) return;
    waiting = true;
    requestAnimationFrame(() => { waiting = false; drawRows(); });
  });
}

// ---------- covers ----------
function artwork(song, ref = -1, size = 40, playable = true) {
  const on = playing?.song === song;
  const over = playable && h('div', { class: 'over' }, icon(on && !playing.paused ? 'pause' : 'play'));
  const img = h('img', { src: `${T.core.convertFileSrc(String(song), 'cover')}?s=${V.scan}`, alt: '', draggable: false });
  img.addEventListener('error', () => img.remove());
  return h('div', {
    class: `art${playable ? ' play' : ''}${on && playable ? ' playing' : ''}`,
    style: `width:${size}px;height:${size}px;${size > 80 ? 'border-radius:10px' : ''}`,
    onmousedown: playable ? (e) => e.stopPropagation() : null,
    onclick: playable ? () => (on ? togglePlay() : play(song, ref)) : null,
  }, icon('note'), img, over);
}

function markButton(song) {
  const on = marks.has(song);
  return h('div', {
    class: `mark${on ? ' on' : ''}`, role: 'button', 'aria-pressed': String(on),
    tip: on ? L('Marked for the Trash. Click to keep it (⌫)', 'Segnato per il Cestino. Fai clic per tenerlo (⌫)') : L('Mark for the Trash (⌫)', 'Segna per il Cestino (⌫)'),
    onmousedown: (e) => e.stopPropagation(),
    ondblclick: (e) => e.stopPropagation(),
    onclick: (e) => { e.stopPropagation(); act({ type: 'mark', songs: [song], on: !on }); },
  }, icon(on ? 'trashon' : 'trashcircle'));
}

const facts = (s) => [s.format, `${s.bitrate} kbit/s${s.origin > 0 ? L(` (from ~${s.origin})`, ` (da ~${s.origin})`) : ''}`, Fmt.time(s.duration), Fmt.size(s.size)].join(' · ');

function variation(m, song) {
  if (m.repitched) return L('Another key', 'Altra tonalità');
  if (m.speed === 1) return null;
  const p = ((song === m.b ? m.speed : 1 / m.speed) - 1) * 100;
  return p > 0 ? L(`${Fmt.num(p)}% faster`, `${Fmt.num(p)}% più veloce`) : L(`${Fmt.num(-p)}% slower`, `${Fmt.num(-p)}% più lento`);
}

// ---------- duplicates as a list ----------
function songMenu() {
  const songs = chosenSongs(), one = oneSelected(), pairs = chosenPairs(), all = allMarked(songs);
  return [
    { title: L('Play', 'Riproduci'), off: !one, run: () => play(one.song, one.ref) },
    { title: SHOW_IN_FOLDER(), run: () => reveal(songs) },
    '-',
    { title: all ? L('Keep', 'Tieni') : L('Mark for the Trash', 'Segna per il Cestino'), run: () => act({ type: 'mark', songs, on: !all }) },
    ...(one && one.ref >= 0 && one.ref !== one.song ? [{ title: L('Use as Reference', 'Usa come riferimento'), run: useAsReference }] : []),
    ...(pairs.length ? [{ title: pairs.length === 1 ? L('Ignore This Pair', 'Ignora questa coppia') : L(`Ignore ${pairs.length} Pairs`, `Ignora ${pairs.length} coppie`), run: ignorePairs }] : []),
    '-',
    { title: L('Edit Tags…', 'Modifica tag…'), run: () => openTags(comparisonGroup()) },
    { title: L('Spectrogram…', 'Spettrogramma…'), run: () => openSpectrogram(comparisonGroup()) },
  ];
}

function rowEvents(spot, items) {
  return {
    onmousedown: (e) => {
      if (e.button === 0) clickRow(spot, e);
      else if (!selected.has(key(spot.ref, spot.song))) select([spot]);
      scroller.focus({ preventScroll: true });
      e.preventDefault();
    },
    oncontextmenu: (e) => menu(items(), e.clientX, e.clientY),
  };
}
// Rows are rebuilt on every click, so a double click is measured here.
let lastClick = { key: '', time: 0 };
function doubleClick(spot, e) {
  const k = key(spot.ref, spot.song), now = performance.now();
  if (e.button === 0 && lastClick.key === k && now - lastClick.time < 400) {
    lastClick.key = '';
    play(spot.song, spot.ref);
  } else lastClick = { key: k, time: now };
}

function groupHeader(g) {
  const s = S[g.ref], dups = g.items.filter((i) => i.duplicate).map((i) => i.song), chosen = dups.length > 0 && allMarked(dups);
  return h('div', {}, h('div', { class: 'group-head', style: 'left:0;right:0' },
    h('b', { class: 'one' }, s.title || s.name.replace(/\.[^.]*$/, '')),
    s.artist && h('span', { class: 'sub second one' }, s.artist),
    h('span', { class: 'grow' }),
    dups.length > 0 && h('button', {
      class: 'link sub', tip: L('Marks the files for the Trash without moving them', 'Segna i file per il Cestino, senza spostarli'),
      onclick: () => act({ type: 'mark', songs: dups, on: !chosen }),
    }, chosen ? L('Unmark', 'Togli il segno') : dups.length === 1 ? L('Mark Duplicate', 'Segna il duplicato') : L(`Mark ${dups.length} Duplicates`, `Segna ${dups.length} duplicati`))));
}

function note(item, s, r) {
  const d = Math.round(s.duration - r.duration), q = s.rating - r.rating;
  const v = variation(item.m, item.song);
  if (v) return v;
  if (!item.duplicate) return L('Similar', 'Simile');
  if (Math.abs(d) >= 2) return d < 0 ? L(`${-d} s shorter`, `${-d} s in meno`) : L(`${d} s longer`, `${d} s in più`);
  if (!s.error && !r.error && Math.abs(q) >= 0.3) return q < 0 ? L('Lower quality', 'Qualità inferiore') : L('Higher quality', 'Qualità superiore');
  return L('Same quality', 'Stessa qualità');
}

function songRow(ref, song, item, last) {
  const s = S[song], out = marks.has(song), spot = { ref, song };
  const events = rowEvents(spot, songMenu);
  const down = events.onmousedown;
  events.onmousedown = (e) => { doubleClick(spot, e); down(e); };
  return h('div', { class: `song-row${selected.has(key(ref, song)) ? ' sel' : ''}${last ? ' last' : ''}`, ...events },
    h('div', {},
      artwork(song, item ? ref : -1),
      h('div', { class: 'grow', tip: s.path }, h('div', { class: `name one${out ? ' out' : ''}` }, s.name), h('div', { class: 'callout second one' }, facts(s))),
      item
        ? h('div', { class: 'end' }, h('div', { class: 'medium' }, `${Math.round(item.score)}%`), h('div', { class: 'callout second' }, note(item, s, S[ref])))
        : h('span', { class: 'callout second', tip: L('Song the copies are compared with', 'Brano con cui vengono confrontate le copie') }, L('Reference', 'Riferimento')),
      markButton(song)));
}

function buildList() {
  const box = h('div', { class: 'vlist' });
  const items = [];
  for (const g of V.groups) {
    items.push({ height: 52, group: g });
    items.push({ height: 58, spot: { ref: g.ref, song: g.ref }, last: false });
    g.items.forEach((i, n) => items.push({ height: 58, spot: { ref: g.ref, song: i.song }, item: i, last: n === g.items.length - 1 }));
  }
  scroller.append(box);
  virtual(box, items, (it) => (it.group ? groupHeader(it.group) : songRow(it.spot.ref, it.spot.song, it.item, it.last)));
}

// ---------- table ----------
function tableColumns() {
  const hidden = new Set(V.settings.hiddenColumns);
  const all = [{ id: 'mark', title: '', width: 34 }];
  if (isDuplicates()) all.push(...SCORES.map(([id, title]) => ({ id, title, width: 96 })), { id: 'pairs', title: L('Pairs', 'Coppie'), width: 56, right: true });
  all.push(...columns());
  return all.filter((c) => !hidden.has(c.id)).map((c) => ({ ...c, width: widths[c.id] || c.width }));
}

function tableMenu(rows, row) {
  const sel = [...selected.values()], songs = chosenSongs(), all = allMarked(songs);
  const list = [
    { title: L('Play', 'Riproduci'), run: () => play(row.song, row.ref) },
    { title: SHOW_IN_FOLDER(), run: () => reveal(songs) },
    { title: L('Edit Tags…', 'Modifica tag…'), run: () => openTags(comparisonGroup()) },
    { title: L('Spectrogram…', 'Spettrogramma…'), run: () => openSpectrogram(comparisonGroup()) },
    '-',
    { title: all ? L('Keep', 'Tieni') : L('Mark for the Trash', 'Segna per il Cestino'), run: () => act({ type: 'toggle', songs }) },
    { title: L('Invert All Marks', 'Inverti tutti i segni'), run: () => act({ type: 'invert', songs: rows.map((r) => r.song) }) },
    { title: L('Unmark All', 'Togli tutti i segni'), run: () => act({ type: 'unmarkAll' }) },
  ];
  if (isDuplicates()) {
    const pairs = chosenPairs();
    if (sel.length === 1 && sel[0].ref !== sel[0].song) list.push('-', { title: L('Use as Reference', 'Usa come riferimento'), run: useAsReference });
    if (pairs.length) list.push('-', { title: pairs.length === 1 ? L('Ignore This Pair', 'Ignora questa coppia') : L(`Ignore ${pairs.length} Pairs`, `Ignora ${pairs.length} coppie`), run: ignorePairs });
  }
  return list;
}

function meter(value, scale, label) {
  return [h('div', { class: 'meter', style: label ? '' : 'visibility:hidden' }, h('i', { style: `width:${Math.max(0, Math.min(1, value / scale)) * 100}%` })), h('span', { class: 'num' }, label)];
}

function cell(c, row, rows) {
  const s = S[row.song], out = marks.has(row.song);
  const td = h('div', { class: `td${c.right ? ' right' : ''}${out && c.id !== 'notes' ? ' out' : ''}`, style: `width:${c.width}px` });
  if (c.id === 'mark') td.append(markButton(row.song));
  else if (SCORES.some((x) => x[0] === c.id)) {
    const x = row.match ? row.match[c.id] : -1;
    td.append(...meter(x, 100, x < 0 ? '' : `${Math.round(x)}%`));
  } else if (c.id === 'rating') td.append(...meter(s.rating, 10, s.error ? '' : Fmt.num(s.rating)));
  else if (c.id === 'spectrum') td.append(h('div', { class: 'spec' }, s.spectrum.map((v) => h('i', { style: `height:${(v / 255) * 100}%` }))));
  else {
    let text = c.id === 'pairs' ? `${V.pairCounts[row.song]}` : c.text(s);
    if (c.id === 'notes') {
      text = [row.match && variation(row.match, row.song), text].filter(Boolean).join(' · ');
      td.classList.add('orange');
    }
    if (c.id === 'name' && isDuplicates() && !row.match) td.classList.add('semi');
    td.dataset.tip = c.id === 'name' || c.id === 'folder' || c.id === 'notes' ? text : '';
    td.append(h('span', {}, text));
  }
  return td;
}

function header(cols) {
  return h('div', { class: 'thead', oncontextmenu: (e) => menu(optionalColumns().map(([id, title]) => ({ title, on: !V.settings.hiddenColumns.includes(id), run: () => toggleColumn(id) })), e.clientX, e.clientY) },
    cols.map((c) => {
      const grip = h('div', { class: 'grip' });
      grip.addEventListener('mousedown', (e) => {
        e.stopPropagation();
        const from = e.clientX, was = c.width;
        const move = (m) => { widths[c.id] = Math.max(26, was + m.clientX - from); drawContent(); };
        const up = () => { removeEventListener('mousemove', move); removeEventListener('mouseup', up); };
        addEventListener('mousemove', move);
        addEventListener('mouseup', up);
      });
      grip.addEventListener('click', (e) => e.stopPropagation());
      return h('div', {
        class: 'th', style: `width:${c.width}px`, tip: columnHelp()[c.id],
        onclick: c.id === 'mark' ? null : () => {
          const first = !(c.id === 'rating' || c.id === 'pairs' || SCORES.some((x) => x[0] === c.id));
          sort = { id: c.id, asc: sort?.id === c.id ? !sort.asc : first };
          drawContent();
        },
      }, h('span', {}, c.title), sort?.id === c.id && icon(sort.asc ? 'up' : 'chevron'), c.id !== 'mark' && grip);
    }));
}

function buildTable() {
  const cols = tableColumns(), rows = allRows();
  const width = cols.reduce((a, c) => a + c.width, 0);
  const body = h('div', { class: 'tbody' });
  scroller.append(h('div', { class: 'table', style: `width:${width}px` }, header(cols), body));
  virtual(body, rows.map((row) => ({ height: 24, spot: { ref: row.ref, song: row.song }, row })), ({ row, spot }) => {
    const events = rowEvents(spot, () => tableMenu(rows, row));
    const down = events.onmousedown;
    events.onmousedown = (e) => { doubleClick(spot, e); down(e); };
    // One shade per group, so that similar songs read as a block.
    return h('div', { class: `tr${row.group % 2 ? ' alt' : ''}${selected.has(key(row.ref, row.song)) ? ' sel' : ''}`, ...events }, cols.map((c) => cell(c, row, rows)));
  });
}

// ---------- inspector ----------
function details(s) {
  const t = (x) => x || '–';
  return [[L('Quality', 'Qualità'), s.error ? '–' : Fmt.num(s.rating)], [L('Format', 'Formato'), s.format], ['Bitrate', `${s.bitrate} kbit/s`], [L('Bandwidth', 'Banda reale'), `${Fmt.num(s.maxFreq / 1000)} kHz`],
    [L('Length', 'Durata'), Fmt.time(s.duration)], [L('Size', 'Dimensione'), Fmt.size(s.size)], [L('Modified', 'Modificato'), Fmt.date(s.mtime)], [L('Title', 'Titolo'), t(s.title)], [L('Artist', 'Artista'), t(s.artist)], ['Album', t(s.album)],
    [L('Folder', 'Cartella'), baseName(s.folder)]];
}
const links = (...list) => h('div', { class: 'card' }, list.map(([title, run, tip]) => h('button', { class: 'link', tip, onclick: run }, title)));
const line = (label, value, sub) => h('div', { class: 'line' }, h('div', {}, label, sub && h('div', { class: 'sub second' }, sub)), h('div', { class: 'value' }, value));

function pairInspector(spot, item) {
  const a = S[spot.ref], b = S[spot.song], m = item.m;
  const side = (i, s, role) => h('div', {}, artwork(i, i === spot.ref ? -1 : spot.ref, 112), h('span', { class: 'caption second' }, role), h('div', { class: 'callout medium clamp', tip: s.path }, s.name), markButton(i));
  const level = (title, method, v, tip) => h('div', { class: 'line', tip }, h('div', { class: 'grow' }, title, h('div', { class: 'sub second' }, method)),
    h('div', { class: 'meter', style: 'width:64px' }, h('i', { style: `width:${Math.max(0, v)}%` })), h('span', { class: 'second', style: 'width:40px;text-align:right' }, v < 0 ? '–' : `${Math.round(v)}%`));
  const source = (s) => (s.origin > 0 ? `~${s.origin} kbit/s` : s.transcode ? L('compressed', 'compresso') : '–');
  const left = [...details(a), [L('Made from', 'Ricavato da'), source(a)]], right = [...details(b), [L('Made from', 'Ricavato da'), source(b)]];
  const diff = left.map((d, i) => [d[0], d[1], right[i][1]]).filter((d) => d[1] !== d[2]);
  const v = variation(m, spot.song);
  return [
    h('div', { class: 'card' }, h('div', { class: 'pair' }, side(spot.ref, a, L('Reference', 'Riferimento')), side(spot.song, b, L('Copy', 'Copia')))),
    h('div', { class: 'section' }, L('Similarity', 'Similarità')),
    h('div', { class: 'card' },
      level(L('Recording', 'Registrazione'), 'Precise', m.precise, L('Same recording, even in another format', 'Stessa registrazione, anche in un altro formato')),
      level(L('Music', 'Musica'), 'Content', m.content, L('Similar music, including covers and live versions', 'Musica simile, comprese cover e versioni dal vivo')),
      level(L('Artist and title', 'Artista e titolo'), 'Tags', m.tags, L('Artist and title, or the file name', 'Artista e titolo, oppure il nome del file'))),
    v && h('div', { class: 'card' }, line(L('Different speed or key', 'Velocità o tonalità diversa'), h('span', { class: 'medium' }, v), L('Copy compared with the reference', 'Copia rispetto al riferimento'))),
    v && h('div', { class: 'note' }, L('Excluded from “Mark Duplicates”.', 'Esclusa da “Segna i duplicati”.')),
    h('div', { class: 'section' }, L('Differences', 'Differenze')),
    h('div', { class: 'card' }, diff.length
      ? h('div', { class: 'diff' }, diff.map((d) => [h('span', { class: 'second' }, d[0]), h('span', {}, d[1]), h('span', { class: 'medium' }, d[2])]))
      : h('div', { class: 'line second' }, L('None', 'Nessuna'))),
    links(
      [L('Use as Reference', 'Usa come riferimento'), () => act({ type: 'reference', song: spot.song, old: spot.ref })],
      [L('Ignore This Pair', 'Ignora questa coppia'), () => act({ type: 'ignore', pairs: [[spot.ref, spot.song]] }), L('Never list this pair again', 'Non mostrare più questa coppia')],
      [L('Compare Spectrograms…', 'Confronta gli spettrogrammi…'), () => openSpectrogram([spot.ref, spot.song])],
      [L('Edit Tags…', 'Modifica tag…'), () => openTags([spot.song, spot.ref])]),
  ];
}

function singleInspector(spot) {
  const i = spot.song, s = S[i];
  const skip = [L('Title', 'Titolo'), L('Artist', 'Artista')];
  return [
    h('div', { class: 'card' }, h('div', { class: 'pair' }, h('div', {}, artwork(i, -1, 180),
      h('div', { class: 'semi clamp', style: 'font-size:15px' }, s.title || s.name.replace(/\.[^.]*$/, '')),
      s.artist && h('div', { class: 'second clamp' }, s.artist)))),
    h('div', { class: 'card' },
      details(s).filter((d) => d[1] !== '–' && !skip.includes(d[0])).map((d) => line(d[0], d[1])),
      line(L('Sampling', 'Campionamento'), `${Fmt.int(s.sampleRate)} Hz${s.bits > 0 ? ` · ${s.bits} bit` : ''}`),
      s.clipping > 0 && line('Clipping', `${Fmt.num(s.clipping, 3)}%`),
      s.clicks > 0 && line('Click', `${s.clicks}`),
      s.transcode && h('div', { class: 'line orange' }, icon('warning'), h('span', {}, s.origin > 0 ? L(`Probably made from a file at about ${s.origin} kbit/s`, `Probabilmente ricavato da un file a circa ${s.origin} kbit/s`) : L('Probably made from a compressed file', 'Probabilmente creato da un file compresso'))),
      s.error && h('div', { class: 'line red' }, icon('octagon'), h('span', {}, s.error))),
    h('div', { class: 'section' }, L('Spectrum', 'Spettro')),
    h('div', { class: 'card' }, h('div', { style: 'padding:10px 0' }, h('div', { class: 'big-spec' }, s.spectrum.map((v) => h('i', { style: `height:${(48 * v) / 255}px` }))))),
    links(
      [SHOW_IN_FOLDER(), () => reveal([i])],
      [L('Spectrogram…', 'Spettrogramma…'), () => openSpectrogram([i])],
      [L('Edit Tags…', 'Modifica tag…'), () => openTags(comparisonGroup())]),
  ];
}

let inspectorFor = '';
function drawInspector() {
  const spots = [...selected.values()].filter((s) => s.song < S.length && s.ref < S.length);
  let body;
  if (spots.length > 1) {
    const songs = [...new Set(spots.map((s) => s.song))], all = allMarked(songs);
    body = emptyState('notelist', L(`${songs.length} songs selected`, `${songs.length} brani selezionati`), Fmt.size(songs.reduce((a, i) => a + S[i].size, 0)),
      h('button', { class: 'btn', onclick: () => act({ type: 'mark', songs, on: !all }) }, all ? L('Keep', 'Tieni') : L('Mark for the Trash', 'Segna per il Cestino')));
  } else if (spots.length === 1) {
    const s = spots[0];
    const item = s.ref === s.song ? null : V.groups.find((g) => g.ref === s.ref)?.items.find((i) => i.song === s.song);
    body = item ? pairInspector(s, item) : singleInspector(s);
  } else body = emptyState('note', L('No Selection', 'Nessuna selezione'), L('Select a song to see its details.', 'Seleziona un brano per vederne i dettagli.'));
  const now = spots.map((s) => key(s.ref, s.song)).join();
  const top = now === inspectorFor ? inspectorEl.querySelector('.body')?.scrollTop : 0;
  inspectorFor = now;
  const box = h('div', { class: 'body' }, body);
  inspectorEl.replaceChildren(h('div', { class: 'head', 'data-tauri-drag-region': '' }, inspectorButton()), box);
  box.scrollTop = top || 0;
}

// ---------- player ----------
const playerUi = { elapsed: h('span'), left: h('span'), bar: null, shown: '' };
function drawPlayer() {
  const p = playing;
  contentEl.classList.toggle('has-player', !!p);
  if (!p || p.song >= S.length) {
    playerUi.shown = '';
    playerEl.replaceChildren();
    return;
  }
  const shown = `${p.song}:${p.paused}:${JSON.stringify(p.compared)}:${V.songsVersion}:${IT}`;
  if (shown !== playerUi.shown) {
    playerUi.shown = shown;
    const s = S[p.song], c = p.compared;
    playerUi.bar = slider(0, 0, 1, (v) => act({ type: 'seek', fraction: v }), { mini: true, step: 0.001, name: L('Position in the song', 'Posizione nel brano') });
    const part = (copy, title) => h('span', { class: (p.song === c.song) === copy ? 'on' : '', onclick: () => (p.song === c.song) !== copy && act({ type: 'switch' }) }, title);
    playerEl.replaceChildren(h('div', { class: 'player' },
      h('button', { class: 'icon-btn', style: 'color:var(--text);width:28px;height:28px', tip: p.paused ? L('Play (space)', 'Riproduci (spazio)') : L('Pause (space)', 'Pausa (spazio)'), onclick: togglePlay }, icon(p.paused ? 'play' : 'pause')),
      artwork(p.song, -1, 36, false),
      h('div', { class: 'grow' }, h('div', { class: 'callout medium one' }, s.title || s.name.replace(/\.[^.]*$/, '')),
        h('div', { class: 'row-flex caption second' }, playerUi.elapsed, h('div', { class: 'grow', style: 'display:flex' }, playerUi.bar), playerUi.left)),
      c && h('div', { class: 'segmented', tip: L('Switch to the other song at the same moment, with matched volume (space)', "Passa all'altro brano nello stesso punto, a volume pareggiato (spazio)") }, part(false, L('Reference', 'Riferimento')), part(true, L('Copy', 'Copia'))),
      h('button', { class: 'icon-btn', tip: L('Close the player', 'Chiudi il lettore'), onclick: () => act({ type: 'stopPlaying' }) }, icon('close'))));
    playerUi.bar.style.width = '100%';
  }
  playerUi.elapsed.textContent = Fmt.time(p.time);
  playerUi.left.textContent = `−${Fmt.time(Math.max(0, p.duration - p.time))}`;
  if (!playerUi.bar.matches(':active')) {
    const f = p.duration > 0 ? p.time / p.duration : 0;
    playerUi.bar.value = f;
    playerUi.bar.style.setProperty('--v', `${f * 100}%`);
  }
}

// ---------- mark duplicates ----------
let automarkEl = null;
function openAutomark() {
  if (!isDuplicates() || !V.groups.length) return;
  automarkOpen = true;
  drawAutomark();
}
function closeAutomark() {
  automarkOpen = false;
  drawAutomark();
}
const priorityNames = () => [L('Folder order', 'Ordine cartelle'), L('Format order', 'Ordine formati'), L('Higher quality', 'Qualità più alta'), L('Higher bitrate', 'Bitrate più alto'), L('Longer', 'Più lungo'),
  L('Larger file', 'File più grande'), L('Older file', 'File più vecchio'), L('Newer file', 'File più recente'), L('Higher sample rate', 'Frequenza di campionamento più alta'), L('More complete tags', 'Tag più completi')];
const FORMATS = ['flac', 'm4a', 'wav', 'aiff', 'ape', 'wv', 'opus', 'ogg', 'mp3', 'wma', 'aac', 'tta', 'mpc'];

// A list whose order can be changed by dragging.
function orderList(title, list, name, empty, choices, add, change) {
  const box = h('div', { class: 'order-list' });
  let dragging = null;
  const fill = (items) => box.replaceChildren(...(items.length ? items.map((x, i) => {
    const row = h('div', { class: `order-item${x === dragging ? ' drag' : ''}` }, h('span', { class: 'second', style: 'width:18px;text-align:right' }, `${i + 1}`), h('span', { class: 'grow one' }, name(x)),
      h('button', { class: 'icon-btn', 'aria-label': `${L('Remove', 'Rimuovi')} ${name(x)}`, onmousedown: (e) => e.stopPropagation(), onclick: () => change(items.filter((y) => y !== x)) }, icon('close')));
    row.addEventListener('mousedown', (e) => {
      dragging = x;
      let current = items;
      const move = (m) => {
        const at = Math.max(0, Math.min(current.length - 1, Math.floor((m.clientY - box.getBoundingClientRect().top + box.scrollTop - 6) / 26)));
        if (current[at] === x) return;
        current = current.filter((y) => y !== x);
        current.splice(at, 0, x);
        fill(current);
      };
      const up = () => { removeEventListener('mousemove', move); removeEventListener('mouseup', up); dragging = null; change(current); };
      addEventListener('mousemove', move);
      addEventListener('mouseup', up);
      e.preventDefault();
    });
    return row;
  }) : [h('div', { class: 'order-empty' }, empty)]));
  fill(list);
  return h('div', {}, h('div', { class: 'row-flex' }, h('span', { class: 'grow' }, title),
    h('button', { class: 'btn small', 'aria-label': `${L('Add to', 'Aggiungi a')} ${title}`, onclick: (e) => { const r = e.currentTarget.getBoundingClientRect(); menu(choices.length ? choices.map(([v, t]) => ({ title: t, run: () => add(v) })) : [{ title: '–', off: true }], r.left, r.bottom + 3); } }, icon('plus', 'check-size'))), box);
}

function drawAutomark() {
  const scrolls = [...(automarkEl?.querySelectorAll('.order-list') || [])].map((e) => e.scrollTop);
  if (!automarkOpen) {
    automarkEl?.remove();
    automarkEl = null;
    return;
  }
  const s = V.settings, names = METHODS();
  const can = (s.autoUsePrecise && s.usePrecise) || (s.autoUseContent && s.useContent) || s.autoUseTags;
  const set = (on, value) => (o, v) => settings({ [on]: o, [value]: v });
  const sheet = h('div', { class: 'sheet automark' },
    h('div', { style: 'font-size:15px', class: 'semi' }, L('Mark Duplicates', 'Segna i duplicati')),
    h('div', { class: 'second' }, L('Marks the lower-quality copies and keeps the best one. Current marks are replaced.', 'Segna le copie di qualità inferiore e conserva la migliore. I segni attuali vengono sostituiti.')),
    h('div', { style: 'display:flex;flex-direction:column;gap:10px' },
      h('div', { class: 'semi' }, L('Required conditions', 'Condizioni richieste')),
      threshold(names.precise, '', s.autoUsePrecise, s.autoPrecise, set('autoUsePrecise', 'autoPrecise'), !s.usePrecise),
      threshold(names.content, '', s.autoUseContent, s.autoContent, set('autoUseContent', 'autoContent'), !s.useContent),
      threshold(names.tags, '', s.autoUseTags, s.autoTags, set('autoUseTags', 'autoTags'))),
    h('div', { class: 'semi' }, L('Criteria for the file to keep, in order of priority', 'Criteri per scegliere il file da tenere, in ordine di priorità')),
    h('div', { class: 'orders' },
      orderList(L('Criteria', 'Criteri'), s.autoPriorities, (i) => priorityNames()[i], '', priorityNames().map((n, i) => [i, n]).filter(([i]) => !s.autoPriorities.includes(i)),
        (i) => settings({ autoPriorities: [...s.autoPriorities, i] }), (l) => settings({ autoPriorities: l })),
      orderList(L('Preferred folders', 'Cartelle preferite'), s.autoFolders, baseName, L('No preference', 'Nessuna preferenza'), s.folders.filter((f) => !s.autoFolders.includes(f.path)).map((f) => [f.path, f.path]),
        // Without this criterion the list of folders would have no effect.
        (p) => settings({ autoFolders: [...s.autoFolders, p], autoPriorities: s.autoPriorities.includes(0) ? s.autoPriorities : [0, ...s.autoPriorities] }), (l) => settings({ autoFolders: l })),
      orderList(L('Preferred formats', 'Formati preferiti'), s.autoFormats, (f) => f.toUpperCase(), L('No preference', 'Nessuna preferenza'), FORMATS.filter((f) => !s.autoFormats.includes(f)).map((f) => [f, f.toUpperCase()]),
        (f) => settings({ autoFormats: [...s.autoFormats, f] }), (l) => settings({ autoFormats: l }))),
    h('div', { class: 'row-flex' }, h('span', { class: 'callout second grow' }, L('Drag to change the order.', "Trascina per cambiare l'ordine.")),
      h('button', { class: 'btn', onclick: closeAutomark }, L('Cancel', 'Annulla')),
      h('button', { class: `btn primary${can ? '' : ' off'}`, onclick: async () => { await act({ type: 'automark' }); closeAutomark(); } }, L('Mark', 'Segna'))));
  const shade = h('div', { class: 'shade' }, sheet);
  if (automarkEl) automarkEl.replaceWith(shade);
  else document.body.append(shade);
  automarkEl = shade;
  shade.querySelectorAll('.order-list').forEach((e, i) => { e.scrollTop = scrolls[i] || 0; });
}

// ---------- keys ----------
function step(by, extend) {
  if (!rowSpots.length) return;
  let i = rowSpots.findIndex((s) => key(s.ref, s.song) === cursor);
  if (i < 0 || !selected.has(cursor)) i = rowSpots.findIndex((s) => selected.has(key(s.ref, s.song)));
  const next = Math.max(0, Math.min(rowSpots.length - 1, i < 0 ? 0 : i + by));
  const spot = rowSpots[next];
  cursor = key(spot.ref, spot.song);
  if (!extend) anchor = cursor;
  select([spot], extend);
  scroller?.reveal(cursor);
  drawRows();
}

function keys(e) {
  const mod = e.ctrlKey || e.metaKey, k = e.key.toLowerCase();
  // The page must not behave like a web page.
  if (e.key === 'F5' || (mod && ['r', 'p', 'f', 'g', 'u', 's', 'j', 'o'].includes(k))) e.preventDefault();
  if (document.querySelector('.shade')) {
    if (e.key === 'Escape') closeAutomark();
    return;
  }
  if (e.key === 'Escape') { closeMenus(); return; }
  const typing = document.activeElement?.matches('input[type=text]');
  if (e.key === 'F11') return fullScreen();
  if (mod && e.altKey) {
    if (e.code === 'KeyR' && selected.size) reveal(chosenSongs());
    if (e.code === 'KeyS') settings({ sidebar: !V.settings.sidebar });
    return;
  }
  if (mod) {
    const run = {
      o: pickFolders,
      r: () => (V.running || !V.folders.length ? 0 : e.shiftKey ? start(V.hasDuplicates) : start(true)),
      '.': () => act({ type: 'stop' }),
      e: exportList,
      y: openHistory,
      ',': openSettings,
      f: () => searchInput.focus(),
      t: () => isDuplicates() && settings({ tableView: !V.settings.tableView }),
      i: () => settings({ inspector: !V.settings.inspector }),
      1: () => act({ type: 'page', page: 'duplicates' }),
      2: () => act({ type: 'page', page: 'analysis' }),
      p: () => (e.shiftKey ? act({ type: 'switch' }) : playing ? togglePlay() : act({ type: 'playSelection' })),
      d: () => (e.shiftKey ? openAutomark() : markSelection()),
      w: () => appWindow.close(),
      q: () => appWindow.close(),
      m: () => appWindow.minimize(),
      // While typing these belong to the text.
      z: () => !typing && act({ type: 'undo' }),
      a: () => !typing && select(rowSpots),
      backspace: () => !typing && trashMarked(),
    }[k];
    if (run) {
      if (!typing || !['z', 'a', 'backspace'].includes(k)) e.preventDefault();
      run();
    }
    return;
  }
  if (typing || e.altKey) return;
  // A button reached with Tab is pressed by these keys.
  if ((e.key === ' ' || e.key === 'Enter') && document.activeElement?.matches('button:focus-visible')) return;
  if (e.key === 'ArrowDown' || e.key === 'ArrowUp') {
    e.preventDefault();
    step(e.key === 'ArrowDown' ? 1 : -1, e.shiftKey);
  } else if (e.key === ' ') {
    e.preventDefault();
    if (selected.size || playing) act({ type: 'playSelection' });
  } else if (e.key === 'Backspace' || e.key === 'Delete') markSelection();
  else if (e.key === 'Enter') { const s = oneSelected() || selected.values().next().value; if (s) play(s.song, s.ref); }
  else if (k === 'r') useAsReference();
}

// ---------- start ----------
let pending = false, busy = false, mouseDown = false;
async function refresh() {
  // Rows never move under a click.
  if (busy || mouseDown) { pending = true; return; }
  busy = true;
  pending = false;
  try {
    await load();
    if (seenOrder !== V.settings.groupSort) { sort = null; seenOrder = V.settings.groupSort; }
    if (!V.running) progress = null;
    draw();
  } finally {
    busy = false;
    if (pending) refresh();
  }
}

async function startMain() {
  windowControls();
  document.getElementById('root').append(h('div', { class: 'shell' }, sidebarEl, mainEl, inspectorEl));
  addEventListener('mousedown', () => { mouseDown = true; }, true);
  addEventListener('mouseup', () => { mouseDown = false; if (pending) setTimeout(refresh, 30); }, true);
  addEventListener('keydown', keys);
  addEventListener('resize', () => drawRows());
  await T.event.listen('changed', () => refresh());
  await T.event.listen('progress', (e) => {
    progress = e.payload;
    if (!V?.running) return;
    drawProgress();
    if (!V.settings.sidebar) subtitleEl.textContent = pageSubtitle();
  });
  await T.event.listen('player', (e) => {
    const before = playing && `${playing.song}:${playing.paused}`;
    playing = e.payload;
    if (!V) return;
    drawPlayer();
    if (before !== (playing && `${playing.song}:${playing.paused}`)) { drawRows(); drawInspector(); }
  });
  await T.event.listen('scroll', async (e) => {
    await refresh();
    scroller?.reveal(key(e.payload.ref, e.payload.song));
    drawRows();
  });
  // Folders can be dropped anywhere.
  const over = h('div', { class: 'drop' });
  await T.webview.getCurrentWebview().onDragDropEvent((e) => {
    if (e.payload.type === 'enter' && !V?.running) document.body.append(over);
    if (e.payload.type === 'leave' || e.payload.type === 'drop') over.remove();
    if (e.payload.type === 'drop') act({ type: 'addFolders', paths: e.payload.paths });
  });
  await refresh();
}

if (WINDOW === 'main') startMain();
