// The exported page's script, run in node on a page made of nothing: what it draws is noted down.
//   node tests/viewer.js PAGE.html COMMAND...
//   text ID      each piece of text of a file or a definition, close enough to read: cell, line, colour, text
//   name ID      whether its name is drawn when it is that close
//   mini W       the small map's size as set, and as wanted, in a window W wide
//   resize       how much of the canvas is painted right after its size changed (0: it was left empty)
//   hash A B     what is selected when the page is opened at #A, then when the address becomes #B
'use strict';
const fs = require('fs'), vm = require('vm');
const [page, command, ...args] = process.argv.slice(2);
const html = fs.readFileSync(page, 'utf8');
const scripts = html.split('<script>').slice(1).map(s => s.split('</script>')[0]);
const data = html.split('<script type="application/json" id="data">')[1].split('</script>')[0];

const width = command === 'mini' ? +args[0] : 1300;
let drawn = [], observers = [], frames = [], listeners = {};
// a canvas as a browser makes it: 300 by 150, and emptied when its size is set
function canvas(w, h) {
  let cw = 300, ch = 150, painted = 0;
  const state = { fillStyle: '', font: '', globalAlpha: 1 };
  const ctx = new Proxy(state, {
    get: (t, k) => k in t ? t[k]
      : k === 'measureText' ? s => ({ width: [...s].length * parseFloat((/([\d.]+)px/.exec(t.font) || [0, 10])[1]) * 0.6 })
      : k === 'fillText' ? (s, x, y) => { painted++; drawn.push({ s, x, y, c: t.fillStyle, font: t.font }); }
      : (...a) => { if (k === 'fillRect') painted++; },
    set: (t, k, v) => { t[k] = v; return true; },
  });
  return { ...element(), clientWidth: w, clientHeight: h, getContext: () => ctx, get painted() { return painted; },
    get width() { return cw; }, set width(v) { cw = v; painted = 0; }, get height() { return ch; }, set height(v) { ch = v; painted = 0; } };
}
function element() {
  return { style: {}, classList: { add() {}, remove() {}, toggle() {} }, addEventListener() {}, append() {}, appendChild() {}, replaceChildren() {},
    querySelectorAll: () => [], querySelector: () => element(), setAttribute() {}, focus() {}, blur() {}, textContent: '', innerHTML: '', value: '',
    getBoundingClientRect: () => ({ left: 0, top: 0 }) };
}
const byId = { cv: canvas(width, 860), mini: canvas(0, 0), data: { textContent: data } };
const listen = (k, f) => (listeners[k] = listeners[k] || []).push(f);
const location = { hash: command === 'hash' ? '#' + args[0] : '', pathname: '/p', search: '' };
const world = {
  document: { getElementById: id => byId[id] || (byId[id] = element()), createElement: element, addEventListener: listen, title: '', body: element(),
    documentElement: element(), createTextNode: t => ({ textContent: t }), activeElement: null },
  location, history: { replaceState: (a, b, to) => { location.hash = to.includes('#') ? to.slice(to.indexOf('#')) : ''; } },
  matchMedia: () => ({ matches: false, addEventListener() {} }), addEventListener: listen, innerWidth: width, innerHeight: 860, devicePixelRatio: 1,
  ResizeObserver: class { constructor(f) { observers.push(f); } observe() {} }, requestAnimationFrame: f => frames.push(f),
  cancelAnimationFrame: n => { frames[n - 1] = () => {}; }, performance: { now: () => 1e6 }, TextEncoder, console, setTimeout: () => 0, clearTimeout() {}, navigator: {},
};
world.window = world;
vm.createContext(world);
const frame = () => { const f = frames; frames = []; f.forEach(g => g()); };
vm.runInContext(scripts.join('\n') + '\n;globalThis.view = view; globalThis.index = index;', world);
const { view, index } = world;
frame();

const near = id => {
  const n = index.byId.get(id);
  view.setCamera(8, n.x + 60, n.y + 20);
  drawn = [];
  view.draw();
  return n;
};
if (command === 'text') {
  const n = near(args[0]), g = view.geo(n), names = { [view.P.code]: 'code', [view.P.link]: 'link' };
  for (const k in view.P.paint) names[view.P.paint[k]] = k;
  for (const d of drawn) {
    const cell = (d.x - g.x) / g.cell - 2, line = Math.floor((d.y - g.top) / g.lh);
    if (d.font.includes('px ') && line >= 0 && line < g.rows && names[d.c] && d.s.trim())
      console.log(`${line + n.l0} ${+cell.toFixed(2)} ${names[d.c]} ${d.s}`);
  }
} else if (command === 'name') {
  const n = near(args[0]);
  console.log(drawn.some(d => d.s === n.name) ? 'named' : 'no name');
} else if (command === 'mini') {
  const m = view.mini = canvas(0, 0), r = index.root; // a new one, for a map wider than high
  r.h = r.w * 0.6;
  view.drawMini();
  console.log(`${m.width} ${m.height} ${Math.round(r.w * view.miniK)} ${Math.round(r.h * view.miniK)}`);
} else if (command === 'resize') {
  byId.cv.clientWidth = 1200;
  observers.forEach(f => f());
  console.log(byId.cv.painted);
  frame();
  console.log(frames.length); // nothing is left to be drawn over and over
} else if (command === 'hash') {
  const at = () => view.sel ? view.sel.id : '-';
  const first = at();
  location.hash = '#' + args[1];
  (listeners.hashchange || []).forEach(f => f());
  console.log(`${first} ${at()}`);
}
