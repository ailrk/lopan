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
  document.title = 'lopan: a map of a code base';
}
function recents() { try { return JSON.parse(localStorage.getItem('lopan-web-recent') || '[]'); } catch { return []; } }
function remember(route) {
  if (route === 'folder') return;
  try { localStorage.setItem('lopan-web-recent', JSON.stringify([route, ...recents().filter(r => r !== route)].slice(0, 6))); } catch {}
}
function showRecents() {
  const list = recents();
  $('recent').hidden = !list.length;
  $('recent').innerHTML = 'Recently: ' + list.map(r => `<a href="#${esc(r)}">${esc(r)}</a>`).join(', ');
}

/* ---- lopan ---- */

let build = '';     // ?v=HASH of lopan's files (lopan/lopan.version), so a cached lopan.js never meets a newer lopan.wasm

// the module, given the files: they go to /work/NAME, which main() opens
function runLopan(source, texts) {
  const wantsCjk = /^(zh|ja|ko)/i.test(navigator.language || '');
  let cjkFont = Promise.resolve(null);     // fetched beside the module once the build is known
  const dir = '/work/' + (source.name || 'project').replace(/[^\w.-]/g, '_');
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
      // a font with their characters, for Chinese, Japanese and Korean readers (the module has none: it is big)
      const cjk = await cjkFont;
      if (cjk) FS.writeFile('/lang/fonts/fallback.ttc', new Uint8Array(cjk));
      // the grammars of the languages the project has, and no others: each is a
      // module of its own (lopan/grammars/NAME.so), compiled here while it comes,
      // which lopan-ts then opens as /lang/NAME.so (lang/frontends says which is whose)
      const byExt = {};
      for (const line of FS.readFile('/lang/frontends', { encoding: 'utf8' }).split('\n')) {
        const w = line.trim().split(/\s+/), at = w.indexOf('lopan-ts');
        if (w[0] && !w[0].startsWith('#') && at > 0 && w[at + 1]) byExt[w[0]] = w[at + 1];
      }
      const want = new Set();
      for (const f of source.files) { const m = /\.([^./]+)$/.exec(f.path); if (m && byExt[m[1]]) want.add(byExt[m[1]]); }
      if (want.size) progress('Fetching the grammars', 0.91, [...want].join(', '));
      await Promise.all([...want].map(g => new Promise(done => {
        FS.createPreloadedFile('/lang', g + '.so', 'lopan/grammars/' + g + '.so' + build, true, false, done,
                               () => { console.warn('lopan: no grammar for ' + g + ': its files show as text'); done(); });
      })));
      progress('Mapping', 0.92, `${texts.filter(t => t != null).length} files`);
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
      }, 30);
    },
    print: t => console.log(t),
    printErr: t => console.warn(t),
  };
  // which build: asked every time (never from a cache), and every file of the module is fetched under it
  fetch('lopan/lopan.version', { cache: 'no-store' })
    .then(r => r.ok ? r.text() : '').catch(() => '')
    .then(v => {
      build = v.trim() ? '?v=' + v.trim() : '';
      if (wantsCjk) cjkFont = fetch('lopan/fallback.ttc' + build).then(r => r.ok ? r.arrayBuffer() : null).catch(() => null);
      const s = document.createElement('script');
      s.src = 'lopan/lopan.js' + build;
      s.onerror = () => showHome('lopan itself is missing from this site (lopan/lopan.js): build it with `just web`.');
      document.body.appendChild(s);
    });
}

async function load(getSource, route) {
  try {
    progress('Looking for the files', 0);
    const source = await getSource(stage => progress(stage, 0));
    if (!source.files.length) throw new SourceError('There are no files to map there.');
    remember(route);
    $('title').textContent = source.title;
    document.title = source.title + ' · lopan';
    // read, a dozen at a time
    const texts = new Array(source.files.length);
    let done = 0, next = 0;
    const worker = async () => {
      while (next < source.files.length) {
        const i = next++;
        try { texts[i] = await source.files[i].read(); } catch { texts[i] = null; }
        done++;
        progress('Reading the files', 0.9 * done / source.files.length, `${done} of ${source.files.length}  ·  ${source.files[i].path}`);
      }
    };
    await Promise.all(Array.from({ length: 12 }, worker));
    progress('Starting lopan', 0.9);
    runLopan(source, texts);
  } catch (err) {
    showHome(err instanceof SourceError ? err.message : 'Something went wrong: ' + err.message);
  }
}

/* ---- where to go ---- */

let opened = false;
function route() {
  const r = decodeURIComponent(location.hash.slice(1));
  if (opened) { location.reload(); return; }        // lopan runs once in a page
  if (!r) { showHome(); return; }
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
  if (!spec) { showHome('Write it as owner/repo, or paste its GitHub link.'); return; }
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
$('folder').addEventListener('change', () => openFolder([...$('folder').files]));
addEventListener('dragover', e => { if (!opened) e.preventDefault(); });
addEventListener('drop', async e => {
  if (opened) return;
  e.preventDefault();
  try { openFolder(await filesFromDrop(e.dataTransfer)); } catch (err) { showHome('That could not be read: ' + err.message); }
});

addEventListener('hashchange', route);
route();
