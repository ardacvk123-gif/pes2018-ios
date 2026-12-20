// PES 2018 iOS launcher: anonymous counters (hearts and players).
// Cloudflare Worker with a D1 database bound as DB (schema.sql).
// The app sends only a random id it made itself (no name, no Apple id).
//
//   GET  /stats            -> { hearts, players, today }
//   POST /open  {"id":..}  -> counts this device once ever and once a day
//   POST /heart {"id":..}  -> one heart per device
//   POST /key {"key":..,"device":..,"name":..} -> { ok, reason?, max? }
//        whether a launcher key may play on this device: refused when the owner
//        revoked it (keys.revoked = 1) or it is already on max_devices other devices.
const ID = /^[0-9a-f]{32}$/;
const DEFAULT_MAX_DEVICES = 2;
//   GET  /chat?after=<id>  -> { messages: [{ id, name, text, at, image }] } (the last 60 when after=0)
//   POST /chat {"device":..,"name":..,"text":..,"image"?: base64 JPEG} -> { ok, reason? }
//        one message every 3 s per device, one photo every 30 s; chat_bans blocks a device;
//        chat.hidden hides one (and its photo).
//   GET  /chat/img?id=<n>  -> the JPEG stored as chat_images.id = n
//   POST /ping {"id":..}   -> { online }  the app sends this every minute while it is open
//        (launcher or in a match); online = devices heard from in the last 2 minutes.
//        GET /chat also returns online.
const ONLINE_WINDOW = 120000;
const MAX_IMAGE = 300 * 1024;
const IMAGE_EVERY = 30000;

async function readChat(db, url) {
  const after = Math.max(0, parseInt(url.searchParams.get("after") || "0", 10) || 0);
  const rows = after
    ? await db.prepare("SELECT id, name, text, at, image FROM chat WHERE id > ? AND hidden = 0 ORDER BY id LIMIT 100").bind(after).all()
    : await db.prepare("SELECT * FROM (SELECT id, name, text, at, image FROM chat WHERE hidden = 0 ORDER BY id DESC LIMIT 60) ORDER BY id").all();
  return json({ messages: rows.results, online: await online(db) });
}

async function online(db) {
  const r = await db.prepare("SELECT COUNT(*) AS n FROM presence WHERE at > ?").bind(Date.now() - ONLINE_WINDOW).first();
  return r ? r.n : 0;
}

async function ping(db, body) {
  const id = typeof body.id === "string" ? body.id.toLowerCase() : "";
  if (!ID.test(id)) return json({ error: "bad id" }, 400);
  const now = Date.now();
  await db.batch([
    db.prepare("INSERT INTO presence (id, at) VALUES (?, ?) ON CONFLICT(id) DO UPDATE SET at = excluded.at").bind(id, now),
    db.prepare("DELETE FROM presence WHERE at < ?").bind(now - 86400000),
  ]);
  return json({ online: await online(db) });
}

async function readImage(db, url) {
  const id = parseInt(url.searchParams.get("id") || "0", 10) || 0;
  const row = id && await db.prepare(
    "SELECT i.data AS data FROM chat_images i JOIN chat c ON c.image = i.id WHERE i.id = ? AND c.hidden = 0").bind(id).first();
  if (!row || !row.data) return json({ error: "not found" }, 404);
  return new Response(new Uint8Array(row.data), {
    headers: { "content-type": "image/jpeg", "cache-control": "public, max-age=31536000, immutable" },
  });
}

function decodeImage(b64) {
  if (typeof b64 !== "string" || !b64) return null;
  if (b64.length > Math.ceil(MAX_IMAGE / 3) * 4 + 8) return "big";
  let bin;
  try { bin = atob(b64); } catch { return "bad"; }
  const bytes = new Uint8Array(bin.length);
  for (let i = 0; i < bin.length; i++) bytes[i] = bin.charCodeAt(i);
  if (bytes.length < 4 || bytes[0] !== 0xff || bytes[1] !== 0xd8) return "bad";   // JPEG only
  return bytes;
}

