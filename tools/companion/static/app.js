// Situation Library companion app (build plan Phase 7). Talks to server.py; scripts are Eddienput files (eddie.js).
'use strict';

const $ = (sel, root = document) => root.querySelector(sel);
const el = (tag, props = {}, ...kids) => {
  const n = Object.assign(document.createElement(tag), props);
  for (const k of kids) n.append(k);
  return n;
};

const EMPTY = document.getElementById('empty').cloneNode(true);

const state = {
  lib: { situations: [], decks: [], library: '' },
  tab: 'situations',
  selected: null,      // situation path or deck file
  detail: null,
};

// ---------------------------------------------------------------- server

async function api(path, { method = 'GET', body, raw } = {}) {
  const opts = { method, headers: {} };
  if (method === 'POST') opts.headers['X-Situation-Library'] = '1';
  if (raw) opts.body = raw;
  else if (body !== undefined) { opts.body = JSON.stringify(body); opts.headers['Content-Type'] = 'application/json'; }
  const res = await fetch(path, opts);
  const data = await res.json().catch(() => ({ error: `server returned ${res.status}` }));
  if (!res.ok || data.error) throw new Error(data.error || `server returned ${res.status}`);
  return data;
}

let toastTimer;
function toast(text, bad = false) {
  const t = $('#toast');
  t.textContent = text;
  t.classList.toggle('bad', bad);
  t.classList.add('show');
  clearTimeout(toastTimer);
  toastTimer = setTimeout(() => t.classList.remove('show'), bad ? 6000 : 2500);
}

const seconds = (frames) => `${(frames / 60).toFixed(1)} s`;
const when = (iso) => (iso ? iso.replace('T', ' ').slice(0, 16) : '');

// ---------------------------------------------------------------- library list

async function loadLibrary(select) {
  try {
    state.lib = await api('/api/library');
  } catch (e) {
    toast(`Couldn't read the library: ${e.message}`, true);
    return;
  }
  $('#library-path').textContent = state.lib.exists
    ? `Library: ${state.lib.library}  (app ${state.lib.version})`
    : `Library folder not found: ${state.lib.library}. Start the game with the mod once, or run server.py --library <path>.`;
  fillFilters();
  if (select !== undefined) state.selected = select;
  renderSide();
  if (state.selected) open(state.selected);
}

// situations are neutral (P1 / P2 as recorded): the two filters match either character, in either order
function fillFilters() {
  for (const [id, label] of [['#filter-you', 'Character: any'], ['#filter-opp', 'With: any']]) {
    const sel = $(id);
    const keep = sel.value;
    const names = [...new Set(state.lib.situations.flatMap((s) => [s.p1, s.p2]))].sort();
    sel.replaceChildren(el('option', { value: '', textContent: label }), ...names.map((n) => el('option', { value: n, textContent: n })));
    sel.value = names.includes(keep) ? keep : '';
  }
}

function matches(s) {
  const a = $('#filter-you').value, b = $('#filter-opp').value;
  const pair = [s.p1, s.p2];
  if (a && !pair.includes(a)) return false;
  if (b && !(a === b ? s.p1 === a && s.p2 === b : pair.includes(b))) return false;
  const q = $('#search').value.trim().toLowerCase();
  if (!q) return true;
  return [s.name, s.notes, (s.tags || []).join(' '), s.p1, s.p2].join(' ').toLowerCase().includes(q);
}

