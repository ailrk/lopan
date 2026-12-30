// The page: a first screen to choose a project, then lopan itself (the
// desktop program compiled to WebAssembly by ../wasm/, in lopan/) on the files.
//
// A project is fetched here (source.js), written into lopan's own file
// system and opened by its main(), as the program would open a directory.
// lopan runs once per page: another project is another page load.

import { parseRepo, fromGitHub, fromFiles, filesFromDrop, SourceError } from './source.js';

const $ = id => document.getElementById(id);
const esc = t => String(t).replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));

function progress(stage, part, detail) {
  $('progress').hidden = false;
  $('stage').textContent = stage;
  if (part != null) $('fill').style.width = Math.round(part * 100) + '%';
  $('detail').textContent = detail || '';
}

/* ---- the first page ---- */

function showHome(error) {
  $('map').hidden = true; $('progress').hidden = true; $('home').hidden = false;
  $('error').hidden = !error; $('error').textContent = error || '';
  showRecents();
  document.title = 'lopan';
}
function recents() { try { return JSON.parse(localStorage.getItem('lopan-web-recent') || '[]'); } catch { return []; } }
function remember(route) {
  if (route === 'folder') return;
  try { localStorage.setItem('lopan-web-recent', JSON.stringify([route, ...recents().filter(r => r !== route)].slice(0, 6))); } catch {}
}
// lopan's last words, over the map it can no longer draw
function showFatal(why) {
  const box = $('fatal');
  box.querySelector('p').textContent = `lopan has stopped: ${why}.`;
  box.hidden = false;
}

// what of the project is not on the map: said beside its name for as long as the map stands, or what
// a search doesn't find would be taken for not there
function showMissing(source, unread) {
  const n = k => k.toLocaleString('en');
  const said = [];
  if (source.partial) said.push(`GitHub listed only a part of this repository: ${n(source.files.length)} files are on the map.`);
  else if (source.lost) said.push(`${n(source.files.length)} of ${n(source.total)} files are on the map.`);
  else if (source.total > source.files.length) said.push(`${n(source.total - source.files.length)} files without text (pictures, archives) are not on the map.`);
  if (unread) said.push(`${n(unread)} ${unread == 1 ? 'file is' : 'files are'} here without ${unread == 1 ? 'its' : 'their'} text.`);
  $('missing').hidden = !said.length;
  $('missing').querySelector('b').hidden = !(source.partial || source.lost || unread);
  $('missing').querySelector('span').textContent = said.join(' ');
}

// the first map somebody sees here: what to do with it, until they do
function showHint() {
  try { if (localStorage.getItem('lopan-web-clicked')) return; } catch {}
  $('hint').hidden = false;
  $('canvas').addEventListener('click', () => {
    $('hint').hidden = true;
    try { localStorage.setItem('lopan-web-clicked', '1'); } catch {}
  }, { once: true });
}

function showRecents() {
  const list = recents();
  $('recent').hidden = !list.length;
  $('recent').innerHTML = 'Recently: ' + list.map(r => `<a href="#${esc(r)}">${esc(r)}</a>`).join(', ');
}

/* ---- lopan ---- */

// which build: asked first thing, never from a cache, and every file of the
// module is fetched under it (?v=HASH), so a cached lopan.js never meets a
// newer lopan.wasm. The table of which grammar reads which files comes with it.
let build = '';
const version = fetch('lopan/lopan.version', { cache: 'no-store' })
  .then(r => r.ok ? r.text() : '').catch(() => '')
  .then(v => (build = v.trim() ? '?v=' + v.trim() : ''));
const grammarOf = version
  .then(b => fetch('lopan/frontends' + b)).then(r => r.ok ? r.text() : '').catch(() => '')
  .then(text => {
    const byExt = {};
    for (const line of text.split('\n')) {
      const w = line.trim().split(/\s+/), at = w.indexOf('lopan-ts');
      if (w[0] && !w[0].startsWith('#') && at > 0 && w[at + 1]) byExt[w[0]] = w[at + 1];
    }
    return byExt;
  });

