// Helpers shared by every window: elements, icons, formats, menus, alerts. SPDX-License-Identifier: MIT
'use strict';
const T = window.__TAURI__;
const invoke = T.core.invoke;
const appWindow = T.window.getCurrentWindow();
let IT = window.TWINTUNE_IT ?? navigator.language.startsWith('it');
const L = (en, it) => (IT ? it : en);

// ---------- elements ----------
function h(tag, props, ...children) {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(props || {})) {
    if (v === undefined || v === null || v === false) continue;
    if (k === 'class') e.className = v;
    else if (k === 'style') e.style.cssText = v;
    else if (k === 'tip') e.dataset.tip = v;
    else if (k.startsWith('on')) e.addEventListener(k.slice(2), v);
    else if (k in e) e[k] = v;
    else e.setAttribute(k, v);
  }
  e.append(...children.flat(Infinity).filter((c) => c !== null && c !== undefined && c !== false));
  // A control with only an icon is read aloud with the words of its tooltip.
  if (props?.tip && !e.textContent && !e.hasAttribute('aria-label')) e.setAttribute('aria-label', props.tip);
  return e;
}

// Drawn after Lucide (ISC licence), in the manner of the macOS symbols.
const PATHS = {
  sidebar: '<rect x="3" y="4" width="18" height="16" rx="3"/><path d="M9 4v16"/>',
  inspector: '<rect x="3" y="4" width="18" height="16" rx="3"/><path d="M15 4v16"/>',
  copies: '<rect x="8" y="8" width="13" height="13" rx="3"/><path d="M4 16a2 2 0 0 1-1-2V5a2 2 0 0 1 2-2h9a2 2 0 0 1 2 1"/>',
  wave: '<path d="M2 12h1M6 7v10M10 3v18M14 8v8M18 5v14M22 11v2"/>',
  folder: '<path d="M3 7a2 2 0 0 1 2-2h4l2 3h8a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z"/>',
  warning: '<path d="M10.3 4 2.5 18a2 2 0 0 0 1.7 3h15.6a2 2 0 0 0 1.7-3L13.7 4a2 2 0 0 0-3.4 0zM12 9v5M12 17.5v.1"/>',
  plus: '<path d="M12 4v16M4 12h16"/>',
  minus: '<path d="M4 12h16"/>',
  zoom: '<path d="M7 17 17 7M9 7h8v8"/>',
  close: '<path d="M6 6l12 12M18 6 6 18"/>',
  xcircle: '<circle cx="12" cy="12" r="10" fill="currentColor" stroke="none"/><path d="m8.5 8.5 7 7m0-7-7 7" stroke="var(--side)"/>',
  refresh: '<path d="M20 12a8 8 0 1 1-2.5-5.8L20 8M20 3v5h-5"/>',
  stop: '<rect x="6" y="6" width="12" height="12" rx="2" fill="currentColor"/>',
  list: '<path d="M8 6h13M8 12h13M8 18h13M3.5 6h.1M3.5 12h.1M3.5 18h.1"/>',
  table: '<rect x="3" y="4" width="18" height="16" rx="2"/><path d="M3 10h18M3 15h18M10 4v16"/>',
  wand: '<path d="m4 20 11-11M14 6l4 4M19 2v4M17 4h4M7 3v3M5.500 4.500h3M20 14v3M18.500 15.500h3"/>',
  trash: '<path d="M4 7h16M9 7V4h6v3M6 7l1 13h10l1-13M10 11v5M14 11v5"/>',
  trashfill: '<path d="M4 7h16M9 7V4h6v3" /><path d="M6 7l1 13h10l1-13z" fill="currentColor"/>',
  trashcircle: '<circle cx="12" cy="12" r="10"/><path d="M7.500 8.500h9M10.500 8.500v-1.500h3v1.500M8.500 8.500l.600 8.500h5.800l.600-8.500M11 11v3.500M13 11v3.500" stroke-width="1.3"/>',
  trashon: '<circle cx="12" cy="12" r="11" fill="currentColor" stroke="none"/><path d="M7.500 8.500h9M10.500 8.500v-1.500h3v1.500M8.500 8.500l.600 8.500h5.800l.600-8.500M11 11v3.500M13 11v3.500" stroke="#fff" stroke-width="1.4"/>',
  chevron: '<path d="m6 9 6 6 6-6"/>',
  updown: '<path d="m8 9 4-4 4 4M8 15l4 4 4-4"/>',
  up: '<path d="m6 15 6-6 6 6"/>',
  check: '<path d="m5 13 4 4L19 7"/>',
  right: '<path d="m9 6 6 6-6 6"/>',
  search: '<circle cx="11" cy="11" r="7"/><path d="m20 20-4-4"/>',
  note: '<path d="M9 18V6l11-2v12"/><circle cx="6" cy="18" r="3"/><circle cx="17" cy="16" r="3"/>',
  notelist: '<path d="M3 6h9M3 12h7M3 18h7M16 18V6l5 2"/><circle cx="14" cy="18" r="2"/>',
  checkcircle: '<circle cx="12" cy="12" r="10"/><path d="m8 12 3 3 5-6"/>',
  history: '<path d="M3 12a9 9 0 1 0 3-6.7L3 8M3 3v5h5M12 8v5l3 2"/>',
  play: '<path d="M7 4.500v15l12-7.500z" fill="currentColor"/>',
  pause: '<path d="M8 5v14M16 5v14" stroke-width="4"/>',
  drive: '<path d="M4 13h16l-2.500-8H6.500zM4 13v5a1 1 0 0 0 1 1h14a1 1 0 0 0 1-1v-5M8 16h.1"/>',
  gears: '<circle cx="12" cy="12" r="3"/><path d="M12 2v3M12 19v3M2 12h3M19 12h3M5 5l2 2M17 17l2 2M19 5l-2 2M7 17l-2 2"/><circle cx="12" cy="12" r="7"/>',
  more: '<path d="M5 12h.1M12 12h.1M19 12h.1" stroke-width="3"/>',
  octagon: '<path d="M8 3h8l5 5v8l-5 5H8l-5-5V8zM9 9l6 6m0-6-6 6"/>',
};
function icon(name, cls) {
  const s = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
  s.setAttribute('viewBox', '0 0 24 24');
  s.setAttribute('fill', 'none');
  s.setAttribute('stroke', 'currentColor');
  s.setAttribute('stroke-width', '1.8');
  s.setAttribute('stroke-linecap', 'round');
  s.setAttribute('stroke-linejoin', 'round');
  s.setAttribute('aria-hidden', 'true');
  if (cls) s.setAttribute('class', cls);
  s.innerHTML = PATHS[name];
  return s;
}

