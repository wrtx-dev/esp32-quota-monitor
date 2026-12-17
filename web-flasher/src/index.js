// Cloudflare Worker for the ESP32-C3 online firmware flasher site.
// Serves static assets (public/), logs anonymous visits/flashes to D1, and
// provides a password-protected admin backend (statistics + flash records).
//
// Privacy: raw client IPs are never stored. Only a salted SHA-256 prefix is kept.
// Admin auth: PBKDF2-SHA256 password hash in D1 (admin_settings table); sessions
// are HttpOnly cookies signed with HMAC-SHA256 keyed by the stored hash.

const PAGE_PATHS = new Set([
  '/', '/index.html',
  '/faq/', '/faq/index.html',
  '/en/', '/en/index.html',
  '/en/faq/', '/en/faq/index.html',
]);

// Old per-feature pages folded into the home page: permanent redirects to anchors.
const OLD_REDIRECTS = {
  '/flash': '/#flash', '/flash/': '/#flash', '/flash/index.html': '/#flash',
  '/download': '/#download', '/download/': '/#download', '/download/index.html': '/#download',
  '/wiring': '/#wiring', '/wiring/': '/#wiring', '/wiring/index.html': '/#wiring',
  '/en/flash': '/en/#flash', '/en/flash/': '/en/#flash', '/en/flash/index.html': '/en/#flash',
  '/en/download': '/en/#download', '/en/download/': '/en/#download', '/en/download/index.html': '/en/#download',
  '/en/wiring': '/en/#wiring', '/en/wiring/': '/en/#wiring', '/en/wiring/index.html': '/en/#wiring',
};

const MAX_BODY_BYTES = 2048;
const SESSION_COOKIE = 'c3_admin';
const SESSION_TTL_MS = 8 * 3600 * 1000;
const PBKDF2_ITERATIONS = 100000; // Cloudflare Workers WebCrypto caps PBKDF2 at 100000 iterations

const JSON_HEADERS = {
  'Content-Type': 'application/json; charset=utf-8',
  'X-Content-Type-Options': 'nosniff',
  'Cache-Control': 'no-store',
};

const enc = new TextEncoder();

function json(data, status = 200, extra = {}) {
  return new Response(JSON.stringify(data), {
    status,
    headers: { ...JSON_HEADERS, ...extra },
  });
}

async function readJson(request) {
  const len = Number(request.headers.get('content-length') || '0');
  if (len > MAX_BODY_BYTES) return null;
  let text;
  try {
    text = await request.text();
  } catch {
    return null;
  }
  if (!text || text.length > MAX_BODY_BYTES) return null;
  try {
    const data = JSON.parse(text);
    return data && typeof data === 'object' ? data : null;
  } catch {
    return null;
  }
}

function clip(value, max) {
  if (typeof value !== 'string') return '';
  return value.slice(0, max);
}

function isBot(ua) {
  return /bot|crawler|spider|crawl|slurp|bingpreview|facebookexternalhit|embedly|quora link preview|pinterest|vkshare|w3c_validator|headlesschrome|curl\/|wget\/|python-requests|go-http-client|axios\//i.test(
    ua || ''
  );
}

function bytesToHex(u8) {
  return [...u8].map((b) => b.toString(16).padStart(2, '0')).join('');
}

function hexToBytes(hex) {
  const out = new Uint8Array(hex.length / 2);
  for (let i = 0; i < out.length; i++) out[i] = parseInt(hex.slice(i * 2, i * 2 + 2), 16);
  return out;
}

function safeEqual(a, b) {
  if (typeof a !== 'string' || typeof b !== 'string' || a.length !== b.length) return false;
  let diff = 0;
  for (let i = 0; i < a.length; i++) diff |= a.charCodeAt(i) ^ b.charCodeAt(i);
  return diff === 0;
}

async function hashIp(env, ip) {
  if (!ip) return '';
  const salt = env.IP_SALT || 'c3-flasher-v1';
  const digest = await crypto.subtle.digest('SHA-256', enc.encode(`${salt}|${ip}`));
  return [...new Uint8Array(digest)]
    .slice(0, 8)
    .map((b) => b.toString(16).padStart(2, '0'))
    .join('');
}

