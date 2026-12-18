// Drill grading editor (StriveFrameData/include/grading.h describes the conditions). The app edits and checks them;
// the mod grades each rep and writes the result to reps.jsonl. Situations are neutral: conditions are kept per
// character you practise as (situation.json practise -> p1 / p2), and mixup names per script (scripts -> p1 / p2), so
// the conditions for practising as P1 name the options in P2's script.
'use strict';

const EVENTS = [
  ['blocked', 'Blocked'], ['hit', 'Hit'], ['whiff', 'Whiffed'], ['move', 'Move started'], ['active', 'Move active'],
  ['dash', 'Dash'], ['backdash', 'Backdash'], ['jump', 'Jump'], ['air_jump', 'Air jump'], ['airdash', 'Airdash'],
  ['air_backdash', 'Air backdash'], ['land', 'Landing'], ['knockdown', 'Knockdown'], ['wakeup', 'Wakeup'],
  ['burst', 'Burst'], ['rc', 'Roman Cancel'],
];
const CONTACT = new Set(['hit', 'blocked', 'whiff', 'move', 'active']);

const otherSide = (k) => (k === 'p1' ? 'p2' : 'p1');

// a character's script mixups: option counts per mixup
function mixupsOf(d, key) {
  try {
    return eddie.parse(d.scripts[key] || '').parts.filter((p) => p.length > 1).map((p) => p.length);
  } catch (e) {
    return [];
  }
}

// notation for an action of one character (p1 / p2): "NmlAtk5CFar" -> "f.S", or the action itself
function notationOf(d, key, action) {
  const t = (d.actions[key] || {})[action];
  return t && t.notation ? t.notation : action;
}

// the same words as grading::describe in the mod
function describeCondition(c) {
  const who = c.attacker === 'you' ? 'your ' : c.attacker === 'opponent' ? "opponent's " : '';
  const move = c.move && c.move !== 'any' ? c.move : (c.actions && c.actions.length ? c.actions[0] : '');
  let what;
  if (c.event === 'hit') what = `${who}${move || 'attack'} hits`;
  else if (c.event === 'blocked') what = `${who}${move || 'attack'} blocked`;
  else if (c.event === 'whiff') what = `${who}${move || 'attack'} whiffs`;
  else what = `${who}${c.event}${move ? ` ${move}` : ''}`;
  if (c.stance) what += ` ${c.stance}`;
  if (c.hit) what += ` (hit ${c.hit})`;
  if (c.counter === true) what += ' on counter hit';
  if (c.counter === false) what += ' (not counter hit)';
  if (c.not) what = `not: ${what}`;
  const from = c.from || 'takeover';
  const fromText = from.startsWith('option:') ? `option ${from.slice(7)}` : from.startsWith('mixup:') ? `mixup ${from.slice(6)}` : from;
  if (c.within) what += `, ${c.within[0]}-${c.within[1]}f after ${fromText}`;
  else if (from !== 'takeover') what += `, after ${fromText}`;
  return what;
}