// someone about to open a project: lopan starts coming while they type
let warmed = false;
function warm() {
  if (warmed) return;
  warmed = true;
  version.then(b => { for (const f of ['lopan.js', 'lopan.wasm', 'lopan.data']) fetch('lopan/' + f + b).catch(() => {}); });
}

// lopan's module, started as soon as a project is chosen: it downloads and
// compiles while the files are read. Then the grammars the project needs,
// fetched as soon as the list of files says which; then the files.
function startLopan() {
  let haveGrammars, haveFiles;
  const grammars = new Promise(r => haveGrammars = r), files = new Promise(r => haveFiles = r);
  const wantsCjk = /^(zh|ja|ko)/i.test(navigator.language || '');
  const cjkFont = !wantsCjk ? Promise.resolve(null)
    : version.then(b => fetch('lopan/fallback.ttc' + b)).then(r => r.ok ? r.arrayBuffer() : null).catch(() => null);
  window.Module = {
    canvas: $('canvas'),
    noInitialRun: true,
    locateFile: f => 'lopan/' + f + build,
    preRun: [() => {
      const ENV = Module.ENV;
      ENV.LOPAN_HOME = '/lang';
      ENV.HOME = '/home/web';
      ENV.XDG_CACHE_HOME = '/home/web/.cache';
      ENV.XDG_STATE_HOME = '/home/web/.state';
      ENV.XDG_CONFIG_HOME = '/home/web/.config';
      // the browser's language, as the system's: zh-CN is zh_CN (lang/i18n has a file per language)
      ENV.LANG = (navigator.language || 'en').replace('-', '_') + '.UTF-8';
      if (location.search.includes('log')) ENV.LOPAN_DEBUG = '1';
    }],
    onRuntimeInitialized: async () => {
      const FS = Module.FS;
      // each grammar is a module of its own, compiled here as it is handed
      // over; lopan-ts opens it as /lang/NAME.so (lang/frontends says which is whose)
      for (const [g, bytes] of await grammars) {
        const ok = bytes && await new Promise(done =>
          FS.createPreloadedFile('/lang', g + '.so', new Uint8Array(bytes), true, false, () => done(true), () => done(false)));
        if (!ok) console.warn('lopan: no grammar for ' + g + ': its files show as text');
      }
      // a font with their characters, for Chinese, Japanese and Korean readers (the module has none: it is big)
      const cjk = await cjkFont;
      if (cjk) FS.writeFile('/lang/fonts/fallback.ttc', new Uint8Array(cjk));
      const { source, texts, unread } = await files;
      progress('Mapping', 0.95, `${texts.filter(t => t != null).length} files`);
      const dir = '/work/' + (source.name || 'project').replace(/[^\w.-]/g, '_');
      source.files.forEach((f, i) => {
        const path = dir + '/' + f.path;
        FS.mkdirTree(path.slice(0, path.lastIndexOf('/')));
        FS.writeFile(path, texts[i] != null ? texts[i] : '');
      });
      // lopan draws its first frame, then lets the page have its turn: that is when it is ready
      $('map').hidden = false;
      $('canvas').focus();
      setTimeout(() => {
        Module.callMain([dir]);
        $('progress').hidden = true;
        showMissing(source, unread);
        showHint();
      }, 30);
    },
    print: t => console.log(t),
    printErr: t => {
      console.warn(t);
      // lopan has stopped and says why: said on the page, or the map would only stand still
      if (t.startsWith('fatal: ')) showFatal(t.slice(7));
    },
  };
  version.then(b => {
    const s = document.createElement('script');
    s.src = 'lopan/lopan.js' + b;
    s.onerror = () => showHome('lopan itself is missing from this site (lopan/lopan.js): build it with `just web`.');
    document.body.appendChild(s);
  });
  return {
    // the grammars of the languages these files are in, and no others
    grammarsFor: list => grammarOf.then(byExt => {
      const want = new Set();
      for (const f of list) { const m = /\.([^./]+)$/.exec(f.path); if (m && byExt[m[1]]) want.add(byExt[m[1]]); }
      return Promise.all([...want].map(g => fetch('lopan/grammars/' + g + '.so' + build)
        .then(r => r.ok ? r.arrayBuffer() : null).catch(() => null).then(bytes => [g, bytes])));
    }).then(haveGrammars),
    filesRead: (source, texts, unread) => haveFiles({ source, texts, unread }),
  };
}

