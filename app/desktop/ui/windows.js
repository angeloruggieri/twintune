// Settings, history, tag editor and spectrogram (Preferences, History, Windows). SPDX-License-Identifier: MIT
'use strict';
(() => {
  if (WINDOW === 'main') return;
  const query = new URLSearchParams(location.search);
  const songsAsked = (query.get('songs') || '').split(',').filter(Boolean).map(Number);
  if (WINDOW === 'settings') document.body.classList.add('settings-window');
  const titleEl = h('div', { class: 'win-title one' });
  const body = h('div', { class: 'win-body' });
  const setTitle = (t) => { titleEl.textContent = t; appWindow.setTitle(t); };
  windowControls(WINDOW !== 'settings', WINDOW !== 'settings');
  document.getElementById('root').append(h('div', { class: 'win' },
    h('div', { class: 'win-bar', 'data-tauri-drag-region': '' }, titleEl), body));
  addEventListener('keydown', (e) => {
    if ((e.ctrlKey && e.key.toLowerCase() === 'w') || (e.key === 'Escape' && !document.querySelector('.shade, .menu'))) appWindow.close();
    if (e.key === 'F5' || (e.ctrlKey && ['r', 'p', 'f'].includes(e.key.toLowerCase()))) e.preventDefault();
  });

  // ---------- settings ----------
  let tab = 'search', message = '';
  function settingsPage() {
    const s = V.settings;
    const set = (change) => act({ type: 'settings', settings: { ...s, ...change } });
    const names = METHODS();
    const tabs = [['search', 'search', L('Search', 'Ricerca')], ['cache', 'drive', 'Cache'], ['advanced', 'gears', L('Advanced', 'Avanzate')]];
    setTitle(tabs.find((t) => t[0] === tab)[2]);
    const note = (t) => h('div', { class: 'note' }, t);
    const row = (control) => h('div', { class: 'line' }, h('div', { class: 'grow' }, control));
    const line = (label, value, sub) => h('div', { class: 'line' }, h('div', { style: 'min-width:0' }, label, sub && h('div', { class: 'sub second', style: 'overflow-wrap:anywhere' }, sub)), h('div', { class: 'value row-flex' }, value));
    const button = (title, run) => h('button', { class: 'btn', onclick: run }, title);
    const confirm = async (title, text, yes) => (await showAlert(title, text, [yes, L('Cancel', 'Annulla')], true)) === 0;
    let pane;
    if (tab === 'search') {
      const method = (name, help, on, value) => row(threshold(name, help, s[on], s[value], (o, v) => set({ [on]: o, [value]: v })));
      pane = [
        h('div', { class: 'card' },
          method(names.precise, L('Regardless of format, bitrate and volume', 'Indipendente da formato, bitrate e volume'), 'usePrecise', 'precise'),
          method(names.content, L('Includes covers, live versions and remasters', 'Include cover, versioni dal vivo e rimasterizzazioni'), 'useContent', 'content'),
          method(names.tags, L('Uses the file name when tags are missing. The percentage is always shown', 'Usa il nome del file se mancano i tag. La percentuale è sempre visibile'), 'useTags', 'tags')),
        note(L('A pair is listed when it reaches at least one threshold. Lower thresholds give more results and more false positives.', 'Una coppia viene elencata se raggiunge almeno una soglia. Soglie più basse aumentano i risultati e i falsi positivi.')),
        h('div', { class: 'card' },
          row(h('div', { class: `threshold${s.usePrecise || s.useContent ? '' : ' disabled'}` }, toggleSwitch(s.useSpeed, (v) => set({ useSpeed: v }), L('Other speeds and keys', 'Altre velocità e tonalità')),
            h('div', { class: 'grow' }, h('div', {}, L('Other speeds and keys', 'Altre velocità e tonalità')), h('div', { class: 'sub second' }, L('Recognises the same recording at speeds up to ±10% or in another key', "Riconosce la stessa registrazione con velocità fino a ±10% o in un'altra tonalità"))))),
          method(L('Similar length only', 'Solo durata simile'), L('Maximum difference in length between two songs', 'Differenza di durata massima tra due brani'), 'useDuration', 'duration')),
        note(L('Changes apply from the next search.', 'Le modifiche si applicano dalla ricerca successiva.')),
      ];
    } else if (tab === 'cache') {
      pane = [
        h('div', { class: 'card' },
          line(L('Contents', 'Contenuto'), h('span', {}, V.cacheInfo || '…')),
          line(L('Missing files', 'File inesistenti'), [message && h('span', {}, message), button(L('Remove', 'Rimuovi'), async () => { const r = await invoke('act', { action: { type: 'pruneCache' } }); message = r?.message || ''; update(); })]),
          line(L('Analysed songs', 'Brani analizzati'), button(L('Clear…', 'Svuota…'), async () => {
            if (await confirm(L('Clear the cache?', 'Svuotare la cache?'), L('All songs will be analysed again at the next search. Ignored pairs are kept.', 'Alla prossima ricerca tutti i brani verranno rianalizzati. Le coppie ignorate vengono conservate.'), L('Clear', 'Svuota'))) act({ type: 'clearCache' });
          })),
          line(L('Ignored pairs', 'Coppie ignorate'), button(L('Forget…', 'Dimentica…'), async () => {
            if (await confirm(L('Forget all ignored pairs?', 'Dimenticare tutte le coppie ignorate?'), L('The pairs will be listed again from the next search.', 'Le coppie compariranno di nuovo dalla prossima ricerca.'), L('Forget', 'Dimentica'))) act({ type: 'forgetIgnored' });
          }))),
        note(L('Stores the results of the song analysis.', "Conserva i risultati dell'analisi dei brani.")),
        h('div', { class: 'card' }, line(L('Location', 'Posizione'), button(L('Show', 'Mostra'), () => T.opener.revealItemInDir(V.dataDir)), V.dataDir)),
      ];
    } else {
      pane = [h('div', { class: 'card' },
        line(L('Processor cores used', 'Core del processore usati'), popup([[0, L('All', 'Tutti')], ...[...Array(V.cores).keys()].map((i) => [i + 1, `${i + 1}`])], s.threads, (threads) => set({ threads }))),
        line(L('Original settings', 'Impostazioni iniziali'), button(L('Restore…', 'Ripristina…'), async () => {
          if (await confirm(L('Restore the default settings?', 'Ripristinare le impostazioni predefinite?'), L('Thresholds, columns and marking criteria will be reset. Folders are kept.', 'Verranno ripristinati soglie, colonne e criteri per segnare i duplicati. Le cartelle vengono conservate.'), L('Restore', 'Ripristina'))) act({ type: 'resetSettings' });
        })))];
    }
    body.replaceChildren(
      h('div', { class: 'tabs' }, tabs.map(([id, ic, title]) => h('div', { class: `tab${tab === id ? ' on' : ''}`, role: 'tab', 'aria-selected': String(tab === id), onclick: () => { tab = id; update(); } }, icon(ic), title))),
      h('div', { class: `pane${V.running ? ' disabled' : ''}` }, pane));
  }

  // ---------- history ----------
  async function historyPage() {
    setTitle(L('History', 'Cronologia'));
    const list = await invoke('history');
    if (!list.length) {
      body.replaceChildren(h('div', { class: 'empty', style: 'height:100%' }, icon('history'), h('h2', {}, L('No History', 'Cronologia vuota')), h('p', {}, L('Files moved to the Trash or to a folder appear here.', 'I file spostati nel Cestino o in una cartella compaiono qui.'))));
      return;
    }
    const batches = [...list.reduce((m, p) => m.set(p.batch, [...(m.get(p.batch) || []), p]), new Map()).values()].sort((a, b) => b[0].date - a[0].date);
    const restore = async (items) => { await act({ type: 'restore', ids: items.map((p) => p.id) }); };
    const scroll = h('div', { class: 'scroll', style: 'padding:0 20px 8px' }, batches.map((b) => [
      h('div', { class: 'row-flex', style: 'padding:12px 0 6px;border-bottom:1px solid var(--line)' },
        h('span', { class: 'semi one' }, b[0].trash ? L('Moved to the Trash', 'Spostati nel Cestino') : L('Moved to ', 'Spostati in ') + baseName(dirName(b[0].to))),
        h('span', { class: 'sub second one' }, `${Fmt.date(b[0].date)} · ${Fmt.files(b.length)} · ${Fmt.size(b.reduce((a, p) => a + p.size, 0))}`),
        h('span', { class: 'grow' }),
        h('button', { class: 'link sub', onclick: () => restore(b) }, b.length === 1 ? L('Restore', 'Ripristina') : L('Restore All', 'Ripristina tutti'))),
      // Very long operations show their first files only; "Restore All" covers the rest.
      b.slice(0, 300).map((p) => h('div', { class: 'row-flex', style: 'gap:12px;padding:6px 0;border-bottom:1px solid var(--line)' },
        h('div', { class: 'grow', tip: p.from }, h('div', { class: `one${p.lost ? ' second' : ''}` }, p.name), h('div', { class: 'callout second one' }, dirName(p.from))),
        p.lost ? h('span', { class: 'callout second' }, p.trash ? L('No longer in the Trash', 'Non è più nel Cestino') : L('Not found', 'Non trovato'))
          : h('button', { class: 'btn small', onclick: () => restore([p]) }, L('Restore', 'Ripristina')))),
    ]));
    const clear = async () => {
      if ((await showAlert(L('Clear the history?', 'Svuotare la cronologia?'), L('Twintune will no longer be able to restore the moved files.', 'I file spostati non potranno più essere ripristinati da Twintune.'), [L('Clear', 'Svuota'), L('Cancel', 'Annulla')], true)) === 0) act({ type: 'clearHistory' });
    };
    const top = body.querySelector('.scroll')?.scrollTop || 0;
    body.replaceChildren(h('div', { style: 'display:flex;flex-direction:column;height:100%' }, scroll,
      h('div', { class: 'row-flex', style: 'padding:12px;border-top:1px solid var(--line)' }, h('span', { class: 'callout second grow' }, L('Restoring returns files to their original folder.', 'Il ripristino riporta i file nella cartella originale.')), h('button', { class: 'btn', onclick: clear }, L('Clear History…', 'Svuota cronologia…')))));
    scroll.scrollTop = top;
  }

  // ---------- tags ----------
  const scan = Number(query.get('scan'));
  let target = 0, values = null, status = '', failed = false;
  const tagNames = () => [L('Artist', 'Artista'), L('Title', 'Titolo'), 'Album', L('Year', 'Anno'), L('Track', 'Traccia'), L('Genre', 'Genere'), L('Comment', 'Commento')];
  const tagsOf = (i) => { const s = S[songsAsked[i]]; return [s.artist, s.title, s.album, s.year, s.track, s.genre, s.comment]; };
  const changedValues = () => values.some((v, k) => v !== tagsOf(target)[k]);

  async function saveTags() {
    const r = await invoke('act', { action: { type: 'writeTags', song: songsAsked[target], scan, values } });
    failed = !!r?.error;
    status = r?.error || L('Saved.', 'Salvato.');
    await load();
    tagsPage();
    return !failed;
  }
  async function changeTarget(to) {
    if (to !== target && changedValues()) {
      const n = await showAlert(L('Save the changes?', 'Salvare le modifiche?'), S[songsAsked[target]].name, [L('Save', 'Salva'), L('Cancel', 'Annulla'), L('Discard', 'Non salvare')]);
      if (n === 1 || (n === 0 && !(await saveTags()))) return;
    }
    target = to;
    values = null;
    status = '';
    tagsPage();
  }
  function tagsPage() {
    setTitle(L('Edit tags', 'Modifica tag'));
    // The list is emptied when a new scan starts.
    if (scan !== V.scan || !songsAsked.every((i) => i < S.length)) {
      body.replaceChildren(h('div', { class: 'empty' }, h('p', {}, L('The list has changed. Close this window.', "L'elenco è cambiato. Chiudi questa finestra."))));
      return;
    }
    values ||= [...tagsOf(target)];
    const save = h('button', { class: 'btn primary', onclick: saveTags }, L('Save', 'Salva'));
    const check = () => save.classList.toggle('off', !changedValues());
    const fields = tagNames().map((name, k) => {
      const input = h('input', { type: 'text', 'aria-label': name, class: 'field', spellcheck: false, value: values[k], oninput: (e) => { values[k] = e.target.value; check(); }, onkeydown: (e) => { if (e.key === 'Enter' && changedValues()) saveTags(); } });
      return [h('span', {}, name), input];
    });
    const copy = (k, v) => { values[k] = v; tagsPage(); };
    const others = songsAsked.length > 1 && h('div', { class: 'tag-side' }, h('div', { class: 'callout second' }, L('Copy from the similar songs', 'Copia dai brani simili')),
      songsAsked.map((song, i) => i !== target && h('div', { style: 'width:100%' },
        h('div', { class: 'row-flex' }, h('span', { class: 'callout semi one', style: 'min-width:0' }, S[song].name), h('button', { class: 'btn small', onclick: () => { values = [...tagsOf(i)]; tagsPage(); } }, L('Copy all', 'Copia tutto'))),
        tagNames().map((name, k) => tagsOf(i)[k] && h('button', { class: 'link callout', onclick: () => copy(k, tagsOf(i)[k]) }, `${name}: ${tagsOf(i)[k]}`)))));
    body.replaceChildren(h('div', { class: 'tags' },
      h('div', { class: 'row-flex' }, h('span', {}, L('File to edit', 'File da modificare')), popup(songsAsked.map((song, i) => [i, S[song].name]), target, changeTarget)),
      h('div', { style: 'display:flex;gap:20px;flex:1;min-height:0' }, h('div', { class: 'tag-grid' }, fields), others),
      h('div', { class: 'row-flex' }, h('span', { class: `grow ${failed ? 'red' : 'second'}` }, status), save)));
    check();
  }

  // ---------- spectrogram ----------
  let fft = 4096, logarithmic = false;
  const shown = [0, 1];
  function spectrogramPane(n) {
    const i = songsAsked[shown[n]], s = S[i];
    const view = h('div', { class: 'view' }, h('span', {}, '…'));
    invoke('spectrogram', { song: i, fft, log: logarithmic }).then((data) => {
      const bytes = data instanceof ArrayBuffer ? data : new Uint8Array(data).buffer;
      const [w, high, rate] = new Uint32Array(bytes, 0, 3);
      const canvas = h('canvas', { width: w, height: high });
      canvas.getContext('2d').putImageData(new ImageData(new Uint8ClampedArray(bytes, 12), w, high), 0, 0);
      const top = rate / 2;
      const marks = (logarithmic ? [1000, 2000, 5000, 10000, 16000, 20000] : [5000, 10000, 15000, 20000]).filter((f) => f < top);
      const place = (f) => (logarithmic ? Math.log(f / 40) / Math.log(top / 40) : f / top);
      view.replaceChildren(canvas, ...marks.map((f) => h('span', { class: 'hz', style: `top:${(1 - place(f)) * 100}%` }, `${f / 1000}k`)));
    }).catch((e) => view.replaceChildren(h('span', {}, String(e))));
    return h('div', { style: 'flex:1;min-height:0;display:flex;flex-direction:column;gap:4px' },
      h('div', { class: 'row-flex' }, h('div', { class: 'grow' }, popup(songsAsked.map((song, k) => [k, S[song].name]), shown[n], (k) => { shown[n] = k; spectrogramPage(); })),
        h('span', { class: 'second' }, `${s.format} ${s.bitrate} kbit/s – max ${Fmt.num(s.maxFreq / 1000)} kHz – ${L('quality', 'qualità')} ${Fmt.num(s.rating)}`)),
      view);
  }
  function spectrogramPage() {
    setTitle(L('Spectrogram', 'Spettrogramma'));
    if (!songsAsked.every((i) => i < S.length)) return;
    body.replaceChildren(h('div', { class: 'spectro' },
      h('div', { class: 'row-flex' }, h('span', {}, L('Detail (FFT)', 'Dettaglio (FFT)')), popup([1024, 2048, 4096, 8192].map((v) => [v, `${v}`]), fft, (v) => { fft = v; spectrogramPage(); }),
        h('span', { style: 'width:10px' }), toggleSwitch(logarithmic, (v) => { logarithmic = v; spectrogramPage(); }, L('Logarithmic scale', 'Scala logaritmica')), h('span', {}, L('Logarithmic scale', 'Scala logaritmica'))),
      spectrogramPane(0), songsAsked.length > 1 && spectrogramPane(1)));
  }

  const pages = { settings: settingsPage, history: historyPage, tags: tagsPage, spectrogram: spectrogramPage };
  async function update() {
    await load();
    pages[WINDOW]();
  }
  T.event.listen('changed', () => {
    // A spectrogram does not change with the list.
    if (WINDOW !== 'spectrogram' && !(WINDOW === 'tags' && document.activeElement?.matches('input'))) update();
  });
  update();
})();
