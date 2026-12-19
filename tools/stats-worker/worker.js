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
//   GET  /chat?after=<id>  -> { messages: [{ id, name, text, at }] } (the last 60 when after=0)
//   POST /chat {"device":..,"name":..,"text":..} -> { ok, reason? }
//        one message every 3 s per device; chat_bans blocks a device; chat.hidden hides one.

async function readChat(db, url) {
  const after = Math.max(0, parseInt(url.searchParams.get("after") || "0", 10) || 0);
  const rows = after
    ? await db.prepare("SELECT id, name, text, at FROM chat WHERE id > ? AND hidden = 0 ORDER BY id LIMIT 100").bind(after).all()
    : await db.prepare("SELECT * FROM (SELECT id, name, text, at FROM chat WHERE hidden = 0 ORDER BY id DESC LIMIT 60) ORDER BY id").all();
  return json({ messages: rows.results });
}

async function postChat(db, body) {
  const device = typeof body.device === "string" ? body.device.toLowerCase() : "";
  const name = typeof body.name === "string" ? body.name.trim().slice(0, 20) : "";
  const text = typeof body.text === "string" ? body.text.trim().slice(0, 200) : "";
  if (!ID.test(device) || name.length < 2 || !text) return json({ ok: false, reason: "bad" }, 400);
  if (await db.prepare("SELECT 1 AS y FROM chat_bans WHERE device = ?").bind(device).first())
    return json({ ok: false, reason: "banned" });
  const now = Date.now();
  const last = await db.prepare("SELECT MAX(at) AS t FROM chat WHERE device = ?").bind(device).first();
  if (last && last.t && now - last.t < 3000) return json({ ok: false, reason: "slow" });
  await db.prepare("INSERT INTO chat (device, name, text, at, hidden) VALUES (?, ?, ?, ?, 0)").bind(device, name, text, now).run();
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
      if (request.method === "GET" && pathname === "/chat") return await readChat(env.DB, new URL(request.url));
      if (request.method === "POST" && pathname === "/chat")
        return await postChat(env.DB, await request.json().catch(() => ({})));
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