async function clientMeta(env, request) {
  const cf = request.cf || {};
  const ip = request.headers.get('cf-connecting-ip') || '';
  const ua = clip(request.headers.get('user-agent') || '', 256);
  return {
    country: clip(cf.country || '', 8),
    city: clip(cf.city || '', 64),
    colo: clip(cf.colo || '', 8),
    ua,
    bot: isBot(ua),
    ipHash: await hashIp(env, ip),
  };
}

async function logVisit(env, request, event, path) {
  if (!env.DB) return;
  try {
    const meta = await clientMeta(env, request);
    const referer = clip(request.headers.get('referer') || '', 256);
    await env.DB.prepare(
      `INSERT INTO visits (ts, event, path, country, city, colo, ua, referer, ip_hash, is_bot)
       VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)`
    )
      .bind(
        Date.now(),
        event,
        clip(path || '', 128),
        meta.country,
        meta.city,
        meta.colo,
        meta.ua,
        referer,
        meta.ipHash,
        meta.bot ? 1 : 0
      )
      .run();
  } catch {
    // Logging must never break the response.
  }
}

async function startFlash(env, request) {
  const body = (await readJson(request)) || {};
  if (!env.DB) return json({ ok: false, error: 'db_unavailable' }, 503);
  try {
    const meta = await clientMeta(env, request);
    const res = await env.DB.prepare(
      `INSERT INTO flashes (ts, status, firmware, chip, country, ua, ip_hash)
       VALUES (?, 'started', ?, ?, ?, ?, ?)`
    )
      .bind(
        Date.now(),
        clip(body.firmware || '', 32),
        clip(body.chip || '', 64),
        meta.country,
        meta.ua,
        meta.ipHash
      )
      .run();
    const id = res.meta && res.meta.last_row_id ? Number(res.meta.last_row_id) : null;
    return json({ ok: true, id });
  } catch {
    return json({ ok: false, error: 'db_error' }, 500);
  }
}

async function finishFlash(env, request) {
  const body = await readJson(request);
  if (!body) return json({ ok: false, error: 'bad_request' }, 400);
  if (!env.DB) return json({ ok: false, error: 'db_unavailable' }, 503);

  const status = ['success', 'failed', 'cancelled'].includes(body.status) ? body.status : 'failed';
  const firmware = clip(body.firmware || '', 32);
  const chip = clip(body.chip || '', 64);
  const error = clip(body.error || '', 240);
  let duration = Number(body.duration_ms);
  if (!Number.isFinite(duration) || duration < 0) duration = 0;
  if (duration > 3600000) duration = 3600000;
  const now = Date.now();
  const id = Number(body.id);

  try {
    if (Number.isInteger(id) && id > 0) {
      const res = await env.DB.prepare(
        `UPDATE flashes
            SET status = ?, finished_ts = ?, duration_ms = ?, error = ?,
                firmware = COALESCE(NULLIF(?, ''), firmware),
                chip = COALESCE(NULLIF(?, ''), chip)
          WHERE id = ?`
      )
        .bind(status, now, Math.round(duration), error, firmware, chip, id)
        .run();
      if (res.meta && res.meta.changes > 0) return json({ ok: true, id });
    }
    // No matching start row: record the attempt in one shot.
    const meta = await clientMeta(env, request);
    const res = await env.DB.prepare(
      `INSERT INTO flashes (ts, finished_ts, status, firmware, chip, duration_ms, error, country, ua, ip_hash)
       VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)`
    )
      .bind(now, now, status, firmware, chip, Math.round(duration), error, meta.country, meta.ua, meta.ipHash)
      .run();
    const newId = res.meta && res.meta.last_row_id ? Number(res.meta.last_row_id) : null;
    return json({ ok: true, id: newId });
  } catch {
    return json({ ok: false, error: 'db_error' }, 500);
  }
}

// ---------------------------------------------------------------------------
// Admin authentication (PBKDF2 password + HMAC-signed session cookie)
// ---------------------------------------------------------------------------

async function pbkdf2Hex(password, saltBytes, iterations) {
  const key = await crypto.subtle.importKey('raw', enc.encode(password), 'PBKDF2', false, ['deriveBits']);
  const bits = await crypto.subtle.deriveBits(
    { name: 'PBKDF2', salt: saltBytes, iterations, hash: 'SHA-256' },
    key,
    256
  );
  return bytesToHex(new Uint8Array(bits));
}