// ---------- formats ----------
const locale = () => (IT ? 'it-IT' : 'en-US');
const Fmt = {
  time(s) {
    const t = Math.round(s), two = (n) => String(n).padStart(2, '0');
    return t >= 3600 ? `${Math.floor(t / 3600)}:${two(Math.floor(t / 60) % 60)}:${two(t % 60)}` : `${Math.floor(t / 60)}:${two(t % 60)}`;
  },
  num: (v, d = 1) => v.toLocaleString(locale(), { minimumFractionDigits: d, maximumFractionDigits: d, useGrouping: false }),
  int: (v) => v.toLocaleString(locale()),
  files: (n) => L(n === 1 ? '1 file' : `${n} files`, `${n} file`),
  size(b) {
    if (b < 1000) return `${b} byte`;
    const [v, unit, d] = b < 999500 ? [b / 1e3, 'KB', 0] : b < 999950000 ? [b / 1e6, 'MB', 1] : [b / 1e9, 'GB', 2];
    return `${v.toLocaleString(locale(), { maximumFractionDigits: d })} ${unit}`;
  },
  date: (t) => new Date(t * 1000).toLocaleString(locale(), { day: '2-digit', month: '2-digit', year: '2-digit', hour: '2-digit', minute: '2-digit' }),
};
const baseName = (p) => p.split(/[\\/]/).filter(Boolean).pop() || p;
const dirName = (p) => p.replace(/[\\/][^\\/]*$/, '');