async function load(getSource, route) {
  try {
    progress('Looking for the files', 0);
    const lopan = startLopan();
    const source = await getSource(stage => progress(stage, 0));
    if (!source.files.length) throw new SourceError('No files found.');
    remember(route);
    $('title').textContent = source.title;
    document.title = source.title + ' · lopan';
    lopan.grammarsFor(source.files);
    // read, many at a time (one connection carries them all)
    const texts = new Array(source.files.length);
    let done = 0, next = 0, unread = 0;
    const worker = async () => {
      while (next < source.files.length) {
        const i = next++;
        try { texts[i] = await source.files[i].read(); } catch { texts[i] = null; unread++; }
        if (source.files[i].over) unread++;
        done++;
        progress('Reading the files', 0.9 * done / source.files.length, `${done} of ${source.files.length}  ·  ${source.files[i].path}`);
      }
    };
    await Promise.all(Array.from({ length: 32 }, worker));
    progress('Starting lopan', 0.92);
    lopan.filesRead(source, texts, unread);
  } catch (err) {
    showHome(err instanceof SourceError ? err.message : 'Something went wrong: ' + err.message);
  }
}

/* ---- where to go ---- */

let opened = false;
function route() {
  const r = decodeURIComponent(location.hash.slice(1));
  if (opened) { location.reload(); return; }        // lopan runs once in a page
  if (!r || $(r)?.tagName === 'SECTION') { showHome(); return; }   // (a link to a part of the page itself)
  if (r === 'folder') { history.replaceState(null, '', location.pathname); showHome(); return; }
  const spec = parseRepo(r);
  if (!spec) { showHome(`"${r}" does not look like a repository. Write it as owner/repo, or paste its GitHub link.`); return; }
  opened = true;
  $('home').hidden = true;
  const token = localStorage.getItem('lopan-web-token') || '';
  load(say => fromGitHub(spec, { token, say }), r);
}

$('open').addEventListener('submit', e => {
  e.preventDefault();
  const spec = parseRepo($('repo').value);
  if (!spec) { showHome('Use owner/repo or a GitHub link.'); return; }
  location.hash = `${spec.owner}/${spec.repo}${spec.ref ? '@' + spec.ref : ''}${spec.sub ? '/' + spec.sub : ''}`;
});
$('token').value = localStorage.getItem('lopan-web-token') || '';
$('token').addEventListener('change', () => { try { localStorage.setItem('lopan-web-token', $('token').value.trim()); } catch {} });

function openFolder(list) {
  if (opened) return;
  opened = true;
  history.replaceState(null, '', '#folder');
  $('home').hidden = true;
  load(() => fromFiles(list), 'folder');
}
$('pick').addEventListener('click', () => $('folder').click());
// a hand on the form or on a sample: lopan starts coming
// (typing, not focus: the box has focus as the page opens)
$('repo').addEventListener('input', warm, { once: true });
for (const el of [$('open'), $('pick'), ...document.querySelectorAll('.try a')]) el.addEventListener('pointerenter', warm, { once: true });
$('folder').addEventListener('change', () => openFolder([...$('folder').files]));
addEventListener('dragover', e => { if (!opened) e.preventDefault(); });
addEventListener('drop', async e => {
  if (opened) return;
  e.preventDefault();
  try { openFolder(await filesFromDrop(e.dataTransfer)); } catch (err) { showHome('Could not read that: ' + err.message); }
});

addEventListener('hashchange', route);
route();