async function hashPassword(password) {
  const salt = crypto.getRandomValues(new Uint8Array(16));
  const hex = await pbkdf2Hex(password, salt, PBKDF2_ITERATIONS);
  return `pbkdf2$${PBKDF2_ITERATIONS}$${bytesToHex(salt)}$${hex}`;
}

async function verifyPassword(password, stored) {
  const parts = String(stored || '').split('$');
  if (parts.length !== 4 || parts[0] !== 'pbkdf2') return false;
  const iterations = Number(parts[1]);
  if (!Number.isInteger(iterations) || iterations < 10000 || iterations > 100000) return false;
  const salt = hexToBytes(parts[2]);
  if (!salt.length) return false;
  const hex = await pbkdf2Hex(password, salt, iterations);
  return safeEqual(hex, parts[3]);
}

async function hmacHex(keyStr, msg) {
  const key = await crypto.subtle.importKey('raw', enc.encode(keyStr), { name: 'HMAC', hash: 'SHA-256' }, false, ['sign']);
  const sig = await crypto.subtle.sign('HMAC', key, enc.encode(msg));
  return bytesToHex(new Uint8Array(sig));
}

function getCookie(request, name) {
  const header = request.headers.get('cookie') || '';
  for (const part of header.split(';')) {
    const i = part.indexOf('=');
    if (i < 0) continue;
    if (part.slice(0, i).trim() === name) return part.slice(i + 1).trim();
  }
  return '';
}

function cookieAttrs(request, maxAge) {
  const secure = new URL(request.url).protocol === 'https:' ? '; Secure' : '';
  return `HttpOnly; SameSite=Strict; Path=/; Max-Age=${maxAge}${secure}`;
}

function randomHex(bytes) {
  return bytesToHex(crypto.getRandomValues(new Uint8Array(bytes)));
}

async function sessionSecret(env) {
  const stored = await getSetting(env, 'admin_pw');
  if (!stored) return null;
  const epoch = (await getSetting(env, 'admin_epoch')) || '0';
  return `${stored}|${epoch}`;
}

async function issueSessionCookie(request, secret) {
  const exp = Date.now() + SESSION_TTL_MS;
  const sig = await hmacHex(secret, String(exp));
  return `${SESSION_COOKIE}=${exp}.${sig}; ${cookieAttrs(request, SESSION_TTL_MS / 1000)}`;
}

async function getSetting(env, key) {
  if (!env.DB) return null;
  try {
    const row = await env.DB.prepare('SELECT value FROM admin_settings WHERE key = ?').bind(key).first();
    return row ? row.value : null;
  } catch {
    return null;
  }
}

async function setSetting(env, key, value) {
  await env.DB.prepare(
    `INSERT INTO admin_settings (key, value) VALUES (?, ?)
     ON CONFLICT(key) DO UPDATE SET value = excluded.value`
  )
    .bind(key, value)
    .run();
}

async function checkAdmin(request, env) {
  const token = getCookie(request, SESSION_COOKIE);
  if (!token) return null;
  const dot = token.indexOf('.');
  if (dot <= 0) return null;
  const exp = Number(token.slice(0, dot));
  const sig = token.slice(dot + 1);
  if (!Number.isFinite(exp) || exp < Date.now()) return null;
  const secret = await sessionSecret(env);
  if (!secret) return null;
  const expect = await hmacHex(secret, String(exp));
  if (!safeEqual(sig, expect)) return null;
  return { secret };
}

async function adminSetup(request, env) {
  if (!env.DB) return json({ ok: false, error: 'db_unavailable' }, 503);
  try {
    const existing = await getSetting(env, 'admin_pw');
    if (existing) return json({ ok: false, error: 'already_initialized' }, 403);
    const body = await readJson(request);
    const next = typeof body.new_password === 'string' ? body.new_password : '';
    if (next.length < 8 || next.length > 128) {
      return json({ ok: false, error: 'weak_password' }, 400);
    }
    const newHash = await hashPassword(next);
    await setSetting(env, 'admin_pw', newHash);
    await setSetting(env, 'admin_initial', '0');
    await setSetting(env, 'admin_epoch', randomHex(12));
    const secret = await sessionSecret(env);
    const cookie = await issueSessionCookie(request, secret);
    return json({ ok: true }, 200, { 'Set-Cookie': cookie });
  } catch {
    return json({ ok: false, error: 'db_error' }, 500);
  }
}

