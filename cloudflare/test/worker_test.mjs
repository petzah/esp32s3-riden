// Tests of the update server, on Cloudflare's own runtime (workerd) with a local database and a stand-in for GitHub.
// Run by ../test.sh. With "serve" it keeps running, filled with example numbers, to look at http://localhost:8787/stats.
import { createRequire } from "node:module";
import { readFileSync } from "node:fs";
const { Miniflare, Response, convertV4MiniflareOptions } = createRequire("/w/package.json")("miniflare");

const REPO = "https://github.com/petzah/esp32s3-riden";
const IMAGE = new Uint8Array(1_300_000).map((_, i) => (i * 7) % 251);
const github = { latest: "2.8.0", down: false, truncated: false, requests: [] };
let failures = 0;
const check = (ok, what, detail = "") => {
  console.log(`  [${ok ? "PASS" : "FAIL"}] ${what}${ok ? "" : ` ${detail}`}`);
  failures += !ok;
};

function manifest(board) {
  const v = github.latest, base = `${REPO}/releases/download/v${v}/riden-dongle-v${v}-${board}`;
  return {
    name: `Riden PSU dongle (${board})`, version: v,
    builds: [{ chipFamily: "ESP32-S3", parts: [{ path: `${base}-factory.bin`, offset: 0 }],
      ota: { path: `${base}.ota.bin`, md5: "0123456789abcdef0123456789abcdef", release_url: `${REPO}/releases/tag/v${v}`, summary: `Release v${v}` } }],
  };
}

// GitHub: redirects like the real one.
async function outbound(request) {
  const url = new URL(request.url);
  github.requests.push(url.href);
  if (github.down) return new Response("down", { status: 503 });
  const latest = /^\/petzah\/esp32s3-riden\/releases\/latest\/download\/(.+)$/.exec(url.pathname);
  if (latest) return Response.redirect(`${REPO}/releases/download/v${github.latest}/${latest[1]}`, 302);
  const file = /^\/petzah\/esp32s3-riden\/releases\/download\/v([\d.]+)\/(.+)$/.exec(url.pathname);
  if (!file || file[1] !== github.latest) return new Response("Not Found", { status: 404 });
  const board = /^manifest(?:-(.+))?\.json$/.exec(file[2]);
  if (board) return github.truncated ? new Response('{"version": "2.8') : Response.json(manifest(board[1] ?? "supermini-s3"));
  return new Response(IMAGE, { headers: { "content-type": "application/octet-stream", "content-length": String(IMAGE.length) } });
}

const serve = process.argv[2] === "serve";
const mf = new Miniflare(convertV4MiniflareOptions({
  modules: ["index.js", "stats.js"].map((path) => ({ type: "ESModule", path, // The limit's minute lasts 5 seconds here.
    contents: readFileSync(`/src/cloudflare/src/${path}`, "utf8").replace("60_000", "5_000") })),
  compatibilityDate: "2026-12-01", d1Databases: ["DB"], durableObjects: { COUNT_LIMIT: { className: "CountLimit", useSQLite: true } }, bindings: { STATS_PASSWORD: "test-password" },
  outboundService: outbound, host: serve ? "0.0.0.0" : "127.0.0.1", port: serve ? 8787 : 0,
}));
const db = await mf.getD1Database("DB");
const sql = readFileSync("/src/cloudflare/migrations/0001_init.sql", "utf8").replace(/--.*$/gm, "");
for (const statement of sql.split(";").map((s) => s.trim()).filter(Boolean)) await db.prepare(statement).run();
const base = (await mf.ready).origin;
// Like the dongle, without asking for compression. Each request comes from another address, unless `headers` say so.
let address = 0;
const get = (path, { headers, ...options } = {}) =>
  fetch(path.startsWith("http") ? path : base + path, {
    redirect: "manual", headers: { "accept-encoding": "identity", "cf-connecting-ip": `10.0.${++address >> 8}.${address & 255}`, ...headers }, ...options });
const rows = async (query, ...values) => (await db.prepare(query).bind(...values).all()).results;
// Counting happens after the answer.
async function until(what, test) {
  let value;
  for (let i = 0; i < 40; i++) {
    if (test((value = await what()))) return value;
    await new Promise((r) => setTimeout(r, 50));
  }
  return value;
}
const clearCache = async () => {
  const cache = (await mf.getCaches()).default;
  for (const board of ["supermini-s3", "xiao-c6"]) await cache.delete(`${base}/cache/manifest/${board}`);
};
const FULL = "from=2.8.0&board=supermini-s3&model=RD6030&psu=1.47&why=start&reset=normal&update=ok&signal=good&mem=ok&ha=yes";

