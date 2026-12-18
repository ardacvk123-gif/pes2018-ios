# Stats worker (❤️ and player count)

A Cloudflare Worker with a D1 database. The launcher reads its address from
`store/updates.json` (`"stats_url"`), sends `POST /open` once per launch and
`POST /heart` when the player taps ❤️. Only a random id made by the app is
sent; the database keeps that id, a day and a time, nothing else.

Setup (Cloudflare dashboard, free plan):
1. Storage & Databases > D1 > Create database, name `pes18-stats`.
2. Open it > Console, paste `schema.sql`, Execute.
3. Workers & Pages > Create > Worker, name `pes18-stats`, Deploy.
4. Edit code: replace everything with `worker.js`, Deploy.
5. Worker > Settings > Bindings > Add > D1 database: variable `DB`,
   database `pes18-stats`. Save (it redeploys).
6. Check `https://pes18-stats.<subdomain>.workers.dev/stats` shows
   `{"hearts":0,"players":0,"today":0}`.
7. Put that address (without `/stats`) in `store/updates.json` as `stats_url`.
