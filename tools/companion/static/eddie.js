// Eddienput playback files: parse, play and write. A port of StriveFrameData/src/eddie.cpp (which follows Eddienput's
// own eddiecontroller.py); keep the two in step. Frames are facing-relative RECFLG values:
// up 0x1, down 0x2, back 0x4, forward 0x8, P 0x10, K 0x20, S 0x40, H 0x80, D 0x100, Dash 0x400, RC 0x800
// (all confirmed in game, 13 Dec 2026).
(function (root) {
  'use strict';

  const UP = 0x1, DOWN = 0x2, BACK = 0x4, FWD = 0x8;
  const DPAD = -1;
  const BUTTONS = [['P', 0x10], ['K', 0x20], ['S', 0x40], ['H', 0x80], ['D', 0x100], ['Dash', 0x400], ['RC', 0x800]];
  const IGNORED = new Set(['T', 'beep', 'beep1', 'beep2', 'beep3', 'select', 'start']);
  const MACROS = [
    ['5', ']1['], ['QCF', '2 3 6'], ['QCB', '2 1 4'], ['DP', '6 2 3'], ['HCF', '4 1 2 3 6'], ['HCB', '6 3 2 1 4'],
    ['*236', '2 3 6'], ['*214', '2 1 4'], ['*623', '6 2 3'], ['*421', '4 2 1'], ['*426', '4 1 2 3 6'],
    ['*624', '6 3 2 1 4'], ['*6246', '6 3 2 1 4 6'], ['*236236', '2 3 6 2 3 6'], ['*214214', '2 1 4 2 1 4'],
    ['SELECT', 'select'], ['START', 'start'], ['BEEP', 'beep'], ['Backdash', '4+Dash'],
  ];
  const DIR_BITS = [0, DOWN | BACK, DOWN, DOWN | FWD, BACK, 0, FWD, UP | BACK, UP, UP | FWD];

  const dirBits = (pad) => (pad >= 1 && pad <= 9 ? DIR_BITS[pad] : 0);
  function padOf(flags) {
    for (let pad = 1; pad <= 9; ++pad) if (DIR_BITS[pad] === (flags & 0xf)) return pad;
    return -1;
  }
  const splitWs = (s) => s.split(/\s+/).filter((t) => t.length > 0);

  class EddieError extends Error {}

  // Eddienput's string_to_frames
  function toFrames(sequence) {
    let s = sequence.trim() === '' ? 'W1' : sequence;
    const expanded = [];
    for (const token of splitWs(s)) {
      if (token[0] !== 'W') expanded.push(token);
      else if (token.length === 1) throw new EddieError('bare "W": write W1 (Eddienput only accepts W followed by a number)');
      else {
        if (!/^\d+$/.test(token.slice(1))) throw new EddieError(`bad wait "${token}" (use W<frames>)`);
        for (let i = 0; i < Number(token.slice(1)); ++i) expanded.push('W');
      }
    }
    let joined = expanded.join(' ');
    for (const [from, to] of MACROS) joined = joined.split(from).join(to);

    const out = [];
    for (const token of splitWs(joined)) {
      const frame = [];
      const splits = token.split('+');
      let i = 0;
      while (i < splits.length) {
        let command = splits[i++];
        if (command.startsWith('[')) {
          while (!command.endsWith(']')) {
            if (i >= splits.length) throw new EddieError(`"[" without "]" in "${token}"`);
            command += '+' + splits[i++];
          }
        } else if (command.startsWith(']')) {
          while (!command.endsWith('[')) {
            if (i >= splits.length) throw new EddieError(`"]" without "[" in "${token}"`);
            command += '+' + splits[i++];
          }
        }
        let op = 'tap';
        if (command.startsWith('[')) { op = 'press'; command = command.slice(1, -1); }
        else if (command.startsWith(']')) { op = 'release'; command = command.slice(1, -1); }
        for (const b of command.split('+')) {
          if (b === '') throw new EddieError(`empty input in "${token}"`);
          if (b[0] === 'W' || IGNORED.has(b)) continue;
          if (b.length === 1 && b >= '1' && b <= '9') { frame.push({ input: DPAD, value: Number(b), op }); continue; }
          const button = BUTTONS.find(([sym]) => sym === b);
          if (!button) throw new EddieError(`unknown input "${b}" in "${token}" (directions 1-9, buttons P K S H D Dash RC)`);
          frame.push({ input: button[1], value: 1, op });
        }
      }
      out.push(frame);
    }
    out.push([]); // Eddienput ends every part with an empty frame
    return out;
  }

  // Eddienput's load_playbacks: parts of options of frames. Throws EddieError with a line number.
  function parse(text) {
    const lines = text.replace(/\r/g, '').split('\n');
    const firstLine = (lines[0] || '').trim();
    const first = firstLine.length > 5 && firstLine.endsWith('.json') ? 1 : 0;
    const parts = []; // Eddienput's sequences[i][j]
    let i = 0, j = 0, inMix = false, inLoop = false, loopCount = 0, loopDone = 0, loopLine = 0;
    const fail = (n, what) => { throw new EddieError(`line ${n + 1}: ${what}`); };
    for (let n = first; n < lines.length; ++n) {
      const line = lines[n].trim();
      if (line === '' || line[0] === '#') continue;
      if (line.startsWith('loop')) {
        if (inLoop) fail(n, 'loop inside a loop (not supported)');
        const t = splitWs(line);
        const count = t.length === 2 && /^\d+$/.test(t[1]) ? Number(t[1]) : 0;
        if (count <= 0) fail(n, 'loop needs a positive count: loop <N>');
        inLoop = true; loopCount = count; loopDone = 1; loopLine = n;
      } else if (line.startsWith('endloop')) {
        if (!inLoop) fail(n, 'endloop without loop');
        if (loopDone < loopCount) { ++loopDone; n = loopLine; continue; }
        inLoop = false;
      } else if (line.startsWith('startmix')) {
        if (inMix) fail(n, 'startmix inside a mixup (not supported)');
        inMix = true;
        if (i < parts.length) ++i;
        j = -1;
        parts.push([]);
      } else if (line.startsWith('option')) {
        if (!inMix) fail(n, 'option outside startmix / endmix');
        const t = splitWs(line);
        let weight = 1;
        if (t.length >= 2) {
          if (!/^\d+$/.test(t[1])) fail(n, 'option weight must be a number');
          weight = Number(t[1]);
        }
        parts[i].push({ weight, text: '', line: n });
        ++j;
      } else if (line.startsWith('endmix')) {
        if (!inMix) fail(n, 'endmix without startmix');
        if (parts[i].length === 0) fail(n, 'mixup without options');
        inMix = false; ++i; j = 0;
      } else {
        if (inMix && j < 0) fail(n, 'inputs inside a mixup before its first option');
        if (parts.length === i) parts.push([{ weight: 1, text: '', line: -1 }]);
        parts[i][j].text += ' ' + line;
      }
    }
    if (inMix) fail(lines.length - 1, 'startmix without endmix');
    if (inLoop) fail(lines.length - 1, 'loop without endloop');
    return {
      parts: parts.map((part) => part.map((t) => {
        try {
          return { weight: t.weight, frames: toFrames(t.text) };
        } catch (e) {
          if (e instanceof EddieError && t.line >= 0) throw new EddieError(`option on line ${t.line + 1}: ${e.message}`);
          throw e;
        }
      })),
    };
  }

  // Eddienput's process_frame on a running state
  function makeState() {
    let pad = 0, buttons = 0, releasePad = false, releaseButtons = 0;
    return function step(frame) {
      let pressPad = false, pressButtons = 0;
      for (const m of frame) {
        if (m.op === 'release') continue;
        if (m.input === DPAD) pressPad = true; else pressButtons |= m.input;
      }
      if (releasePad && !pressPad) { pad = 0; releasePad = false; }
      const drop = releaseButtons & ~pressButtons;
      buttons &= ~drop; releaseButtons &= ~drop;
      for (const m of frame) {
        if (m.input === DPAD) {
          pad = m.op === 'release' ? 0 : m.value;
          if (m.op === 'tap') releasePad = true;
          if (m.op === 'press') releasePad = false;
        } else {
          if (m.op === 'release') buttons &= ~m.input; else buttons |= m.input;
          if (m.op === 'tap') releaseButtons |= m.input;
          if (m.op === 'press') releaseButtons &= ~m.input;
        }
      }
      return dirBits(pad) | buttons;
    };
  }

  // the first option of each mixup (what the timeline shows)
  function playFirst(script) {
    const step = makeState();
    const out = [];
    for (const part of script.parts) for (const frame of part[0].frames) out.push(step(frame));
    return out;
  }

  const hasMixOrLoop = (text) => text.replace(/\r/g, '').split('\n').some((l) => /^\s*(startmix|loop)\b/.test(l));

  // per-frame RECFLG -> Eddienput text that plays back to exactly the same frames (eddie::write)
  function write(frames, comments) {
    let out = 'configs\\ggst.json\n';
    for (const c of comments) out += '# ' + c + '\n';
    const tokens = [];
    let heldPad = 0, heldButtons = 0, oddDirs = 0, oddBits = 0;
    const run = (k, same) => { let n = 0; while (k + n < frames.length && same(frames[k + n])) ++n; return n; };
    let known = 0xf; for (const [, bit] of BUTTONS) known |= bit;
    for (let k = 0; k < frames.length; ++k) {
      const f = frames[k];
      const parts = [];
      let pad = padOf(f);
      if (pad < 0) { ++oddDirs; pad = 5; }
      if (pad === 5) {
        if (heldPad) parts.push('5');
        heldPad = 0;
      } else if (pad !== heldPad) {
        if (run(k, (x) => padOf(x) === pad) === 1) { parts.push(String(pad)); heldPad = 0; }
        else { parts.push(`[${pad}]`); heldPad = pad; }
      }
      for (const [sym, bit] of BUTTONS) {
        const down = (f & bit) !== 0;
        if (down && !(heldButtons & bit)) {
          if (run(k, (x) => (x & bit) !== 0) === 1) parts.push(sym);
          else { parts.push(`[${sym}]`); heldButtons |= bit; }
        } else if (!down && (heldButtons & bit)) {
          parts.push(`]${sym}[`); heldButtons &= ~bit;
        }
      }
      if (f & ~known) ++oddBits;
      tokens.push(parts.length ? parts.join('+') : 'W');
    }
    const packed = [];
    for (let i = 0; i < tokens.length;) {
      if (tokens[i] !== 'W') { packed.push(tokens[i++]); continue; }
      let n = 0; while (i + n < tokens.length && tokens[i + n] === 'W') ++n;
      packed.push('W' + n); i += n;
    }
    if (oddDirs) out += `# ${oddDirs} frame(s) held up+down or back+forward at once; written as neutral\n`;
    if (oddBits) out += `# ${oddBits} frame(s) had input bits with no symbol (e.g. taunt); left out\n`;
    for (let i = 0; i < packed.length; ++i) out += packed[i] + (i + 1 === packed.length || (i + 1) % 16 === 0 ? '\n' : ' ');
    return out;
  }

  // the comment lines at the top of a file (after the config line), to keep them when the timeline rewrites it
  function headerComments(text) {
    const lines = text.replace(/\r/g, '').split('\n');
    const out = [];
    for (let n = 1; n < lines.length && lines[n].startsWith('#'); ++n) {
      if (/frame\(s\) (held up\+down|had input bits)/.test(lines[n])) continue;
      out.push(lines[n].replace(/^#\s?/, ''));
    }
    return out;
  }

  // run-length lists as written in situation.json ([frames, numpad, buttons]); for as_recorded
  function parseRle(list) {
    const out = [];
    for (const [n, dir, buttons] of list || []) {
      let d;
      if (/^[1-9]$/.test(dir)) d = DIR_BITS[Number(dir)];
      else if (/^[dD][0-9a-fA-F]$/.test(dir)) d = parseInt(dir.slice(1), 16);
      else d = 0;
      let b = 0;
      if (/^0[xX]/.test(buttons)) b = parseInt(buttons, 16) & 0xfff0;
      else for (const c of buttons || '') { const x = BUTTONS.find(([sym]) => sym === c.toUpperCase()); if (x) b |= x[1]; }
      for (let i = 0; i < n; ++i) out.push(d | b);
    }
    return out;
  }

  const api = { parse, playFirst, write, padOf, dirBits, headerComments, hasMixOrLoop, parseRle, BUTTONS, EddieError, UP, DOWN, BACK, FWD };
  if (typeof module !== 'undefined' && module.exports) module.exports = api; else root.eddie = api;
})(typeof window !== 'undefined' ? window : globalThis);