if (serve) {
  await example();
  console.log("ready");
} else {
  console.log("Manifest");
  let r = await get(`/v1/manifest?${FULL}`);
  const text = await r.text();
  let m = JSON.parse(text);
  check(r.status === 200 && m.version === "2.8.0", "the latest release's manifest");
  check(Number(r.headers.get("content-length")) === Buffer.byteLength(text), "it has a Content-Length", String(r.headers.get("content-length")));
  const ota = m.builds[0].ota;
  check(ota.path === `${base}/v1/firmware/v2.8.0/riden-dongle-v2.8.0-supermini-s3.ota.bin?from=2.8.0&model=RD6030`, "the image's address is on this server", ota.path);
  check(ota.md5 === "0123456789abcdef0123456789abcdef" && ota.release_url.startsWith(REPO), "checksum and release page unchanged");
  let all = await until(() => rows("SELECT * FROM requests"), (x) => x.length === 1);
  check(JSON.stringify(all.map(({ day, ...x }) => x)) === JSON.stringify([{ kind: "check", board: "supermini-s3", model: "RD6030", from_version: "2.8.0", to_version: "2.8.0", why: "start", count: 1 }]), "one check counted", JSON.stringify(all));
  check(all[0].day === new Date().toISOString().slice(0, 10), "with the day only");
  const extras = await rows("SELECT name, value, per FROM extras ORDER BY name");
  check(JSON.stringify(extras) === JSON.stringify([
    { name: "ha", value: "yes", per: "" }, { name: "mem", value: "ok", per: "supermini-s3" }, { name: "psu", value: "1.47", per: "RD6030" },
    { name: "reset", value: "normal", per: "2.8.0" }, { name: "signal", value: "good", per: "supermini-s3" }, { name: "update", value: "ok", per: "2.8.0" }]),
    "each extra in its own row", JSON.stringify(extras));
  const asked = github.requests.length;
  await Promise.all(Array.from({ length: 20 }, () => get(`/v1/manifest?${FULL.replace("start", "timer")}`).then((x) => x.text())));
  all = await until(() => rows("SELECT count FROM requests WHERE why = 'timer'"), (x) => x[0]?.count === 20);
  check(all.length === 1 && all[0].count === 20, "20 at once: all counted, in one row", JSON.stringify(all));
  check(github.requests.length === asked, "GitHub isn't asked again within 5 minutes");
  r = await get("/v1/manifest?board=xiao-c6&from=2.8.0&model=unknown&psu=unknown&why=timer");
  m = await r.json();
  check(github.requests.some((u) => u.endsWith("/latest/download/manifest-xiao-c6.json")) && m.builds[0].ota.path.includes("-xiao-c6.ota.bin"), "another board gets its own manifest");

  console.log("Firmware");
  r = await get(ota.path);
  const bytes = new Uint8Array(await r.arrayBuffer());
  check(r.status === 200 && Buffer.compare(bytes, IMAGE) === 0, "the image arrives unchanged");
  check(r.headers.get("content-length") === String(IMAGE.length), "it has a Content-Length", String(r.headers.get("content-length")));
  all = await until(() => rows("SELECT * FROM requests WHERE kind = 'download'"), (x) => x.length);
  check(all.length === 1 && all[0].from_version === "2.8.0" && all[0].to_version === "2.8.0" && all[0].model === "RD6030" && all[0].count === 1, "one download counted", JSON.stringify(all));
  r = await get(ota.path, { method: "HEAD" });
  check(r.status === 200 && (await r.text()) === "", "HEAD answers without the file");
  const before = github.requests.length;
  for (const path of ["/v1/firmware/v2.8.0/riden-dongle-v2.8.0-supermini-s3-factory.bin", "/v1/firmware/v2.8.0/riden-dongle-v2.7.0-supermini-s3.ota.bin",
    "/v1/firmware/v2.8.0/riden-dongle-v2.8.0-other.ota.bin", "/v1/firmware/v2.8.0/..%2f..%2fx", "/v1/firmware/https://example.com/", "/petzah/esp32s3-riden", "/cache/manifest/supermini-s3"])
    check((await get(path)).status === 404, `not served: ${path}`);
  check(github.requests.length === before, "and GitHub isn't asked for them");
  check((await get("/v1/firmware/v9.9.9/riden-dongle-v9.9.9-supermini-s3.ota.bin")).status === 404, "a release that doesn't exist: 404");
  await new Promise((x) => setTimeout(x, 300));
  check((await rows("SELECT SUM(count) n FROM requests WHERE kind = 'download'"))[0].n === 1, "none of these is counted");

  console.log("Junk");
  check((await get("/v1/manifest?board=toaster")).status === 404 && (await get("/v1/manifest")).status === 404, "unknown or missing board: 404");
  check((await get(`/v1/manifest?${FULL}`, { method: "POST" })).status === 405, "POST: 405");
  const size = async () => (await rows("SELECT (SELECT COUNT(*) FROM requests) + (SELECT COUNT(*) FROM extras) n"))[0].n;
  const junk = (i) => `/v1/manifest?board=supermini-s3&from=9.9.${i}&model=<b>${i}&psu=${i}&why=x${i}&reset=y${i}&update=${i}&signal=${i}&mem='${i}&ha=${i}&serial=${i}&${"z".repeat(500)}=1`;
  await (await get(junk(0))).text();
  const rowsBefore = await until(size, (n) => n > 0) && (await new Promise((x) => setTimeout(x, 300)), await size());
  await Promise.all(Array.from({ length: 30 }, (_, i) => get(junk(i + 1)).then((x) => x.text())));
  all = await until(() => rows("SELECT * FROM requests WHERE from_version = 'other'"), (x) => x[0]?.count === 31);
  check(all.length === 1 && all[0].model === "other" && all[0].why === "other" && all[0].count === 31, "31 junk requests: one row, \"other\"", JSON.stringify(all));
  check((await size()) === rowsBefore, "junk adds no further rows");
  r = await get(junk(1));
  check(!(await r.json()).builds[0].ota.path.includes("<"), "junk is encoded in the image's address");

  console.log("Limit per address");
  const counted = async () => (await rows("SELECT SUM(count) n FROM requests"))[0].n;
  const pause = (seconds) => new Promise((x) => setTimeout(x, seconds * 1000));
  await pause(5.2); // the next request starts a new "minute"
  for (const [what, from, expected] of [
    ["12 from one IPv4 address: 5 counted", () => "203.0.113.7", 5],
    ["3 from another one: all counted", () => "203.0.113.8", 3],
    ["12 from one IPv6 network, in different spellings: 5 counted", (i) => [`2001:db8:0:7::${i + 1}`, `2001:0db8:0000:0007:1:2:3:${i}`, `2001:DB8::7:0:0:${i}:1`][i % 3], 5],
    ["3 from the network next to it: all counted", (i) => `2001:db8:0:8::${i + 1}`, 3],
    ["a minute later, 12 from the first address: 5 counted again", () => "203.0.113.7", 5],
  ]) {
    if (what.startsWith("a minute later")) await pause(5.2);
    const start = await counted();
    let answers = 0;
    for (let i = 0; i < (expected === 5 ? 12 : 3); i++) {
      const a = await get(`/v1/manifest?${FULL}`, { headers: { "cf-connecting-ip": from(i) } });
      answers += a.status === 200 && (await a.json()).version === "2.8.0";
    }
    await until(counted, (n) => n >= start + expected);
    await pause(0.3);
    check((await counted()) - start === expected, what, `(${(await counted()) - start})`);
    check(answers === (expected === 5 ? 12 : 3), "  and all answered", `(${answers})`);
  }

  console.log("GitHub down, new release");
  await clearCache();
  github.down = true;
  check((await get(`/v1/manifest?${FULL}`)).status === 502, "manifest: 502, so the dongle asks GitHub itself");
  check((await get(ota.path)).status === 502, "image: 502");
  github.down = false;
  github.truncated = true;
  check((await get(`/v1/manifest?${FULL}`)).status === 502, "a broken manifest: 502");
  github.truncated = false;
  github.latest = "2.8.1";
  m = await (await get(`/v1/manifest?${FULL}`)).json();
  check(m.version === "2.8.1" && m.builds[0].ota.path.includes("v2.8.1"), "the new release is offered");
  await until(() => rows("SELECT version FROM releases"), (x) => x.length === 2);
  await (await get(`/v1/manifest?${FULL.replace("from=2.8.0", "from=2.8.1")}`)).text();
  all = await until(() => rows("SELECT * FROM requests WHERE to_version = '2.8.1'"), (x) => x.length === 2);
  check(all.map((x) => x.from_version).sort().join() === "2.8.0,2.8.1", "old and new version counted apart", JSON.stringify(all));
  await db.prepare("ALTER TABLE requests RENAME TO gone").run();
  check((await get(`/v1/manifest?${FULL}`)).status === 200, "database trouble: the dongle still gets its manifest");
  await db.prepare("ALTER TABLE gone RENAME TO requests").run();

  console.log("Statistics page");
  const login = (p) => ({ headers: { authorization: "Basic " + Buffer.from(p).toString("base64") } });
  check((await get("/stats")).status === 401 && (await get("/stats", login("admin:wrong"))).status === 401 && (await get("/stats", { headers: { authorization: "Basic %%%" } })).status === 401, "needs the password");
  r = await get("/stats", login("admin:test-password"));
  let page = await r.text();
  check(r.status === 200 && page.includes("Versions in use") && page.includes("2.8.1") && page.includes("RD6030"), "shows the totals");
  check(r.headers.get("cache-control") === "no-store" && !/<script/i.test(page) && !/NaN|undefined|Infinity/.test(page), "no scripts, no broken numbers");
  await db.batch([db.prepare("DELETE FROM requests"), db.prepare("DELETE FROM extras")]);
  for (const days of ["7", "30", "90", "365", "all", "x'"]) {
    page = await (await get(`/stats?days=${encodeURIComponent(days)}`, login("a:test-password"))).text();
    check(page.includes("Nothing yet") && !/NaN|undefined|Infinity/.test(page), `empty database, ${days}`);
  }
  await example();
  for (const days of ["7", "365", "all"]) {
    page = await (await get(`/stats?days=${days}`, login("a:test-password"))).text();
    check(!/NaN|undefined|Infinity/.test(page) && page.includes("RD6012P"), `half a year of numbers, ${days}`);
  }
  await mf.dispose();
  console.log(failures ? `${failures} FAILED` : "ALL WORKER TESTS PASSED");
  process.exit(failures ? 1 : 0);
}