// ---------- window buttons ----------
// Where and how each system has them; everything else is the same everywhere.
const WINDOWS = navigator.userAgent.includes('Windows');
document.documentElement.classList.add(WINDOWS ? 'windows' : 'linux');
const CAPTION = {
  minimize: '<path d="M0 5.5h10"/>',
  maximize: '<rect x=".5" y=".5" width="9" height="9" rx="1"/>',
  restore: '<path d="M2.5 2.5V1.500a1 1 0 0 1 1-1h5a1 1 0 0 1 1 1v5a1 1 0 0 1-1 1h-1"/><rect x=".5" y="2.5" width="7" height="7" rx="1"/>',
  close: '<path d="m.5.5 9 9m0-9-9 9"/>',
};
function captionIcon(name) {
  const s = document.createElementNS('http://www.w3.org/2000/svg', 'svg');
  s.setAttribute('viewBox', '0 0 10 10');
  s.setAttribute('fill', 'none');
  s.setAttribute('stroke', 'currentColor');
  s.innerHTML = CAPTION[name];
  return s;
}
const maximizeButtons = [];
function windowControls(minimizable = true, maximizable = true) {
  const b = (name, tip, run) => h('button', { class: `cap ${name}`, tip, 'aria-label': tip, onclick: run }, captionIcon(name));
  const max = maximizable && b('maximize', L('Maximize', 'Ingrandisci'), () => appWindow.toggleMaximize());
  if (max) maximizeButtons.push(max);
  document.body.append(h('div', { class: 'caps' },
    minimizable && b('minimize', L('Minimize', 'Riduci a icona'), () => appWindow.minimize()),
    max,
    b('close', L('Close', 'Chiudi'), () => appWindow.close())));
}
addEventListener('blur', () => document.body.classList.add('blurred'));
addEventListener('focus', () => document.body.classList.remove('blurred'));
appWindow.onResized(async () => {
  const max = await appWindow.isMaximized();
  maximizeButtons.forEach((b) => b.replaceChildren(captionIcon(max ? 'restore' : 'maximize')));
});

// ---------- menus ----------
let openMenus = [];
function closeMenus(from = 0) {
  openMenus.splice(from).forEach((m) => m.remove());
}
// Items: { title, run, on, icon, off, key, sub } or '-' or { section }.
function menu(items, x, y, level = 0) {
  closeMenus(level);
  const checks = items.some((i) => i.on !== undefined);
  const el = h('div', { class: 'menu', role: 'menu', oncontextmenu: (e) => e.preventDefault() });
  for (const i of items) {
    if (i === '-') el.append(h('hr'));
    else if (i.section) el.append(h('div', { class: 'section' }, i.section));
    else {
      const row = h('div', { class: i.off ? 'disabled' : 'item', role: 'menuitem', 'aria-disabled': String(!!i.off) },
        checks ? (i.on ? icon('check', 'check') : h('span', { style: 'width:12px' })) : h('span', { style: 'width:4px' }),
        i.icon && icon(i.icon), i.title,
        i.key && h('span', { class: 'key' }, i.key),
        i.sub && h('span', { class: 'key' }, icon('right', 'check')));
      row.addEventListener('mouseenter', () => {
        el.querySelectorAll('.open').forEach((o) => o.classList.remove('open'));
        closeMenus(level + 1);
        if (i.sub) {
          row.classList.add('open');
          const r = row.getBoundingClientRect();
          menu(i.sub, r.right - 2, r.top - 5, level + 1);
        }
      });
      row.addEventListener('click', () => {
        if (i.sub) return;
        closeMenus();
        i.run();
      });
      el.append(row);
    }
  }
  document.body.append(el);
  const r = el.getBoundingClientRect();
  el.style.left = `${Math.max(4, x + r.width > innerWidth - 4 ? (level ? openMenus[level - 1].getBoundingClientRect().left - r.width + 2 : innerWidth - r.width - 4) : x)}px`;
  el.style.top = `${Math.max(4, Math.min(y, innerHeight - r.height - 4))}px`;
  openMenus[level] = el;
}
addEventListener('mousedown', (e) => { if (!e.target.closest('.menu')) closeMenus(); }, true);
addEventListener('blur', () => closeMenus());
addEventListener('contextmenu', (e) => e.preventDefault());