function setupGrading(node, d, path, timeline) {
  const box = $('[data-grading]', node);
  const list = $('[data-conditions]', node), namesBox = $('[data-mixup-names]', node);
  const save = $('[data-save-grading]', node), stateText = $('[data-grading-state]', node);
  const s = d.summary;
  const practise = d.json.practise || {}, scriptsJson = d.json.scripts || {};
  const lastRep = d.reps.length ? d.reps[d.reps.length - 1] : null;
  const g = {
    me: lastRep && lastRep.as ? lastRep.as : 'p1', // the character practised as: the last rep's, else P1
    conds: { p1: JSON.parse(JSON.stringify((practise.p1 || {}).success || [])), p2: JSON.parse(JSON.stringify((practise.p2 || {}).success || [])) },
    mixups: { p1: mixupsOf(d, 'p1'), p2: mixupsOf(d, 'p2') },
    names: {},
  };
  for (const k of ['p1', 'p2']) {
    g.names[k] = g.mixups[k].map((n, m) => Array.from({ length: n }, (_, o) => (((scriptsJson[k] || {}).mixup_names || [])[m] || [])[o] || ''));
  }
  // the CPU is the other character: its script's mixups are the ones conditions talk about
  const cpu = () => otherSide(g.me);
  const keyFor = (attacker) => (attacker === 'you' ? g.me : cpu());
  const dirty = () => { save.disabled = false; stateText.textContent = 'Unsaved changes'; };

  // practise as P1 / P2
  const practiseRow = $('[data-practise]', node);
  function renderPractise() {
    practiseRow.replaceChildren(el('span', { className: 'practise-label', textContent: 'Conditions when you practise as' }));
    for (const k of ['p1', 'p2']) {
      const b = el('button', { textContent: `${s[k]} (${k.toUpperCase()})`, onclick: () => { g.me = k; renderNames(); render(); renderPractise(); } });
      b.setAttribute('role', 'tab');
      b.setAttribute('aria-selected', g.me === k);
      const n = g.conds[k].length;
      if (n) b.append(el('small', { textContent: ` ${n}` }));
      practiseRow.append(b);
    }
  }

  // ---- mixup option names
  function renderNames() {
    namesBox.replaceChildren();
    const k = cpu(), mixups = g.mixups[k];
    if (!mixups.length) return;
    namesBox.append(el('p', { className: 'facts', textContent: `Name the mixup options in ${s[k]}'s script to grade against them ("when the overhead comes, block standing").` }));
    mixups.forEach((n, m) => {
      const row = el('div', { className: 'mixup-row' }, el('span', { textContent: `${s[k]} mixup ${m + 1}` }));
      for (let o = 0; o < n; ++o) {
        const input = el('input', { value: g.names[k][m][o], placeholder: `option ${o + 1}`, ariaLabel: `Mixup ${m + 1} option ${o + 1} name` });
        input.oninput = () => { g.names[k][m][o] = input.value.trim(); dirty(); render(); };
        row.append(input);
      }
      namesBox.append(row);
    });
  }

  // ---- conditions
  const optionNames = () => g.names[cpu()].flat().filter(Boolean);

  function select(options, value, onchange, label) {
    const s = el('select', { ariaLabel: label });
    for (const [v, text] of options) s.append(el('option', { value: v, textContent: text }));
    s.value = value;
    s.onchange = () => { onchange(s.value); dirty(); render(); };
    return s;
  }
  function number(value, onchange, label, placeholder = '') {
    const i = el('input', { type: 'number', min: 0, value: value ?? '', placeholder, className: 'num', ariaLabel: label });
    i.onchange = () => { onchange(i.value === '' ? null : Math.max(0, Math.round(Number(i.value)))); dirty(); render(); };
    return i;
  }

  function moveOptions(c) {
    const keys = c.attacker ? [keyFor(c.attacker)] : [g.me, cpu()];
    const out = [];
    for (const k of keys) {
      for (const [action, t] of Object.entries(d.actions[k] || {})) {
        if ((c.actions || []).includes(action)) continue;
        out.push([action, `${t.notation || `${action} (no notation yet)`}${keys.length > 1 ? ` - ${s[k]}` : ''}`]);
      }
    }
    out.sort((a, b) => a[1].localeCompare(b[1]));
    return out;
  }

  function setMove(c) {
    // the label people read: each action's notation
    const k = keyFor(c.attacker || 'opponent');
    if (c.actions && c.actions.length) c.move = c.actions.map((a) => notationOf(d, k, a)).join(' / ');
    else delete c.move;
  }

  function conditionRow(c, i) {
    const row = el('div', { className: 'cond' });
    const head = el('div', { className: 'cond-head' },
      el('span', { className: 'cond-n', textContent: String(i + 1) }),
      el('span', { className: 'cond-desc', textContent: c.label || describeCondition(c) }));
    const list = g.conds[g.me];
    const up = el('button', { className: 'button small quiet', textContent: 'Up', disabled: i === 0, onclick: () => { [list[i - 1], list[i]] = [list[i], list[i - 1]]; dirty(); render(); } });
    const down = el('button', { className: 'button small quiet', textContent: 'Down', disabled: i === list.length - 1, onclick: () => { [list[i + 1], list[i]] = [list[i], list[i + 1]]; dirty(); render(); } });
    const del = el('button', { className: 'button small quiet', textContent: 'Remove', onclick: () => { list.splice(i, 1); dirty(); render(); renderPractise(); } });
    head.append(up, down, del);
    row.append(head);

    const f = el('div', { className: 'cond-fields' });
    const field = (label, ...kids) => f.append(el('label', { className: 'cf' }, el('span', { textContent: label }), ...kids));

    field('What', select(EVENTS, c.event || 'blocked', (v) => { c.event = v; if (v !== 'blocked') delete c.stance; if (v !== 'hit') delete c.counter; }, 'Event'));
    field('By', select([['', 'Either'], ['opponent', `${s[cpu()]} (CPU)`], ['you', `You (${s[g.me]})`]], c.attacker || '', (v) => { if (v) c.attacker = v; else delete c.attacker; setMove(c); }, 'Who does it'));

    if (CONTACT.has(c.event)) {
      const chips = el('span', { className: 'chips' });
      for (const a of c.actions || []) {
        chips.append(el('span', { className: 'chip' }, notationOf(d, keyFor(c.attacker || 'opponent'), a),
          el('button', { textContent: '×', ariaLabel: `Remove ${a}`, onclick: (ev) => { ev.preventDefault(); c.actions = c.actions.filter((x) => x !== a); if (!c.actions.length) delete c.actions; setMove(c); dirty(); render(); } })));
      }
      const add = select([['', (c.actions || []).length ? 'or...' : 'Any move'], ...moveOptions(c)], '', (v) => { if (!v) return; c.actions = [...(c.actions || []), v]; setMove(c); }, 'Add a move');
      field('Move', chips, add);
    }
    if (c.event === 'blocked') field('Stance', select([['', 'Any'], ['standing', 'Standing'], ['crouching', 'Crouching'], ['air', 'Air']], c.stance || '', (v) => { if (v) c.stance = v; else delete c.stance; }, 'Guard stance'));
    if (c.event === 'hit' || c.event === 'blocked') field('Hit no.', number(c.hit, (v) => { if (v) c.hit = v; else delete c.hit; }, 'Hit number', 'any'));
    if (c.event === 'hit') field('Counter', select([['', 'Either'], ['yes', 'Counter hit'], ['no', 'Not counter']], c.counter === true ? 'yes' : c.counter === false ? 'no' : '', (v) => { if (v) c.counter = v === 'yes'; else delete c.counter; }, 'Counter hit'));

    const anchors = [['takeover', 'Takeover'], ['start', 'Rep start']];
    const mixups = g.mixups[cpu()];
    mixups.forEach((_, m) => anchors.push([`mixup:${m + 1}`, `Mixup ${m + 1} starts`]));
    for (const n of optionNames()) anchors.push([`option:${n}`, `Option "${n}" starts`]);
    for (const earlier of g.conds[g.me].slice(0, i)) if (earlier.name) anchors.push([earlier.name, `"${earlier.name}" happens`]);
    field('Counting from', select(anchors, c.from || 'takeover', (v) => { if (v === 'takeover') delete c.from; else c.from = v; }, 'Anchor'));
    const lo = c.within ? c.within[0] : null, hi = c.within ? c.within[1] : null;
    const setWindow = (a, b) => { if (a == null && b == null) delete c.within; else c.within = [a ?? 0, Math.max(a ?? 0, b ?? (a ?? 0))]; };
    field('Frames', number(lo, (v) => setWindow(v, hi), 'Window first frame', 'from'), el('span', { textContent: 'to' }), number(hi, (v) => setWindow(lo, v), 'Window last frame', 'end'));

    const not = el('input', { type: 'checkbox', checked: !!c.not });
    not.onchange = () => { if (not.checked) { c.not = true; delete c.name; } else delete c.not; dirty(); render(); };
    field('Must not happen', not);

    const whens = [['', 'Always']];
    mixups.forEach((n, m) => {
      for (let o = 0; o < n; ++o) {
        const name = g.names[cpu()][m][o];
        whens.push([name ? `name:${name}` : `${m + 1}:${o + 1}`, name ? `When "${name}" comes up` : `When mixup ${m + 1} picks option ${o + 1}`]);
      }
    });
    const whenValue = !c.when ? '' : typeof c.when.option === 'string' ? `name:${c.when.option}` : `${c.when.mixup || 1}:${c.when.option}`;
    if (whens.length > 1 || c.when) {
      field('Applies', select(whens, whenValue, (v) => {
        if (!v) delete c.when;
        else if (v.startsWith('name:')) c.when = { option: v.slice(5) };
        else { const [m, o] = v.split(':').map(Number); c.when = { mixup: m, option: o }; }
      }, 'When it applies'));
    }

    const label = el('input', { value: c.label || '', placeholder: describeCondition(c), className: 'wide' });
    label.oninput = () => { if (label.value.trim()) c.label = label.value.trim(); else delete c.label; dirty(); $('.cond-desc', row).textContent = c.label || describeCondition(c); };
    field('Shown in game as', label);
    if (!c.not) {
      const name = el('input', { value: c.name || '', placeholder: 'optional', className: 'short' });
      name.onchange = () => { const v = name.value.trim().replace(/[^A-Za-z0-9_-]/g, ''); if (v) c.name = v; else delete c.name; dirty(); render(); };
      field('Name (count later ones from it)', name);
    }
    row.append(f);
    return row;
  }

  function render() {
    list.replaceChildren();
    if (!g.conds[g.me].length) list.append(el('p', { className: 'facts', textContent: `No conditions: reps as ${s[g.me]} are not graded.` }));
    g.conds[g.me].forEach((c, i) => list.append(conditionRow(c, i)));
    renderUnnamed();
  }

  // ---- moves without notation: pick the Dustloop move once
  function renderUnnamed() {
    const details = $('[data-unnamed]', node), out = $('[data-unnamed-list]', node);
    out.replaceChildren();
    let count = 0;
    for (const side of ['p1', 'p2']) {
      const chara = d.json.characters[side];
      for (const [action, t] of Object.entries(d.actions[side] || {})) {
        if (t.notation) continue;
        ++count;
        const pick = el('select', { ariaLabel: `Notation for ${action}` }, el('option', { value: '', textContent: 'Pick the move...' }));
        for (const m of d.dustloop[side] || []) pick.append(el('option', { value: m.input, textContent: `${m.input}${m.name ? `  ${m.name}` : ''}` }));
        pick.onchange = async () => {
          if (!pick.value) return;
          try {
            await api('/api/names', { method: 'POST', body: { chara, action, notation: pick.value } });
            t.notation = pick.value;
            t.source = 'user';
            for (const c of [...g.conds.p1, ...g.conds.p2]) if ((c.actions || []).includes(action)) { setMove(c); dirty(); }
            toast(`${action} is ${pick.value}`);
            render();
          } catch (e) { toast(e.message, true); }
        };
        out.append(el('div', { className: 'unnamed-row' }, el('code', { textContent: action }), el('span', { textContent: s[side] }), pick));
      }
    }
    details.hidden = count === 0;
    $('summary', details).textContent = `Moves without notation (${count})`;
  }

  $('[data-add-cond]', node).onclick = () => {
    g.conds[g.me].push({ event: 'blocked', attacker: 'opponent' });
    dirty();
    render();
    renderPractise();
  };
  $('[data-from-timeline]', node).onclick = () => {
    const sel = timeline && timeline.selection();
    if (!sel) { toast('Select frames on the timeline first (drag across them).', true); return; }
    // the CPU's move: block it; your move: it hits. Window = the selected frames, counted from takeover
    const attacker = sel.side === g.me ? 'you' : 'opponent';
    const c = { event: attacker === 'opponent' ? 'blocked' : 'hit', attacker };
    if (sel.action && sel.action !== 'CmnActStand') c.actions = [sel.action];
    const takeover = d.summary.lead_in + 1;
    if (sel.first >= takeover) c.within = [sel.first - takeover, sel.last - takeover];
    else { c.from = 'start'; c.within = [sel.first, sel.last]; }
    setMove(c);
    g.conds[g.me].push(c);
    dirty();
    render();
    renderPractise();
    toast(`Added to the conditions as ${s[g.me]}: check the event and window`);
  };
  save.onclick = async () => {
    try {
      await api('/api/situation/meta', {
        method: 'POST',
        body: { path, cpu: { p1: { mixup_names: g.names.p1 }, p2: { mixup_names: g.names.p2 } },
                practise: { p1: { success: g.conds.p1 }, p2: { success: g.conds.p2 } } },
      });
      save.disabled = true;
      stateText.textContent = 'Saved. Press F9 in game to grade with it.';
      d.json.practise = { p1: { success: JSON.parse(JSON.stringify(g.conds.p1)) }, p2: { success: JSON.parse(JSON.stringify(g.conds.p2)) } };
      loadLibrary();
    } catch (e) { toast(e.message, true); }
  };

  box.hidden = false;
  renderPractise();
  renderNames();
  render();
}

