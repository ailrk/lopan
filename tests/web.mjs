// tests/web.mjs [DIR]: the browser build (web/, after `just web`; or SITE) in a Chromium without a screen.
//
// It opens DIR (lopan's own src/) as a folder of this computer, so nothing is asked of the network, and does what
// a reader does: a layer, a place selected and zoomed into, the other layers, then all three times round. After
// each click lopan must not have stopped and the page must still draw; at the end the page must hold less
// memory than BUDGET_MB.
//
// A page has 4 GB in all, and lopan's arenas take what they reserve out of it, used or not (wasm/arena_wasm.c).
// When they came to all of it, lopan stopped at the next layer and the map stood still. The budget is there so
// that the arena somebody adds is seen on that day, and not by a reader.
//
// Needs node 22 or newer and a Chromium (CHROME says which; else the first of those below that is found).
import { spawn, spawnSync } from 'node:child_process';
import { createServer } from 'node:http';
import { readFileSync, writeFileSync, readdirSync, statSync, mkdtempSync, rmSync, existsSync } from 'node:fs';
import { tmpdir } from 'node:os';
import { join, extname, resolve, dirname } from 'node:path';
import { fileURLToPath } from 'node:url';

const BUDGET_MB = 2560; // measured: 2288 with lopan's own src/; before the cut was made smaller, 4096 and a fatal end
const WIDTH = 1400, HEIGHT = 900;
// the lines panel at that size: its rows are 22 apart, and the three layers a browser has (no git there) are the
// last of them, in this order. Where they begin depends on the kinds of line the project has, so it is looked for.
const ROW_X = 1241, ROW_PITCH = 22, PANEL_TOP = 40, PANEL_END = 400;
const LAYERS = ['cycle', 'level', 'steps'];
const rowOf = {};

const here = dirname(dirname(fileURLToPath(import.meta.url)));
const web = resolve(process.env.SITE || join(here, 'web'));   // SITE: the site as built elsewhere (the pages workflow)
const project = resolve(process.argv[2] || join(here, 'src'));

// SHOT=FILE: a picture of the page as it is when the test fails
async function fail(why) {
  console.log('FAIL web: ' + why);
  if (process.env.SHOT && typeof send === 'function') {
    try {
      const r = await send('Page.captureScreenshot', { format: 'png' }, 15000);
      writeFileSync(process.env.SHOT, Buffer.from(r.result.data, 'base64'));
    } catch {}
  }
  cleanup();
  process.exit(1);
}

// of more files than a map holds, those without text are left out first, and how many with text are is known
{
  const { fromFiles, MAX_FILES } = await import(join(web, 'src', 'source.js'));
  const wrong = why => { console.log('FAIL web: ' + why); process.exit(1); };
  const files = (n, ext) => Array.from({ length: n }, (_, i) => ({ path: `p/${ext}/${i}.${ext}`, file: { size: 1, text: async () => '' } }));
  const some = fromFiles([...files(500, 'png'), ...files(MAX_FILES - 100, 'c')]), many = fromFiles(files(MAX_FILES + 7, 'c'));
  if (some.files.length !== MAX_FILES || some.total !== MAX_FILES + 400 || some.lost !== 0 || some.files.filter(f => f.path.endsWith('.c')).length !== MAX_FILES - 100)
    wrong(`pictures took the place of code: ${some.files.length} of ${some.total} files, ${some.lost} texts lost`);
  if (many.lost !== 7) wrong(`${many.lost} texts are said to be left out, not 7`);
}

if (!existsSync(join(web, 'lopan', 'lopan.wasm'))) {
  console.log('FAIL web: no browser build in web/lopan: run `just web` first');
  process.exit(1);
}

const chromeName = [process.env.CHROME, 'chromium', 'chromium-browser', 'google-chrome', 'google-chrome-stable']
  .find(c => c && spawnSync(c, ['--version'], { stdio: 'ignore' }).status === 0);
if (!chromeName) {
  console.log('FAIL web: no Chromium found (set CHROME)');
  process.exit(1);
}

// the page, served from web/ to this machine only
const types = { '.html': 'text/html', '.js': 'text/javascript', '.mjs': 'text/javascript', '.css': 'text/css',
                '.wasm': 'application/wasm', '.png': 'image/png', '.webp': 'image/webp' };
const server = createServer((req, res) => {
  const path = join(web, decodeURIComponent(new URL(req.url, 'http://x').pathname));
  const file = existsSync(path) && statSync(path).isDirectory() ? join(path, 'index.html') : path;
  if (!file.startsWith(web) || !existsSync(file)) {
    res.writeHead(404);
    res.end();
    return;
  }
  res.writeHead(200, { 'content-type': types[extname(file)] || 'application/octet-stream' });
  res.end(readFileSync(file));
});
await new Promise(r => server.listen(0, '127.0.0.1', r));
const pageUrl = `http://127.0.0.1:${server.address().port}/?log`;