async function postChat(db, body) {
  const device = typeof body.device === "string" ? body.device.toLowerCase() : "";
  const name = typeof body.name === "string" ? body.name.trim().slice(0, 20) : "";
  const text = typeof body.text === "string" ? body.text.trim().slice(0, 200) : "";
  const image = decodeImage(body.image);
  if (image === "big") return json({ ok: false, reason: "big" }, 413);
  if (image === "bad") return json({ ok: false, reason: "bad" }, 400);
  if (!ID.test(device) || name.length < 2 || (!text && !image)) return json({ ok: false, reason: "bad" }, 400);
  if (await db.prepare("SELECT 1 AS y FROM chat_bans WHERE device = ?").bind(device).first())
    return json({ ok: false, reason: "banned" });
  const now = Date.now();
  const last = await db.prepare("SELECT MAX(at) AS t FROM chat WHERE device = ?").bind(device).first();
  if (last && last.t && now - last.t < 3000) return json({ ok: false, reason: "slow" });
  let imageId = null;
  if (image) {
    const li = await db.prepare("SELECT MAX(at) AS t FROM chat WHERE device = ? AND image IS NOT NULL").bind(device).first();
    if (li && li.t && now - li.t < IMAGE_EVERY) return json({ ok: false, reason: "slow_image" });
    const r = await db.prepare("INSERT INTO chat_images (data, at) VALUES (?, ?)").bind(image, now).run();
    imageId = r.meta.last_row_id;
  }
  await db.prepare("INSERT INTO chat (device, name, text, at, hidden, image) VALUES (?, ?, ?, ?, 0, ?)")
    .bind(device, name, text, now, imageId).run();
  return json({ ok: true });
}

async function checkKey(db, body) {
  const key = typeof body.key === "string" ? body.key.toLowerCase() : "";
  const device = typeof body.device === "string" ? body.device.toLowerCase() : "";
  const name = typeof body.name === "string" ? body.name.slice(0, 80) : "";
  if (!ID.test(key) || !ID.test(device)) return json({ error: "bad id" }, 400);
  const now = Date.now();
  await db.prepare("INSERT OR IGNORE INTO keys (id, name, revoked, max_devices, first) VALUES (?, ?, 0, ?, ?)")
    .bind(key, name, DEFAULT_MAX_DEVICES, now).run();
  const k = await db.prepare("SELECT revoked, max_devices FROM keys WHERE id = ?").bind(key).first();
  if (k.revoked) return json({ ok: false, reason: "revoked" });
  const known = await db.prepare("SELECT 1 AS y FROM key_devices WHERE key = ? AND device = ?").bind(key, device).first();
  if (!known) {
    const c = await db.prepare("SELECT COUNT(*) AS n FROM key_devices WHERE key = ?").bind(key).first();
    if (c.n >= k.max_devices) return json({ ok: false, reason: "devices", max: k.max_devices });
    await db.prepare("INSERT OR IGNORE INTO key_devices (key, device, first, last) VALUES (?, ?, ?, ?)")
      .bind(key, device, now, now).run();
  } else {
    await db.prepare("UPDATE key_devices SET last = ? WHERE key = ? AND device = ?").bind(now, key, device).run();
  }
  return json({ ok: true });
}

async function stats(db) {
  const today = new Date().toISOString().slice(0, 10);
  const [h, p, t] = await db.batch([
    db.prepare("SELECT COUNT(*) AS n FROM hearts"),
    db.prepare("SELECT COUNT(*) AS n FROM devices"),
    db.prepare("SELECT COUNT(*) AS n FROM opens WHERE day = ?").bind(today),
  ]);
  return { hearts: h.results[0].n, players: p.results[0].n, today: t.results[0].n };
}

function json(body, status = 200) {
  return new Response(JSON.stringify(body), {
    status,
    headers: { "content-type": "application/json", "cache-control": "no-store" },
  });
}

export default {
  async fetch(request, env) {
    const { pathname } = new URL(request.url);
    try {
      if (request.method === "GET" && pathname === "/stats") return json(await stats(env.DB));
      if (request.method === "GET" && pathname === "/chat/img") return await readImage(env.DB, new URL(request.url));
      if (request.method === "GET" && pathname === "/chat") return await readChat(env.DB, new URL(request.url));
      if (request.method === "POST" && pathname === "/chat")
        return await postChat(env.DB, await request.json().catch(() => ({})));
      if (request.method === "POST" && pathname === "/ping")
        return await ping(env.DB, await request.json().catch(() => ({})));
      if (request.method === "POST" && pathname === "/key")
        return await checkKey(env.DB, await request.json().catch(() => ({})));
      if (request.method === "POST" && (pathname === "/open" || pathname === "/heart")) {
        const body = await request.json().catch(() => ({}));
        const id = typeof body.id === "string" ? body.id.toLowerCase() : "";
        if (!ID.test(id)) return json({ error: "bad id" }, 400);
        const now = Date.now();
        if (pathname === "/open") {
          const today = new Date(now).toISOString().slice(0, 10);
          await env.DB.batch([
            env.DB.prepare("INSERT OR IGNORE INTO devices (id, first) VALUES (?, ?)").bind(id, now),
            env.DB.prepare("INSERT OR IGNORE INTO opens (id, day) VALUES (?, ?)").bind(id, today),
          ]);
        } else {
          await env.DB.prepare("INSERT OR IGNORE INTO hearts (id, at) VALUES (?, ?)").bind(id, now).run();
        }
        return json(await stats(env.DB));
      }
      return json({ error: "not found" }, 404);
    } catch (e) {
      return json({ error: "server" }, 500);
    }
  },
};