// A pop-up button, instead of the one of the system.
function popup(options, value, choose, disabled) {
  const current = options.find((o) => o[0] === value) || options[0];
  return h('button', {
    class: `popup${disabled ? ' disabled' : ''}`,
    onclick: (e) => {
      const r = e.currentTarget.getBoundingClientRect();
      menu(options.map(([v, title]) => ({ title, on: v === value, run: () => choose(v) })), r.left, r.bottom + 3);
    },
  }, h('span', {}, current ? current[1] : ''), icon('updown'));
}

// ---------- alerts ----------
// Buttons are listed with the default first; returns the position of the one chosen.
function showAlert(title, text = '', buttons = ['OK'], danger = false) {
  return new Promise((done) => {
    closeMenus();
    const close = (n) => { removeEventListener('keydown', keys, true); shade.remove(); done(n); };
    const cancel = buttons.length > 1 ? 1 : 0;
    const keys = (e) => {
      e.stopPropagation();
      e.preventDefault();
      if (e.key === 'Escape') close(cancel);
      else if (e.key === 'Enter') close(danger ? cancel : 0);
    };
    const shade = h('div', { class: 'shade', style: 'z-index:60' },
      h('div', { class: 'sheet alert' },
        h('div', { class: 'semi' }, title),
        text && h('p', {}, text),
        h('div', { class: 'buttons' }, buttons.map((b, i) =>
          h('button', { class: `btn${i === 0 ? (danger ? ' danger' : ' primary') : ''}`, onclick: () => close(i) }, b)))));
    addEventListener('keydown', keys, true);
    document.body.append(shade);
  });
}

// ---------- tooltips ----------
let tipTimer, tipEl;
function hideTip() {
  clearTimeout(tipTimer);
  tipEl?.remove();
  tipEl = null;
}
addEventListener('mouseover', (e) => {
  const t = e.target.closest?.('[data-tip]');
  hideTip();
  if (!t?.dataset.tip) return;
  const { clientX: x, clientY: y } = e;
  tipTimer = setTimeout(() => {
    tipEl = h('div', { class: 'tip' }, t.dataset.tip);
    document.body.append(tipEl);
    const r = tipEl.getBoundingClientRect();
    tipEl.style.left = `${Math.max(4, Math.min(x, innerWidth - r.width - 4))}px`;
    tipEl.style.top = `${y + 20 + r.height > innerHeight ? y - r.height - 8 : y + 20}px`;
  }, 700);
});
addEventListener('mousedown', hideTip, true);
addEventListener('wheel', hideTip, true);

// ---------- controls ----------
const toggleSwitch = (on, change, name, disabled) =>
  h('span', {
    class: `switch${on ? ' on' : ''}${disabled ? ' disabled' : ''}`, role: 'switch', tabIndex: disabled ? -1 : 0,
    'aria-checked': String(!!on), 'aria-label': name, onclick: () => change(!on),
    onkeydown: (e) => {
      if (e.key !== ' ' && e.key !== 'Enter') return;
      e.preventDefault();
      e.stopPropagation();
      change(!on);
    },
  });

function slider(value, min, max, change, { mini, disabled, step = 1, name } = {}) {
  const paint = (e) => e.style.setProperty('--v', `${((e.value - min) / (max - min)) * 100}%`);
  const e = h('input', { type: 'range', min, max, step, class: mini ? 'mini' : '', disabled, 'aria-label': name });
  e.value = value;
  paint(e);
  e.addEventListener('input', () => { paint(e); change(+e.value, false); });
  e.addEventListener('change', () => change(+e.value, true));
  return e;
}

// A switch, a name and a percentage.
function threshold(name, help, on, value, set, disabled) {
  const pct = h('span', { class: `pct${on ? '' : ' second'}` }, `${Math.round(value)}%`);
  return h('div', { class: `threshold${disabled ? ' disabled' : ''}` },
    toggleSwitch(on, (v) => set(v, value), name, disabled),
    h('div', { class: 'grow' }, h('div', {}, name), help && h('div', { class: 'sub second' }, help)),
    slider(value, 1, 100, (v, done) => { pct.textContent = `${Math.round(v)}%`; if (done) set(on, v); }, { disabled: !on, name }),
    pct);
}

const METHODS = () => ({
  precise: L('Same recording (Precise)', 'Stessa registrazione (Precise)'),
  content: L('Similar music (Content)', 'Musica simile (Content)'),
  tags: L('Artist and title (Tags)', 'Artista e titolo (Tags)'),
});