function renderSide() {
  const list = $('#side-list');
  list.replaceChildren();
  $('#tab-situations').setAttribute('aria-selected', state.tab === 'situations');
  $('#tab-decks').setAttribute('aria-selected', state.tab === 'decks');

  if (state.tab === 'decks') {
    list.append(el('div', { className: 'side-actions' }, el('button', { className: 'button', textContent: 'New deck', onclick: newDeck })));
    if (!state.lib.decks.length) list.append(el('p', { className: 'side-empty', textContent: 'No decks yet. A deck is an ordered set of situations you drill together.' }));
    for (const d of state.lib.decks) {
      const b = el('button', { className: 'row', onclick: () => open(d.file) },
        el('span', { className: 'row-name', textContent: d.name }),
        el('span', { className: 'row-meta', textContent: `${d.situations.length} situation${d.situations.length === 1 ? '' : 's'}` }));
      if (state.selected === d.file) b.setAttribute('aria-current', 'true');
      list.append(b);
    }
    return;
  }

  // grouped by matchup whichever character was P1, newest first within a group
  const shown = state.lib.situations.filter(matches)
    .sort((x, y) => x.matchup.localeCompare(y.matchup) || y.folder.localeCompare(x.folder));
  if (!state.lib.situations.length) {
    list.append(el('p', { className: 'side-empty', textContent: 'No situations yet. In a replay or training mode, press T where a situation starts and T again to save it.' }));
    return;
  }
  if (!shown.length) list.append(el('p', { className: 'side-empty', textContent: 'Nothing matches the search.' }));
  let group = '';
  for (const s of shown) {
    const g = s.matchup;
    if (g !== group) { list.append(el('div', { className: 'group', textContent: g })); group = g; }
    const meta = el('span', { className: 'row-meta' });
    if (s.old && [2, 3].includes(s.schema)) meta.append(el('span', { className: 'badge', textContent: 'Old format' }));
    else if (s.error) meta.append(el('span', { className: 'badge bad', textContent: "Won't load" }));
    else meta.append(el('span', { textContent: `${seconds(s.lead_in)} watch, ${seconds(s.length)} play` }));
    if (s.mixups) meta.append(el('span', { textContent: 'Mixup' }));
    if (s.reps && s.reps.count) meta.append(el('span', { textContent: `${s.reps.count} reps` }));
    if (s.reps && s.reps.drifts) meta.append(el('span', { className: 'badge', textContent: `${s.reps.drifts} drifted` }));
    for (const t of s.tags || []) meta.append(el('span', { textContent: `#${t}` }));
    const b = el('button', { className: 'row', onclick: () => open(s.path) }, el('span', { className: 'row-name', textContent: s.name }), meta);
    if (state.selected === s.path) b.setAttribute('aria-current', 'true');
    list.append(b);
  }
}

function open(key) {
  state.selected = key;
  renderSide();
  if (key && key.endsWith('.json') && !key.includes('/')) openDeck(key);
  else if (key) openSituation(key);
}

// ---------------------------------------------------------------- situation detail

const SIDE_KEYS = ['p1', 'p2'];

