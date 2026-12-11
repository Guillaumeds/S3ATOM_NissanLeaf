// Leaf Logger Worker (leaf.briefbudget.com): status reports from the CoreS3 SE in D1, JSON API, status page.
//   POST /api/ingest   report from the logger (JSON, <= 16 KB). No key: the firmware is public, so a key in it
//                      would be too; the endpoint only stores small JSON reports and drops anything else.
//   GET  /api/live     latest report + its age
//   GET  /api/status   reports, newest first: ?since=<unix s>&limit=<1..2000>
// Reports older than RETAIN_DAYS are deleted by the daily cron.
// The ingest reply carries "update": true when the published firmware (GitHub Pages manifest) differs from
// the version in the report; the logger then checks for the update at once instead of within 5 minutes.

const RETAIN_DAYS = 90;
const MAX_BODY = 16384;
const MANIFEST_URL = 'https://guillaumeds.github.io/S3ATOM_NissanLeaf/firmware/manifest.json';

let manifestCache = { at: 0, version: null };
async function publishedVersion() {
  if (Date.now() - manifestCache.at < 30000) return manifestCache.version;
  try {
    const res = await fetch(`${MANIFEST_URL}?t=${Date.now()}`, { cf: { cacheTtl: 0 } });
    if (res.ok) {
      const m = await res.json();
      if (typeof m.version === 'string') manifestCache = { at: Date.now(), version: m.version };
    }
  } catch (_) { /* keep the cached value */ }
  return manifestCache.version;
}

export const updateWanted = (running, published) =>
  typeof running === 'string' && typeof published === 'string' && published !== running && !running.endsWith('-dev');

const now = () => Math.floor(Date.now() / 1000);
const json = (data, status = 200) =>
  new Response(JSON.stringify(data), {
    status,
    headers: { 'content-type': 'application/json; charset=utf-8', 'cache-control': 'no-store', 'access-control-allow-origin': '*' },
  });
const bad = (msg, status = 400) => json({ error: msg }, status);

export function parseReport(body) {
  if (typeof body !== 'string' || body.length === 0 || body.length > MAX_BODY) throw new Error('bad size');
  const r = JSON.parse(body);
  if (!r || typeof r !== 'object' || Array.isArray(r)) throw new Error('not an object');
  if (typeof r.device !== 'string' || !/^[a-z0-9-]{1,32}$/.test(r.device)) throw new Error('bad device');
  return r;
}

const row = (x) => x && { id: x.id, ts: x.ts, age_s: now() - x.ts, device: x.device, fw: x.fw, ...JSON.parse(x.data) };

async function api(req, env, url) {
  const p = url.pathname;
  if (p === '/api/ingest' && req.method === 'POST') {
    let r;
    try { r = parseReport(await req.text()); } catch (e) { return bad(String(e.message || e)); }
    await env.DB.prepare('INSERT INTO status (ts, device, fw, data) VALUES (?, ?, ?, ?)')
      .bind(now(), r.device, typeof r.fw === 'string' ? r.fw.slice(0, 40) : null, JSON.stringify(r)).run();
    const latest = await publishedVersion();
    return json({ ok: true, ts: now(), latest, update: updateWanted(r.fw, latest) });
  }
  if (p === '/api/live' && req.method === 'GET') {
    const x = await env.DB.prepare('SELECT * FROM status ORDER BY id DESC LIMIT 1').first();
    return x ? json(row(x)) : json({ error: 'no reports yet' }, 404);
  }
  if (p === '/api/status' && req.method === 'GET') {
    const since = Number(url.searchParams.get('since') || 0) || 0;
    const limit = Math.min(2000, Math.max(1, Number(url.searchParams.get('limit') || 200) || 200));
    const { results } = await env.DB.prepare('SELECT * FROM status WHERE ts >= ? ORDER BY id DESC LIMIT ?').bind(since, limit).all();
    return json(results.map(row));
  }
  return bad('not found', 404);
}

export default {
  async fetch(req, env) {
    const url = new URL(req.url);
    try {
      if (url.pathname.startsWith('/api/')) return await api(req, env, url);
      return env.ASSETS.fetch(req);
    } catch (e) {
      return bad(String(e.message || e), 500);
    }
  },
  async scheduled(_ev, env) {
    await env.DB.prepare('DELETE FROM status WHERE ts < ?').bind(now() - RETAIN_DAYS * 86400).run();
  },
};