async function adminLogin(request, env) {
  if (!env.DB) return json({ ok: false, error: 'db_unavailable' }, 503);
  const body = await readJson(request);
  const password = clip(body && body.password, 128);
  if (!password) return json({ ok: false, error: 'bad_request' }, 400);
  const stored = await getSetting(env, 'admin_pw');
  if (!stored) return json({ ok: false, error: 'admin_not_initialized' }, 503);
  const ok = await verifyPassword(password, stored);
  if (!ok) return json({ ok: false, error: 'invalid_password' }, 401);
  const initial = await getSetting(env, 'admin_initial');
  const secret = await sessionSecret(env);
  const cookie = await issueSessionCookie(request, secret);
  return json({ ok: true, must_reset: initial === '1' }, 200, { 'Set-Cookie': cookie });
}

async function adminSetPassword(request, env) {
  const session = await checkAdmin(request, env);
  if (!session) return json({ ok: false, error: 'unauthorized' }, 401);
  const body = await readJson(request);
  const next = typeof body.new_password === 'string' ? body.new_password : '';
  if (next.length < 8 || next.length > 128) {
    return json({ ok: false, error: 'weak_password' }, 400);
  }
  try {
    const newHash = await hashPassword(next);
    await setSetting(env, 'admin_pw', newHash);
    await setSetting(env, 'admin_initial', '0');
    // Rotate the session epoch so every older cookie becomes invalid.
    await setSetting(env, 'admin_epoch', randomHex(12));
    const secret = await sessionSecret(env);
    const cookie = await issueSessionCookie(request, secret);
    return json({ ok: true }, 200, { 'Set-Cookie': cookie });
  } catch {
    return json({ ok: false, error: 'db_error' }, 500);
  }
}

async function adminLogout(request, env) {
  try {
    if (env.DB) await setSetting(env, 'admin_epoch', randomHex(12));
  } catch {
    /* clearing the cookie below is still useful */
  }
  return new Response(null, {
    status: 204,
    headers: {
      'Cache-Control': 'no-store',
      'Set-Cookie': `${SESSION_COOKIE}=; ${cookieAttrs(request, 0)}`,
    },
  });
}

async function adminData(request, env) {
  if (!env.DB) return json({ ok: false, error: 'db_unavailable' }, 503);
  try {
    // Fresh deployment: no admin password yet -> the admin page offers first-run setup.
    const stored = await getSetting(env, 'admin_pw');
    if (!stored) return json({ ok: true, needs_setup: true });
    const session = await checkAdmin(request, env);
    if (!session) return json({ ok: false, error: 'unauthorized' }, 401);
    const initial = await getSetting(env, 'admin_initial');
    if (initial === '1') return json({ ok: true, must_reset: true });

    const [viewsRes, dlRes, clickRes, flashRes, recentFlash, recentVisit] = await env.DB.batch([
      env.DB.prepare(
        `SELECT COUNT(*) AS views,
                COUNT(DISTINCT CASE WHEN ip_hash != '' THEN ip_hash END) AS visitors
           FROM visits WHERE event = 'pageview' AND is_bot = 0`
      ),
      env.DB.prepare(`SELECT COUNT(*) AS c FROM visits WHERE event = 'download' AND is_bot = 0`),
      env.DB.prepare(`SELECT COUNT(*) AS c FROM visits WHERE event = 'flash_click' AND is_bot = 0`),
      env.DB.prepare(
        `SELECT COUNT(*) AS total,
                COALESCE(SUM(CASE WHEN status = 'success' THEN 1 ELSE 0 END), 0) AS success,
                COALESCE(SUM(CASE WHEN status = 'failed' THEN 1 ELSE 0 END), 0) AS failed,
                COALESCE(SUM(CASE WHEN status = 'cancelled' THEN 1 ELSE 0 END), 0) AS cancelled,
                COALESCE(SUM(CASE WHEN status = 'started' THEN 1 ELSE 0 END), 0) AS started
           FROM flashes`
      ),
      env.DB.prepare(
        `SELECT ts, finished_ts, status, firmware, chip, duration_ms, error, country
           FROM flashes WHERE status IN ('success', 'failed', 'cancelled')
          ORDER BY ts DESC LIMIT 25`
      ),
      env.DB.prepare(
        `SELECT ts, event, path, country, colo, ua, is_bot
           FROM visits ORDER BY ts DESC LIMIT 40`
      ),
    ]);

    const v = (viewsRes.results && viewsRes.results[0]) || {};
    const dl = (dlRes.results && dlRes.results[0]) || {};
    const fc = (clickRes.results && clickRes.results[0]) || {};
    const fl = (flashRes.results && flashRes.results[0]) || {};

    return json({
      ok: true,
      stats: {
        views: Number(v.views || 0),
        visitors: Number(v.visitors || 0),
        downloads: Number(dl.c || 0),
        flash_clicks: Number(fc.c || 0),
        flashes: {
          total: Number(fl.total || 0),
          success: Number(fl.success || 0),
          failed: Number(fl.failed || 0),
          cancelled: Number(fl.cancelled || 0),
          started: Number(fl.started || 0),
        },
      },
      flashes: (recentFlash.results || []).map((r) => ({
        ts: Number(r.ts || 0),
        finished_ts: r.finished_ts ? Number(r.finished_ts) : null,
        status: clip(r.status || '', 16),
        firmware: clip(r.firmware || '', 32),
        chip: clip(r.chip || '', 64),
        duration_ms: r.duration_ms == null ? null : Number(r.duration_ms),
        error: clip(r.error || '', 240),
        country: clip(r.country || '', 8),
      })),
      visits: (recentVisit.results || []).map((r) => ({
        ts: Number(r.ts || 0),
        event: clip(r.event || '', 24),
        path: clip(r.path || '', 128),
        country: clip(r.country || '', 8),
        colo: clip(r.colo || '', 8),
        ua: clip(r.ua || '', 160),
        is_bot: Number(r.is_bot || 0),
      })),
    });
  } catch {
    return json({ ok: false, error: 'db_error' }, 500);
  }
}