async function openSituation(path) {
  let d;
  try {
    d = await api(`/api/situation?path=${encodeURIComponent(path)}`);
  } catch (e) {
    toast(e.message, true);
    return;
  }
  if (state.selected !== path) return;
  state.detail = d;
  const node = $('#tpl-situation').content.firstElementChild.cloneNode(true);
  $('#main').replaceChildren(node);
  const s = d.summary, j = d.json;

  // title and facts
  const name = $('.name', node);
  name.value = s.name;
  $('[data-export]', node).href = `/api/export?path=${encodeURIComponent(path)}`;
  $('[data-export]', node).download = `${s.folder}.zip`;
  $('[data-delete]', node).onclick = async () => {
    if (!confirm(`Delete "${s.name}"? It's moved to the library's _deleted folder, so you can get it back from there.`)) return;
    try {
      await api('/api/situation/delete', { method: 'POST', body: { path } });
      toast('Deleted');
      state.selected = null;
      $('#main').replaceChildren(EMPTY.cloneNode(true));
      loadLibrary();
    } catch (e) { toast(e.message, true); }
  };
  const facts = $('[data-facts]', node);
  const src = s.source || {};
  facts.append(
    el('span', { textContent: `P1 ${s.p1}, P2 ${s.p2}: practise as either` }),
    el('span', { textContent: `Watch ${seconds(s.lead_in)}, then play ${seconds(s.length)}` }),
    el('span', { textContent: `Saved ${when(s.created)}${src.kind ? ` from ${src.kind === 'replay' ? 'a replay' : 'training'}, round ${src.round}` : ''}` }),
    el('span', { textContent: s.reps.count ? `Played ${s.reps.count} times${s.reps.drifts ? `, ${s.reps.drifts} drifted` : ''}` : 'Not played yet' }),
  );
  const warn = $('[data-warn]', node);
  const warnings = [];
  if (s.error) warnings.push(s.error);
  if (warnings.length) { warn.hidden = false; warn.textContent = warnings.join(' '); }

  // details form
  const notes = $('[data-notes]', node), tags = $('[data-tags]', node);
  notes.value = s.notes || '';
  tags.value = (s.tags || []).join(', ');
  const deckBox = $('[data-deck-checks]', node);
  const inDeck = {};
  if (!state.lib.decks.length) deckBox.append(el('span', { textContent: 'No decks yet (Decks tab).' }));
  for (const deck of state.lib.decks) {
    const cb = el('input', { type: 'checkbox', checked: deck.situations.includes(path) });
    inDeck[deck.file] = cb;
    deckBox.append(el('label', {}, cb, deck.name));
  }
  const saveMeta = $('[data-save-meta]', node), metaState = $('[data-meta-state]', node);
  const dirtyMeta = () => { saveMeta.disabled = false; metaState.textContent = 'Unsaved changes'; };
  for (const input of [name, notes, tags, ...Object.values(inDeck)]) input.addEventListener('input', dirtyMeta);
  saveMeta.onclick = async () => {
    try {
      await api('/api/situation/meta', {
        method: 'POST',
        body: { path, name: name.value, notes: notes.value, tags: tags.value.split(',').map((t) => t.trim()).filter(Boolean) },
      });
      for (const deck of state.lib.decks) {
        const want = inDeck[deck.file].checked, has = deck.situations.includes(path);
        if (want === has) continue;
        const situations = want ? [...deck.situations, path] : deck.situations.filter((p) => p !== path);
        await api('/api/deck', { method: 'POST', body: { file: deck.file, name: deck.name, situations } });
      }
      saveMeta.disabled = true;
      metaState.textContent = 'Saved. The L panel in game shows the new name.';
      loadLibrary();
    } catch (e) { toast(e.message, true); }
  };

  // old-format situations: nothing to edit until the mod converts them
  if (s.old) {
    $('.scripts', node).hidden = true;
    $('[data-grading]', node).hidden = true;
  } else {
    const timeline = setupScripts(node, d, path);
    setupGrading(node, d, path, timeline); // grading.js
  }

  // reps: click one to see its conditions and events
  const tbody = $('[data-reps] tbody', node);
  const reps = [...d.reps].reverse().slice(0, 12);
  if (!reps.length) tbody.append(el('tr', {}, el('td', { colSpan: 7, textContent: 'No reps yet. Load it in training with L.' })));
  for (const r of reps) {
    const result = r.result === 'pass' ? 'PASS' : r.result === 'fail' ? 'FAIL' : '';
    const row = el('tr', { className: r.events || r.conditions ? 'clickable' : '' },
      el('td', { textContent: when(r.time) }),
      el('td', { textContent: s[r.as || 'p1'] || '' }),
      el('td', { textContent: seconds(r.frames || 0) }),
      el('td', { textContent: { auto: 'Auto reset', reset: 'F9', closed: 'Closed', switched: 'Switched' }[r.end] || r.end }),
      el('td', { textContent: result, className: r.result ? `result ${r.result}` : '' }),
      el('td', { textContent: r.drift_frame == null ? '' : `Frame ${r.drift_frame}` }),
      el('td', { textContent: (r.mixups || []).join(', ') }));
    tbody.append(row);
    if (row.className) row.onclick = () => toggleRepDetail(row, r, d);
  }
}

