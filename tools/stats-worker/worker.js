// PES 2018 iOS launcher: anonymous counters (hearts and players).
// Cloudflare Worker with a D1 database bound as DB (schema.sql).
// The app sends only a random id it made itself (no name, no Apple id).
//
//   GET  /stats            -> { hearts, players, today }
//   POST /open  {"id":..}  -> counts this device once ever and once a day
//   POST /heart {"id":..}  -> one heart per device
const ID = /^[0-9a-f]{32}$/;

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
