// Where files come from: a GitHub repository, a folder on this computer,
// or a list of files served next to the page (the sample).
//
// Every source resolves to { name, title, link, total, partial, files: [{ path, size, read, over }] }
// where read() gives the text, or null for a file not worth showing as text. `total`: how many files
// there are, when that is more than `files`, and `lost` how many of those left out have a text; `partial`: there are more that were not even listed;
// `over`: a text that is not read, as there is too much of it in all.

const SKIP_DIRS = new Set(['.git', 'node_modules', 'bower_components', 'dist', 'build', 'out', 'target', '.next', '.cache',
  'coverage', '__pycache__', '.venv', 'venv', '.direnv', 'dist-newstyle', '.stack-work', 'vendor', 'third_party', '.idea', '.vscode']);
const BINARY_EXT = new Set(['png', 'jpg', 'jpeg', 'gif', 'webp', 'ico', 'bmp', 'svgz', 'pdf', 'zip', 'gz', 'tgz', 'bz2', 'xz', '7z', 'rar',
  'woff', 'woff2', 'ttf', 'otf', 'eot', 'mp3', 'mp4', 'mov', 'avi', 'wav', 'ogg', 'webm', 'wasm', 'so', 'dll', 'dylib', 'a', 'o', 'exe',
  'bin', 'dat', 'mo', 'db', 'sqlite', 'jar', 'class', 'pyc', 'lock', 'map', 'psd', 'ai', 'sketch', 'icns', 'ttc']);
export const MAX_TEXT = 512 * 1024;     // a bigger file is a box without text
export const MAX_FILES = 6000;          // more than this and the rest are left out
export const MAX_BYTES = 40 << 20;      // text fetched in all

const textsIn = (list, sizeOf) => list.reduce((n, e) => n + looksText(e.path, sizeOf(e)), 0);

// at most MAX_FILES of them, in their order: what has no text to show goes first
function fitting(list, sizeOf) {
  if (list.length <= MAX_FILES) return list;
  const text = list.filter(e => looksText(e.path, sizeOf(e))), rest = list.filter(e => !looksText(e.path, sizeOf(e)));
  const kept = new Set([...text, ...rest].slice(0, MAX_FILES));
  return list.filter(e => kept.has(e));
}

const extOf = p => { const b = p.slice(p.lastIndexOf('/') + 1), d = b.lastIndexOf('.'); return d <= 0 ? '' : b.slice(d + 1).toLowerCase(); };

export function wanted(path) {
  const parts = path.split('/');
  for (let i = 0; i < parts.length - 1; i++) if (SKIP_DIRS.has(parts[i])) return false;
  return true;
}
export function looksText(path, size) {
  if (size > MAX_TEXT) return false;
  if (BINARY_EXT.has(extOf(path))) return false;
  if (/\.min\.(js|css)$/.test(path) || /(^|\/)(package-lock\.json|yarn\.lock|pnpm-lock\.yaml|Cargo\.lock|flake\.lock)$/.test(path)) return false;
  return true;
}
const isBinaryText = t => { const n = Math.min(t.length, 8000); for (let i = 0; i < n; i++) if (t.charCodeAt(i) === 0) return true; return false; };