const profile = mkdtempSync(join(tmpdir(), 'lopan-web-test-'));
const chrome = spawn(chromeName, ['--headless=new', '--no-sandbox', '--enable-unsafe-swiftshader', '--remote-debugging-port=0',
                                  `--user-data-dir=${profile}`, `--window-size=${WIDTH},${HEIGHT}`, 'about:blank'],
                     { stdio: ['ignore', 'ignore', 'pipe'] });

function cleanup() {
  chrome.kill('SIGKILL');
  server.close();
  try { rmSync(profile, { recursive: true, force: true }); } catch {}
}

const sleep = ms => new Promise(r => setTimeout(r, ms));

// Chromium says on stderr where its debugger listens
const debuggerUrl = await new Promise((res, rej) => {
  let said = '';
  chrome.stderr.on('data', d => {
    said += d;
    const m = /DevTools listening on (ws:\/\/\S+)/.exec(said);
    if (m) res(m[1]);
  });
  setTimeout(() => rej(new Error('Chromium did not start')), 20000);
}).catch(e => fail(e.message));
const port = new URL(debuggerUrl).port;

let target;
for (let i = 0; i < 50 && !target; i++) {
  await sleep(100);
  try { target = (await (await fetch(`http://127.0.0.1:${port}/json`)).json()).find(t => t.type === 'page'); } catch {}
}
if (!target) await fail('Chromium has no page');

const ws = new WebSocket(target.webSocketDebuggerUrl);
await new Promise(r => ws.onopen = r);
let lastId = 0;
const waiting = new Map();
const said = [];      // what the page wrote to its console
ws.onmessage = m => {
  const d = JSON.parse(m.data);
  if (d.id && waiting.has(d.id)) {
    waiting.get(d.id)(d);
    waiting.delete(d.id);
  } else if (d.method === 'Runtime.consoleAPICalled') {
    said.push(d.params.args.map(a => a.value ?? a.description ?? '').join(' '));
  }
};

function send(method, params = {}, ms = 10000) {
  return new Promise((res, rej) => {
    const id = ++lastId;
    waiting.set(id, res);
    ws.send(JSON.stringify({ id, method, params }));
    setTimeout(() => {
      if (!waiting.has(id)) return;
      waiting.delete(id);
      rej(new Error(`the page did not answer ${method} in ${ms} ms`));
    }, ms);
  });
}

async function evaluate(expression, ms) {
  const r = await send('Runtime.evaluate', { expression, awaitPromise: true, returnByValue: true }, ms);
  return r.result.result.value;
}

async function click(x, y) {
  await send('Input.dispatchMouseEvent', { type: 'mouseMoved', x, y });
  await send('Input.dispatchMouseEvent', { type: 'mousePressed', x, y, button: 'left', clickCount: 1 });
  await send('Input.dispatchMouseEvent', { type: 'mouseReleased', x, y, button: 'left', clickCount: 1 });
}

// what must hold after anything done: lopan has not stopped, and the page draws
async function stillRuns(after) {
  const fatal = said.find(s => s.startsWith('fatal: '));
  if (fatal) await fail(`after ${after}, lopan stopped: ${fatal}`);
  const shown = await evaluate("document.getElementById('fatal').hidden ? '' : document.getElementById('fatal').textContent");
  if (shown) await fail(`after ${after}, the page says: ${shown}`);
  await evaluate('new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)))', 5000)
    .catch(() => fail(`after ${after}, no frame in five seconds`));
}

// lopan says in the console when it has run a layer, the first time it is asked for
async function ranSince(before, name) {
  for (let i = 0; i < 30; i++) {
    await sleep(100);
    if (said.slice(before).some(s => s.startsWith(`layer ${name} `))) return true;
    if (said.some(s => s.startsWith('fatal: '))) return false;
  }
  return false;
}

// The first layer's row: clicks down the panel until lopan runs it. A row of lines met on the way is clicked
// twice, on and off, as the rows are twice as tall as the step.
async function findRows() {
  for (let y = PANEL_TOP; y < PANEL_END; y += ROW_PITCH / 2) {
    const before = said.length;
    await click(ROW_X, y);
    if (await ranSince(before, LAYERS[0])) {
      LAYERS.forEach((name, i) => rowOf[name] = y + i * ROW_PITCH);
      return;
    }
    await stillRuns('a click in the lines panel');
  }
  await fail(`the layer ${LAYERS[0]} was not found in the lines panel`);
}