async function handleApi(request, env, path) {
  if (path === '/api/health') {
    return json({ ok: true, service: 'c3-flasher', time: Date.now() });
  }
  if (path === '/api/admin/data' && request.method === 'GET') {
    return adminData(request, env);
  }
  const postPaths = new Set([
    '/api/event', '/api/flash/start', '/api/flash/finish',
    '/api/admin/setup', '/api/admin/login', '/api/admin/password', '/api/admin/logout',
  ]);
  if (!postPaths.has(path)) {
    return json({ ok: false, error: 'not_found' }, 404);
  }
  if (request.method !== 'POST') {
    return json({ ok: false, error: 'method_not_allowed' }, 405);
  }
  if (path === '/api/event') {
    const body = await readJson(request);
    if (!body || !['download', 'flash_click'].includes(body.event)) {
      return json({ ok: false, error: 'bad_request' }, 400);
    }
    await logVisit(env, request, body.event, clip(body.path || '', 128));
    return new Response(null, { status: 204, headers: { 'Cache-Control': 'no-store' } });
  }
  if (path === '/api/flash/start') {
    return startFlash(env, request);
  }
  if (path === '/api/flash/finish') {
    return finishFlash(env, request);
  }
  if (path === '/api/admin/setup') {
    return adminSetup(request, env);
  }
  if (path === '/api/admin/login') {
    return adminLogin(request, env);
  }
  if (path === '/api/admin/password') {
    return adminSetPassword(request, env);
  }
  if (path === '/api/admin/logout') {
    return adminLogout(request, env);
  }
  return json({ ok: false, error: 'not_found' }, 404);
}

export default {
  async fetch(request, env, ctx) {
    const url = new URL(request.url);
    const path = url.pathname;

    if (path.startsWith('/api/')) {
      return handleApi(request, env, path);
    }

    // Old per-feature pages now live on the home page as anchors.
    if (request.method === 'GET' || request.method === 'HEAD') {
      const target = OLD_REDIRECTS[path];
      if (target) {
        return new Response(null, { status: 301, headers: { Location: target } });
      }
    }

    if ((request.method === 'GET' || request.method === 'HEAD') && PAGE_PATHS.has(path)) {
      ctx.waitUntil(logVisit(env, request, 'pageview', path));
      const res = await env.ASSETS.fetch(request);
      const headers = new Headers(res.headers);
      headers.set('Cache-Control', 'public, max-age=0, must-revalidate');
      return new Response(res.body, { status: res.status, headers });
    }

    return env.ASSETS.fetch(request);
  },
};