// "owner/repo", "owner/repo@ref", "github.com/owner/repo/tree/ref/sub/dir", ...
export function parseRepo(input) {
  let s = input.trim().replace(/^https?:\/\//, '').replace(/^(www\.)?github\.com\//, '').replace(/\.git$/, '').replace(/\/+$/, '');
  let ref = '', sub = '';
  const at = s.indexOf('@');
  if (at > 0) { ref = s.slice(at + 1); s = s.slice(0, at); }
  const parts = s.split('/');
  if (parts.length < 2 || !/^[\w.-]+$/.test(parts[0]) || !/^[\w.-]+$/.test(parts[1])) return null;
  if (parts[2] === 'tree' || parts[2] === 'blob') { if (!ref) ref = parts[3] || ''; sub = parts.slice(4).join('/'); }
  else if (parts.length > 2) sub = parts.slice(2).join('/');
  return { owner: parts[0], repo: parts[1], ref, sub };
}

class SourceError extends Error {}
export { SourceError };

async function getJson(url, token) {
  const headers = { Accept: 'application/vnd.github+json' };
  if (token && url.startsWith('https://api.github.com/')) headers.Authorization = 'Bearer ' + token;
  let res;
  try { res = await fetch(url, { headers }); } catch { throw new SourceError('Network error. Are you online?'); }
  if (res.status === 404) throw new SourceError('not-found');
  if (res.status === 403 || res.status === 429) throw new SourceError('rate-limit');
  if (!res.ok) throw new SourceError(`GitHub answered ${res.status}.`);
  return res.json();
}

// The list of files: one GitHub API call for the tree (two when the branch
// has to be looked up). When GitHub's hourly limit for anonymous use is
// spent, jsDelivr's index of the same repository is asked instead.
async function listGitHub(spec, token, say) {
  // the same repository asked again within ten minutes (a reload, going back
  // and forth) is not asked of GitHub again: its hourly allowance is small
  const key = `lopan-web-list:${spec.owner}/${spec.repo}@${spec.ref}`;
  try {
    const kept = JSON.parse(sessionStorage.getItem(key) || 'null');
    if (kept && Date.now() - kept.at < 600000) return { ...kept.listing, raw: rawOf(spec, kept.listing) };
  } catch { /* no storage, or not ours */ }
  const listing = await listFresh(spec, token, say);
  try { sessionStorage.setItem(key, JSON.stringify({ at: Date.now(), listing: { ...listing, raw: undefined } })); } catch { /* too big, or no storage */ }
  return listing;
}

// where a file's text is, for a listing (jsDelivr's when it has no commit id)
function rawOf({ owner, repo, ref }, listing) {
  if (listing.sha) return p => `https://raw.githubusercontent.com/${owner}/${repo}/${listing.sha}/${p}`;
  return p => `https://cdn.jsdelivr.net/gh/${owner}/${repo}${ref ? '@' + ref : ''}/${p}`;
}

async function listFresh({ owner, repo, ref }, token, say) {
  say('Looking up the repository');
  try {
    // HEAD is the default branch: one request, not two
    const tree = await getJson(`https://api.github.com/repos/${owner}/${repo}/git/trees/${encodeURIComponent(ref || 'HEAD')}?recursive=1`, token);
    return { ref: ref || 'HEAD', sha: tree.sha, truncated: !!tree.truncated, raw: p => `https://raw.githubusercontent.com/${owner}/${repo}/${tree.sha}/${p}`,
             entries: tree.tree.filter(e => e.type === 'blob').map(e => ({ path: e.path, size: e.size || 0 })) };
  } catch (err) {
    if (!(err instanceof SourceError) || err.message !== 'rate-limit') {
      if (err instanceof SourceError && err.message === 'not-found') throw new SourceError(`No public repository ${owner}/${repo}${ref ? ' (branch ' + ref + ')' : ''}.`);
      throw err;
    }
  }
  say('GitHub rate limit, trying jsDelivr');
  const spec = `${owner}/${repo}${ref ? '@' + ref : ''}`;
  let data;
  try { data = await getJson(`https://data.jsdelivr.com/v1/packages/gh/${spec}?structure=flat`); }
  catch { throw new SourceError('GitHub rate limit reached. Try later, or add a GitHub token (Test with a private repo?).'); }
  return { ref: ref || data.version || 'default', sha: '', truncated: false, raw: p => `https://cdn.jsdelivr.net/gh/${spec}/${p}`,
           entries: (data.files || []).map(f => ({ path: f.name.replace(/^\//, ''), size: f.size || 0 })) };
}

export async function fromGitHub(spec, { token = '', say = () => {} } = {}) {
  const listing = await listGitHub(spec, token, say);
  let entries = listing.entries.filter(e => wanted(e.path));
  if (spec.sub) {
    const prefix = spec.sub + '/';
    entries = entries.filter(e => e.path.startsWith(prefix)).map(e => ({ ...e, full: e.path, path: e.path.slice(prefix.length) }));
    if (!entries.length) throw new SourceError(`${spec.owner}/${spec.repo} has no directory ${spec.sub}.`);
  }
  const total = entries.length, texts = textsIn(entries, e => e.size);
  entries = fitting(entries, e => e.size);
  const lost = texts - textsIn(entries, e => e.size);
  let budget = MAX_BYTES;
  const files = entries.map(e => {
    const isText = looksText(e.path, e.size), text = isText && budget - e.size >= 0;
    if (text) budget -= e.size;
    return {
      path: e.path, size: e.size, over: isText && !text,
      read: !text ? async () => null : async () => {
        const res = await fetch(listing.raw((e.full || e.path).split('/').map(encodeURIComponent).join('/')));
        if (!res.ok) throw new SourceError(`not read: ${res.status}`);
        const t = await res.text();
        return isBinaryText(t) ? null : t;
      },
    };
  });
  const name = spec.sub ? spec.sub.slice(spec.sub.lastIndexOf('/') + 1) : spec.repo;
  return { name, title: `${spec.owner}/${spec.repo}${spec.sub ? '/' + spec.sub : ''}`, ref: listing.ref, total, lost, partial: !!listing.truncated,
           link: `https://github.com/${spec.owner}/${spec.repo}${listing.ref ? '/tree/' + listing.ref : ''}${spec.sub ? '/' + spec.sub : ''}`,
           blob: p => `https://github.com/${spec.owner}/${spec.repo}/blob/${listing.sha || listing.ref}/${spec.sub ? spec.sub + '/' : ''}${p}`,
           files };
}

// a folder picked or dropped: File objects with their relative paths
export function fromFiles(list) {
  let items = list.map(f => ({ file: f.file || f, path: (f.path || f.webkitRelativePath || f.name).replace(/^\//, '') }));
  if (!items.length) throw new SourceError('That folder is empty.');
  // all under one top directory: that is the project, not a level of the map
  const top = items[0].path.split('/')[0];
  const single = items.every(i => i.path.startsWith(top + '/'));
  if (single) items = items.map(i => ({ ...i, path: i.path.slice(top.length + 1) }));
  items = items.filter(i => i.path && wanted(i.path) && !i.path.split('/').some(s => s === '.git' || s === '.DS_Store'));
  const total = items.length, texts = textsIn(items, i => i.file.size);
  items = fitting(items, i => i.file.size);
  const lost = texts - textsIn(items, i => i.file.size);
  return {
    name: single ? top : 'folder', title: single ? top : 'a folder', ref: '', total, lost, partial: false, link: '', blob: null,
    files: items.map(i => ({
      path: i.path, size: i.file.size,
      read: !looksText(i.path, i.file.size) ? async () => null : async () => { const t = await i.file.text(); return isBinaryText(t) ? null : t; },
    })),
  };
}

// what a drop on the page carries: folders are walked
export async function filesFromDrop(dataTransfer) {
  const out = [];
  const walk = async (entry, prefix) => {
    if (entry.isFile) {
      const file = await new Promise((ok, no) => entry.file(ok, no));
      out.push({ file, path: prefix + entry.name });
    } else if (entry.isDirectory) {
      if (SKIP_DIRS.has(entry.name)) return;
      const reader = entry.createReader();
      for (;;) {
        const batch = await new Promise((ok, no) => reader.readEntries(ok, no));
        if (!batch.length) break;
        for (const e of batch) await walk(e, prefix + entry.name + '/');
      }
    }
  };
  const entries = [...dataTransfer.items].map(i => i.webkitGetAsEntry && i.webkitGetAsEntry()).filter(Boolean);
  for (const e of entries) await walk(e, '');
  return out;
}

// files served next to the page, listed in a JSON file: ["a/b.c", ...]
export async function fromList(url, name) {
  const base = url.slice(0, url.lastIndexOf('/') + 1);
  const res = await fetch(url);
  if (!res.ok) throw new SourceError('The sample is missing.');
  const paths = await res.json();
  return {
    name, title: name, ref: '', total: paths.length, lost: 0, partial: false, link: '', blob: null,
    files: paths.map(p => ({ path: p, size: 0, read: async () => { const r = await fetch(base + p); return r.ok ? r.text() : null; } })),
  };
}