// a click on a layer's row; first: lopan must say that it ran it
async function layer(name, first) {
  const before = said.length;
  await click(ROW_X, rowOf[name]);
  if (first && !await ranSince(before, name)) {
    await stillRuns(`a click on the layer ${name}`);
    await fail(`the layer ${name} was not run (a row of the lines panel moved?)`);
  }
  await sleep(300);
  await stillRuns(`the layer ${name}`);
}

function filesUnder(dir) {
  const out = [];
  for (const name of readdirSync(dir).sort()) {
    const path = join(dir, name);
    if (statSync(path).isDirectory()) out.push(...filesUnder(path));
    else out.push(path);
  }
  return out;
}

try {
  await send('Runtime.enable');
  await send('Page.enable');
  await send('DOM.enable');
  await send('Page.navigate', { url: pageUrl });
  await sleep(1500);

  // the links to the page's own sections lead there, and are not taken for a repository
  const sections = await evaluate("[...document.querySelectorAll('a[href^=\"#\"]')].map(a => a.getAttribute('href')).filter(h => h.length > 1 && !h.includes('/'))");
  if (!sections.length) await fail('the page has no links to its sections');
  for (const to of sections) {
    await evaluate(`document.querySelector('a[href="${to}"]').click()`);
    await sleep(200);
    const wrong = await evaluate(`document.querySelector('${to}') ? document.getElementById('error').textContent : 'there is no such section'`);
    if (wrong) await fail(`the link to ${to}: ${wrong}`);
  }

  // the folder, as if picked: the files go into the page's own field for it. A field for folders takes none
  // from a debugger, so for the length of the test it is one for files; the page reads them the same way.
  await evaluate("document.getElementById('folder').removeAttribute('webkitdirectory')");
  const doc = await send('DOM.getDocument');
  const field = await send('DOM.querySelector', { nodeId: doc.result.root.nodeId, selector: '#folder' });
  const given = await send('DOM.setFileInputFiles', { nodeId: field.result.nodeId, files: filesUnder(project) });
  if (given.error) await fail('the folder was not taken: ' + given.error.message);

  // the map is up when the page has put its progress away
  let up = false;
  for (let i = 0; i < 150 && !up; i++) {
    await sleep(100);
    up = await evaluate("!document.getElementById('map').hidden && document.getElementById('progress').hidden");
  }
  if (!up) {
    const state = await evaluate("document.getElementById('folder').files.length + ' files in the field, at ' + location.hash + ', the page says: ' + document.getElementById('error').textContent + ' / ' + document.getElementById('stage').textContent");
    await fail('no map in a minute: ' + state + ' ' + said.slice(-3).join(' | '));
  }
  await sleep(2000);
  await stillRuns('the map came');

  // a page that embeds lopan talks to the map (Module.lopanTell): it goes to the place, and says that one is selected
  await evaluate("window.selectedNow = ''; window.addEventListener('lopan-select', e => { window.selectedNow = e.detail.id; })");
  const place = await evaluate("Module.FS.readFile('/tmp/lopan-places', { encoding: 'utf8' }).split('\\n').map(l => l.split('\\t')).find(f => f[1] === 'file')[0]");
  await evaluate(`Module.lopanTell('focus', ${JSON.stringify(place)}, '', 'the page')`);
  let selected = '';
  for (let i = 0; i < 50 && selected !== place; i++) {
    await sleep(100);
    selected = await evaluate('window.selectedNow');
  }
  if (selected !== place) await fail(`the page told the map to go to ${place}, and it did not (selected: ${selected || 'nothing'})`);
  await stillRuns('the page told the map something');

  await findRows();                               // the first layer, run
  await click(600, 450);                          // a place selected
  await sleep(1000);
  for (let i = 0; i < 2; i++) {                   // and zoomed into: its files open, their texts read
    await send('Input.dispatchMouseEvent', { type: 'mouseWheel', x: 600, y: 450, deltaX: 0, deltaY: -300 });
    await sleep(1000);
  }
  await stillRuns('a zoom');

  await layer(LAYERS[1], true);                   // where it stopped: a layer first asked for after a zoom
  await layer(LAYERS[2], true);
  for (let round = 0; round < 3; round++)
    for (const name of LAYERS)
      await layer(name, false);

  const held = Math.round(await evaluate('wasmMemory.buffer.byteLength') / (1024 * 1024));
  if (!(held > 0)) await fail('could not read how much memory the page holds');
  if (held > BUDGET_MB) await fail(`the page holds ${held} MB, over the budget of ${BUDGET_MB} MB: see wasm/arena_wasm.c`);
  console.log(`web: a map of ${project}, every layer run, then three times round, ${held} MB held (budget ${BUDGET_MB}): passed`);
} catch (e) {
  await fail(e.message);
}
cleanup();
process.exit(0);