// ---------------------------------------------------------------- scripts: text + timeline

const ROWS = [
  { key: 'dir', label: 'Direction' },
  { key: 'P', bit: 0x10, color: '--p' }, { key: 'K', bit: 0x20, color: '--k' }, { key: 'S', bit: 0x40, color: '--s' },
  { key: 'H', bit: 0x80, color: '--h' }, { key: 'D', bit: 0x100, color: '--d' },
  { key: 'Dash', bit: 0x400, color: '--dir' }, { key: 'RC', bit: 0x800, color: '--dir' },
];
const CELL = 15, LABEL = 84, RULER = 20, STATE_ROW = 20, DIR_ROW = 22, BTN_ROW = 15;

function setupScripts(node, d, path) {
  const s = d.summary;
  const rec = d.json.as_recorded ? { p1: eddie.parseRle(d.json.as_recorded.p1 || []), p2: eddie.parseRle(d.json.as_recorded.p2 || []) } : null;
  const thenSel = $('[data-then]', node), thenLabel = $('[data-then-label]', node);
  const tabs = $('[data-script-tabs]', node);
  const text = $('[data-text]', node), parseOut = $('[data-parse]', node);
  const save = $('[data-save-script]', node), revert = $('[data-revert]', node);
  const canvas = $('[data-timeline]', node), hint = $('[data-hint]', node);
  const tools = $('[data-tools]', node);

  const ed = { key: null, saved: '', frames: [], editable: false, sel: null, anchor: null, undo: [] };

  // what to compare with and label for each character's script: its recorded inputs and states (input frame i plays
  // on rep frame i + 1), and the takeover
  function info(key) {
    return { rec: rec && rec[key], state: (i) => d.context[i + 1] && d.context[i + 1][key], takeover: s.lead_in, span: s.lead_in + s.length };
  }

  function select(key) {
    if (ed.key && text.value !== ed.saved && !confirm('Discard the unsaved changes to this script?')) return;
    ed.key = key;
    for (const b of tabs.children) b.setAttribute('aria-selected', b.dataset.key === key);
    thenLabel.textContent = `${s[key]} as the CPU, after this script`;
    thenSel.value = s.scripts[key].then || 'idle';
    ed.saved = d.scripts[key] || '';
    text.value = ed.saved;
    text.readOnly = !(key in d.scripts);
    ed.undo = [];
    ed.sel = null;
    fromText();
    dirty();
  }

  function fromText() {
    try {
      const script = eddie.parse(text.value);
      const frames = eddie.playFirst(script);
      frames.pop(); // the release frame Eddienput adds at the end; the writer puts it back
      ed.frames = frames;
      ed.editable = !eddie.hasMixOrLoop(text.value);
      const mixups = script.parts.filter((p) => p.length > 1).length;
      parseOut.className = 'parse';
      parseOut.textContent = `${frames.length} frames` + (mixups ? `, ${mixups} mixup${mixups > 1 ? 's' : ''} (the timeline shows each mixup's first option)` : '');
    } catch (e) {
      parseOut.className = 'parse bad';
      parseOut.textContent = e.message;
      ed.editable = false;
    }
    hint.textContent = !(ed.key in d.scripts)
      ? 'No script file for this situation.'
      : ed.editable
        ? 'Drag to select frames, then type 1-9 for a direction (5 = neutral), P K S H D for a button, Shift+D for Dash, R for RC, Delete to clear.'
        : 'This script has loops or mixups, or doesn\'t parse: edit it as text.';
    for (const b of tools.querySelectorAll('button')) b.disabled = !ed.editable;
    draw();
  }

  function dirty() {
    const changed = text.value !== ed.saved;
    save.disabled = !changed || parseOut.classList.contains('bad');
    revert.disabled = !changed;
  }

  function edit(change) {
    if (!ed.editable) return;
    ed.undo.push(ed.frames.slice());
    if (ed.undo.length > 200) ed.undo.shift();
    change(ed.frames);
    text.value = eddie.write(ed.frames, eddie.headerComments(text.value));
    fromText();
    dirty();
  }

  // ---- drawing
  function css(name) { return getComputedStyle(document.documentElement).getPropertyValue(name).trim(); }
  function draw() {
    const inf = info(ed.key);
    const n = Math.max(ed.frames.length, inf.span) + 12;
    const height = RULER + STATE_ROW + DIR_ROW + (ROWS.length - 1) * BTN_ROW + 6;
    const width = LABEL + n * CELL;
    const dpr = window.devicePixelRatio || 1;
    canvas.width = width * dpr; canvas.height = height * dpr;
    canvas.style.width = `${width}px`; canvas.style.height = `${height}px`;
    const g = canvas.getContext('2d');
    g.scale(dpr, dpr);
    const C = { panel: css('--panel'), line: css('--line'), text: css('--text'), muted: css('--muted'), raised: css('--raised'), error: css('--error') };
    g.fillStyle = C.panel; g.fillRect(0, 0, width, height);
    const x0 = LABEL;
    const xOf = (i) => x0 + i * CELL;

    // beyond the script: what "then" does when this character is the CPU
    if (ed.frames.length < n) { g.fillStyle = 'rgba(255,255,255,0.025)'; g.fillRect(xOf(ed.frames.length), RULER, (n - ed.frames.length) * CELL, height - RULER); }

    // ruler: every 10 frames (numbers under the takeover label are left out)
    g.font = `600 12px ${css('--display')}`;
    g.textBaseline = 'middle';
    const labelFrom = inf.takeover >= 0 ? xOf(inf.takeover) - 24 : Infinity, labelTo = labelFrom + 24 + 96;
    for (let i = 0; i < n; ++i) {
      if (i % 10 === 0) {
        g.fillStyle = C.line; g.fillRect(xOf(i), 0, 1, height);
        if (xOf(i) < labelFrom || xOf(i) > labelTo) { g.fillStyle = C.muted; g.fillText(String(i), xOf(i) + 3, RULER / 2); }
      }
    }

    // selection
    if (ed.sel) {
      g.fillStyle = 'rgba(77,140,240,0.22)';
      g.fillRect(xOf(ed.sel[0]), RULER, (ed.sel[1] - ed.sel[0] + 1) * CELL, height - RULER);
    }

    // labels
    g.font = `500 13px ${css('--body')}`;
    g.fillStyle = C.muted;
    let y = RULER;
    g.fillText('State', 8, y + STATE_ROW / 2);
    y += STATE_ROW;
    const dirY = y;
    g.fillText('Direction', 8, y + DIR_ROW / 2);
    y += DIR_ROW;
    const btnY = y;
    ROWS.slice(1).forEach((r, k) => { g.fillStyle = r.color === '--dir' ? C.muted : css(r.color); g.fillText(r.key, 8, btnY + k * BTN_ROW + BTN_ROW / 2); });

    // recorded state names where they change
    g.font = `500 11px ${css('--body')}`;
    let last = null, segStart = 0, shade = false;
    const flush = (end) => {
      if (last == null) return;
      g.fillStyle = shade ? 'rgba(255,255,255,0.05)' : 'rgba(255,255,255,0.02)';
      g.fillRect(xOf(segStart), RULER + 2, (end - segStart) * CELL - 1, STATE_ROW - 4);
      g.save(); g.beginPath(); g.rect(xOf(segStart), RULER, (end - segStart) * CELL - 2, STATE_ROW); g.clip();
      g.fillStyle = C.muted; g.fillText(last.replace(/^CmnAct/, ''), xOf(segStart) + 3, RULER + STATE_ROW / 2);
      g.restore();
      shade = !shade;
    };
    for (let i = 0; i < n; ++i) {
      const st = inf.state(i) || null;
      if (st !== last) { flush(i); last = st; segStart = i; }
    }
    flush(n);

    // inputs, with the recording as outlines where it differs
    g.font = `700 14px ${css('--display')}`;
    g.textAlign = 'center';
    for (let i = 0; i < n; ++i) {
      const f = i < ed.frames.length ? ed.frames[i] : null;
      const r = inf.rec && i < inf.rec.length ? inf.rec[i] : null;
      const x = xOf(i);
      if (f !== null) {
        const pad = eddie.padOf(f);
        if (pad !== 5) {
          g.fillStyle = C.raised; g.fillRect(x + 1, dirY + 2, CELL - 2, DIR_ROW - 4);
          g.fillStyle = C.text; g.fillText(pad < 0 ? '?' : String(pad), x + CELL / 2, dirY + DIR_ROW / 2 + 1);
        }
        if (r !== null && (r & 0xf) !== (f & 0xf)) { g.fillStyle = C.error; g.fillRect(x + 2, dirY + DIR_ROW - 3, CELL - 4, 2); }
      }
      ROWS.slice(1).forEach((row, k) => {
        const yy = btnY + k * BTN_ROW;
        const color = css(row.color);
        if (f !== null && (f & row.bit)) { g.fillStyle = color; g.fillRect(x + 1, yy + 2, CELL - 2, BTN_ROW - 4); }
        if (r !== null && (r & row.bit) && !(f !== null && (f & row.bit))) {
          g.strokeStyle = color; g.lineWidth = 1; g.strokeRect(x + 1.5, yy + 2.5, CELL - 3, BTN_ROW - 5);
        }
      });
    }
    g.textAlign = 'left';

    // where you take over, and where the script ends
    if (inf.takeover >= 0) {
      g.fillStyle = css('--k'); g.fillRect(xOf(inf.takeover) - 1, RULER - 4, 2, height - RULER + 4);
      g.font = `600 12px ${css('--display')}`; g.textBaseline = 'middle'; g.fillText('You take over', xOf(inf.takeover) + 4, RULER / 2);
    }
    g.fillStyle = C.muted; g.fillRect(xOf(ed.frames.length), RULER, 1, height - RULER);
  }

  // ---- mouse and keys
  const frameAt = (ev) => Math.max(0, Math.floor((ev.offsetX - LABEL) / CELL));
  let dragging = false;
  canvas.addEventListener('mousedown', (ev) => {
    if (ev.offsetX < LABEL) return;
    const i = frameAt(ev);
    ed.anchor = ev.shiftKey && ed.sel ? ed.anchor : i;
    ed.sel = [Math.min(ed.anchor, i), Math.max(ed.anchor, i)];
    dragging = true;
    canvas.focus();
    draw();
  });
  canvas.addEventListener('mousemove', (ev) => {
    if (!dragging) return;
    const i = frameAt(ev);
    ed.sel = [Math.min(ed.anchor, i), Math.max(ed.anchor, i)];
    draw();
  });
  window.addEventListener('mouseup', () => { dragging = false; });

  const range = (fn) => edit((frames) => {
    const [a, b] = ed.sel;
    while (frames.length <= b) frames.push(0); // selecting past the end extends the script
    for (let i = a; i <= b; ++i) frames[i] = fn(frames[i]);
  });
  canvas.addEventListener('keydown', (ev) => {
    if ((ev.ctrlKey || ev.metaKey) && ev.key.toLowerCase() === 'z') { ev.preventDefault(); undo(); return; }
    if (!ed.sel) return;
    const key = ev.key;
    if (key === 'ArrowLeft' || key === 'ArrowRight') {
      ev.preventDefault();
      const step = key === 'ArrowLeft' ? -1 : 1;
      if (ev.shiftKey) { ed.sel[1] = Math.max(ed.sel[0], ed.sel[1] + step); }
      else { const i = Math.max(0, ed.sel[0] + step); ed.sel = [i, i]; ed.anchor = i; }
      draw();
      return;
    }
    if (!ed.editable) return;
    const digit = /^[1-9]$/.test(key) ? Number(key) : null;
    if (digit) { ev.preventDefault(); range((f) => (f & ~0xf) | eddie.dirBits(digit)); return; }
    if (key === 'Delete' || key === 'Backspace') { ev.preventDefault(); range(() => 0); return; }
    const bit = key === 'D' && ev.shiftKey ? 0x400
      : { p: 0x10, k: 0x20, s: 0x40, h: 0x80, d: 0x100, r: 0x800 }[key.toLowerCase()];
    if (bit) {
      ev.preventDefault();
      const [a, b] = ed.sel;
      let all = true;
      for (let i = a; i <= b; ++i) if (!(ed.frames[i] & bit)) all = false;
      range((f) => (all ? f & ~bit : f | bit));
    }
  });

  function undo() {
    if (!ed.undo.length) return;
    ed.frames = ed.undo.pop();
    text.value = eddie.write(ed.frames, eddie.headerComments(text.value));
    fromText();
    dirty();
  }
  $('[data-undo]', node).onclick = undo;
  $('[data-insert]', node).onclick = () => { const at = ed.sel ? ed.sel[0] : ed.frames.length; edit((f) => f.splice(at, 0, 0)); };
  $('[data-remove]', node).onclick = () => { if (ed.sel) edit((f) => f.splice(ed.sel[0], ed.sel[1] - ed.sel[0] + 1)); ed.sel = null; draw(); };
  $('[data-trim]', node).onclick = () => { if (ed.sel) edit((f) => { f.length = Math.min(f.length, ed.sel[1] + 1); }); };

  text.addEventListener('input', () => { fromText(); dirty(); });
  revert.onclick = () => { text.value = ed.saved; ed.undo = []; fromText(); dirty(); };
  save.onclick = async () => {
    try {
      await api('/api/situation/script', { method: 'POST', body: { path, key: ed.key, text: text.value } });
      ed.saved = text.value;
      d.scripts[ed.key] = text.value;
      dirty();
      toast('Script saved. Press F9 in game to play it.');
    } catch (e) { toast(e.message, true); }
  };

  thenSel.onchange = async () => {
    try {
      await api('/api/situation/meta', { method: 'POST', body: { path, cpu: { [ed.key]: { then: thenSel.value } } } });
      s.scripts[ed.key].then = thenSel.value;
      toast(`${s[ed.key]} as the CPU: ${thenSel.selectedOptions[0].textContent.toLowerCase()} after the script. F9 in game picks it up.`);
    } catch (e) { toast(e.message, true); }
  };

  for (const key of SIDE_KEYS) {
    const tab = el('button', { textContent: `${s[key]} (${key.toUpperCase()})`, onclick: () => select(key) });
    tab.setAttribute('role', 'tab');
    tab.dataset.key = key;
    tabs.append(tab);
  }
  select('p2');

  // for the grading editor: the selected frames as rep frames (rep frame f plays input frame f - 1), and whose
  // recorded action starts the selection
  return {
    selection() {
      if (!ed.sel) return null;
      const first = ed.sel[0] + 1, last = ed.sel[1] + 1;
      const side = ed.key; // p1 / p2
      const at = (f) => { const row = d.context[f]; return row ? row[side] : null; };
      let action = null;
      for (let f = first; f <= last && !action; ++f) if (at(f) && !at(f).startsWith('CmnAct')) action = at(f); // a move, if any
      return { side, first, last, action: action || at(first) };
    },
  };
}