// Half a year of made-up numbers.
async function example() {
  const boards = ["supermini-s3", "xiao-c6", "mini-s3", "supermini-c3"], models = ["RD6030", "RD6006", "RD6024", "RD6012P", "unknown"];
  const rowsOf = {};
  const add = (table, ...v) => (rowsOf[table] ??= []).push(`(${v.map((x) => (typeof x === "number" ? x : `'${x}'`))})`);
  for (let ago = 180; ago >= 0; ago--) {
    const day = new Date(Date.now() - ago * 86400000).toISOString().slice(0, 10), size = 3 + (180 - ago) / 12;
    boards.forEach((board, b) => models.forEach((model, i) => {
      const n = Math.round((size * (5 - i)) / (b + 1) / 2), version = ago > 60 + 10 * i ? "2.8.0" : "2.8.1";
      if (!n) return;
      add("requests", day, "check", board, model, version, ago > 60 ? "2.8.0" : "2.8.1", "timer", n);
      if ((ago + i) % 9 === 0) add("requests", day, "check", board, model, version, "2.8.1", "start", 1);
      if (ago === 60 + 10 * i || (ago < 60 && (ago + b * i) % 17 === 0)) add("requests", day, "download", board, model, "2.8.0", "2.8.1", "", 1 + (b === 0));
      add("extras", day, "signal", ["good", "fair", "poor"][(i + ago) % 3], board, n);
      add("extras", day, "mem", b === 3 ? "low" : "ok", board, n);
      add("extras", day, "psu", i === 4 ? "unknown" : `1.${40 + i}`, model, n);
      add("extras", day, "ha", i % 3 ? "yes" : "no", "", n);
    }));
    add("extras", day, "reset", ago % 23 ? "normal" : "crash", ago > 60 ? "2.8.0" : "2.8.1", 3);
    if (ago < 60) add("extras", day, "update", ago % 19 ? "ok" : "failed", ago % 19 ? "2.8.1" : "2.8.0", 1);
  }
  for (const [table, list] of Object.entries(rowsOf))
    for (let i = 0; i < list.length; i += 400)
      await db.prepare(`INSERT INTO ${table} VALUES ${list.slice(i, i + 400)} ON CONFLICT DO UPDATE SET count = count + excluded.count`).run();
}