// a rep's conditions and events, under its row in the reps table
async function toggleRepDetail(row, r, d) {
  const next = row.nextElementSibling;
  if (next && next.classList.contains('rep-detail')) { next.remove(); return; }
  const cell = el('td', { colSpan: 7 });
  const you = r.as || 'p1', other = otherSide(you);
  const detail = el('tr', { className: 'rep-detail' }, cell);
  row.after(detail);
  const conds = ((d.json.practise || {})[you] || {}).success || [];
  if (r.conditions) {
    const ul = el('ul', { className: 'rep-conds' });
    r.conditions.forEach((x, i) => {
      const c = conds[i];
      const what = x.what || (c ? (c.label || describeCondition(c)) : `Condition ${i + 1}`);
      ul.append(el('li', { className: x.status }, el('b', { textContent: x.status.toUpperCase() }), ` ${what}${x.reason ? `: ${x.reason}` : ''}`));
    });
    cell.append(ul);
  }
  if (!r.events) return;
  try {
    const { events } = await api(`/api/rep_events?file=${encodeURIComponent(r.events)}`);
    const shown = events.filter((e) => e.type !== 'active' && e.type !== 'active_end');
    const table = el('table', { className: 'events' },
      el('thead', {}, el('tr', {}, ...['Frame', 'Who', 'What', 'Move', 'Details'].map((h) => el('th', { textContent: h })))));
    const tb = el('tbody');
    for (const e of shown) {
      const details = [];
      if (e.hit) details.push(`hit ${e.hit}`);
      if (e.stance) details.push(e.stance);
      if (e.counter) details.push('counter');
      if (e.via && e.via !== 'hitbox') details.push(e.via);
      if (e.state && !e.move) details.push(e.state.replace(/^CmnAct/, ''));
      tb.append(el('tr', {},
        el('td', { textContent: String(e.f) }),
        el('td', { textContent: e.side === 'you' ? `you (${d.summary[you]})` : d.summary[other] }),
        el('td', { textContent: e.type }),
        el('td', { textContent: e.move ? notationOf(d, e.side === 'you' ? you : other, e.move) : '' }),
        el('td', { textContent: details.join(', ') })));
    }
    table.append(tb);
    cell.append(el('p', { className: 'facts', textContent: `${shown.length} events (frame 1 = the first frame after the rebuild; you take over on ${d.summary.lead_in + 1})` }), table);
  } catch (e) {
    cell.append(el('p', { className: 'warn', textContent: `Events not readable: ${e.message}` }));
  }
}