// ---------------------------------------------------------------- decks

async function newDeck() {
  const name = prompt('Name the deck', 'New deck');
  if (!name) return;
  try {
    const deck = await api('/api/deck', { method: 'POST', body: { name, situations: [] } });
    await loadLibrary(deck.file);
  } catch (e) { toast(e.message, true); }
}

function openDeck(file) {
  const deck = state.lib.decks.find((x) => x.file === file);
  if (!deck) return;
  const node = $('#tpl-deck').content.firstElementChild.cloneNode(true);
  $('#main').replaceChildren(node);
  const name = $('.name', node);
  name.value = deck.name;
  let items = deck.situations.slice();
  const byPath = Object.fromEntries(state.lib.situations.map((s) => [s.path, s]));
  const stateLine = $('[data-state]', node);
  const changed = () => { stateLine.textContent = 'Unsaved changes'; };
  name.addEventListener('input', changed);

  function render() {
    const ol = $('[data-items]', node);
    ol.replaceChildren();
    if (!items.length) ol.append(el('li', {}, el('span', { textContent: 'Empty. Add situations below.' })));
    items.forEach((p, i) => {
      const s = byPath[p];
      ol.append(el('li', {},
        el('span', { textContent: s ? s.name : `${p} (missing)` }),
        el('small', { textContent: s ? `${s.p1} vs ${s.p2}` : '' }),
        el('button', { className: 'button small', textContent: 'Up', disabled: i === 0, onclick: () => { [items[i - 1], items[i]] = [items[i], items[i - 1]]; changed(); render(); } }),
        el('button', { className: 'button small', textContent: 'Down', disabled: i === items.length - 1, onclick: () => { [items[i + 1], items[i]] = [items[i], items[i + 1]]; changed(); render(); } }),
        el('button', { className: 'button small quiet', textContent: 'Remove', onclick: () => { items.splice(i, 1); changed(); render(); } })));
    });
    const add = $('[data-add]', node);
    add.replaceChildren();
    const candidates = state.lib.situations.filter((s) => matches(s) && !items.includes(s.path));
    if (!candidates.length) add.append(el('li', {}, el('span', { textContent: 'Every situation matching the search is already in this deck.' })));
    for (const s of candidates) {
      add.append(el('li', {},
        el('span', { textContent: s.name }),
        el('small', { textContent: `${s.p1} vs ${s.p2}` }),
        el('button', { className: 'button small', textContent: 'Add', onclick: () => { items.push(s.path); changed(); render(); } })));
    }
  }
  render();
  state.renderDeck = render;

  $('[data-save]', node).onclick = async () => {
    try {
      await api('/api/deck', { method: 'POST', body: { file, name: name.value.trim() || deck.name, situations: items } });
      stateLine.textContent = 'Saved. In game the L panel shows it next time it opens.';
      loadLibrary();
    } catch (e) { toast(e.message, true); }
  };
  $('[data-delete]', node).onclick = async () => {
    if (!confirm(`Delete the deck "${deck.name}"? The situations in it stay in the library.`)) return;
    try {
      await api('/api/deck/delete', { method: 'POST', body: { file } });
      state.selected = null;
      $('#main').replaceChildren(EMPTY.cloneNode(true));
      loadLibrary();
    } catch (e) { toast(e.message, true); }
  };
}

// ---------------------------------------------------------------- wiring

$('#tab-situations').onclick = () => { state.tab = 'situations'; renderSide(); };
$('#tab-decks').onclick = () => { state.tab = 'decks'; renderSide(); };
for (const id of ['#search', '#filter-you', '#filter-opp']) {
  $(id).addEventListener('input', () => {
    renderSide();
    if (state.tab === 'decks' && state.renderDeck && $('[data-add]')) state.renderDeck();
  });
}
$('#import').addEventListener('change', async (ev) => {
  const file = ev.target.files[0];
  ev.target.value = '';
  if (!file) return;
  try {
    const res = await api('/api/import', { method: 'POST', raw: await file.arrayBuffer() });
    toast('Imported');
    state.tab = 'situations';
    await loadLibrary(res.path);
  } catch (e) { toast(`Import failed: ${e.message}`, true); }
});
window.addEventListener('beforeunload', (ev) => {
  const t = $('[data-text]');
  if (t && !$('[data-save-script]').disabled) { ev.preventDefault(); ev.returnValue = ''; }
});

loadLibrary();
