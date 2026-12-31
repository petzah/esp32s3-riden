// The update server of the Riden dongles (riden.znik.uk): passes on the latest release from GitHub and counts,
// per day, how many dongles asked for it. What is stored: ../migrations/0001_init.sql. No IP addresses, no IDs.
//
//   GET /v1/manifest?board=xiao-c6&from=2.8.0&model=RD6030&why=timer...  the release manifest of that board
//   GET /v1/firmware/v2.8.1/riden-dongle-v2.8.1-xiao-c6.ota.bin?from=... the signed update image
//   GET /stats                                                          the totals (password: STATS_PASSWORD)
//
// If this server fails, dongles ask GitHub directly. They only install images signed with the project's key.

import { DurableObject } from "cloudflare:workers";

import { statsPage } from "./stats.js";

const REPO = "https://github.com/petzah/esp32s3-riden";
const DEFAULT_BOARD = "supermini-s3"; // its manifest is manifest.json
const BOARDS = [DEFAULT_BOARD, "mini-s3", "xiao-s3", "xiao-c6", "xiao-c5", "supermini-c3", "supermini-c6"];
const MODELS = ["RD6006", "RD6006P", "RK6006", "RD6012", "RD6012P", "RD6018", "RD6018P", "RD6024", "RD6030", "unknown"];
const COUNTED_PER_MINUTE = 5; // from one address, so nobody can simply flood the statistics
const REASONS = ["start", "timer", "button", "retry"];
// Extras: the values that are counted, and what they are counted per.
const EXTRAS = {
  psu: { valid: (v) => v === "unknown" || /^[12]\.\d\d$/.test(v), per: "model" },
  reset: { valid: (v) => ["normal", "crash", "watchdog", "power"].includes(v), per: "from" },
  update: { valid: (v) => ["ok", "failed"].includes(v), per: "from" },
  signal: { valid: (v) => ["good", "fair", "poor"].includes(v), per: "board" },
  mem: { valid: (v) => ["ok", "low", "critical"].includes(v), per: "board" },
  ha: { valid: (v) => ["yes", "no"].includes(v), per: null },
};
const VERSION = /^\d{1,3}\.\d{1,3}\.\d{1,3}$/;
const FIRMWARE = /^\/v1\/firmware\/v(\d{1,3}\.\d{1,3}\.\d{1,3})\/riden-dongle-v\1-([a-z0-9-]+)\.ota\.bin$/;
const MANIFEST_CACHE_S = 300;
const HEADERS = { "user-agent": "riden-update-server", "accept-encoding": "identity" };

const plain = (status, text, headers = {}) =>
  new Response(text + "\n", { status, headers: { "content-type": "text/plain; charset=utf-8", ...headers } });
const known = (list, value) => (list.includes(value) ? value : "other");
const today = () => new Date().toISOString().slice(0, 10);

// The manifest of the latest release, from GitHub at most every 5 minutes. Throws if there is no good one.
async function latestManifest(board, origin, env, ctx) {
  const key = new Request(`${origin}/cache/manifest/${board}`);
  const cached = await caches.default.match(key);
  if (cached) return cached.json();
  const file = board === DEFAULT_BOARD ? "manifest.json" : `manifest-${board}.json`;
  const answer = await fetch(`${REPO}/releases/latest/download/${file}`, { headers: HEADERS });
  if (!answer.ok) throw new Error(`GitHub: ${answer.status}`);
  const manifest = await answer.json();
  const prefix = `${REPO}/releases/download/v${manifest.version}/`;
  if (!VERSION.test(manifest.version) || !manifest.builds?.length || !manifest.builds.every((b) => b.ota?.path?.startsWith(prefix)))
    throw new Error("unexpected manifest");
  ctx.waitUntil(
    Promise.all([
      caches.default.put(key, Response.json(manifest, { headers: { "cache-control": `max-age=${MANIFEST_CACHE_S}` } })),
      env.DB.prepare("INSERT OR IGNORE INTO releases VALUES (?, ?)").bind(manifest.version, today()).run(),
    ]).catch(() => {}),
  );
  return manifest;
}

// Where a request comes from, for the limit only: the IPv4 address, or the IPv6 network (/64: one connection has all of it).
function network(request) {
  const ip = request.headers.get("cf-connecting-ip") ?? "";
  if (!ip.includes(":")) return ip;
  const [head, tail] = ip.split("::").map((part) => part.split(":").filter(Boolean));
  const groups = tail ? [...head, ...Array(Math.max(0, 8 - head.length - tail.length)).fill("0"), ...tail] : head;
  return groups.slice(0, 4).map((group) => parseInt(group, 16).toString(16)).join(":");
}

// One object for all requests, so the limit is exact. The addresses are only in its memory, never stored: the timer
// forgets them after a minute, and while it runs, Cloudflare keeps the object in memory.
export class CountLimit extends DurableObject {
  #seen = new Map();

  allow(address) {
    if (this.#seen.size === 0) setTimeout(() => this.#seen.clear(), 60_000);
    const requests = (this.#seen.get(address) ?? 0) + 1;
    this.#seen.set(address, requests);
    return requests <= COUNTED_PER_MINUTE;
  }
}

// Adds one to the totals. Never delays or fails the answer to the dongle. Above the limit nothing is counted.
async function count(request, env, kind, { board, to, why }, query) {
  if (!(await env.COUNT_LIMIT.getByName("all").allow(network(request)))) return;
  const releases = await env.DB.prepare("SELECT version FROM releases").all();
  const versions = releases.results.map((r) => r.version);
  const labels = { board, model: known(MODELS, query.get("model")), from: known([...versions, to], query.get("from")) };
  const statements = [
    env.DB.prepare("INSERT INTO requests VALUES (?, ?, ?, ?, ?, ?, ?, 1) ON CONFLICT DO UPDATE SET count = count + 1").bind(
      today(), kind, board, labels.model, labels.from, to, why),
  ];
  if (kind === "check") {
    for (const [name, { valid, per }] of Object.entries(EXTRAS)) {
      const value = query.get(name);
      if (value === null) continue;
      statements.push(
        env.DB.prepare("INSERT INTO extras VALUES (?, ?, ?, ?, 1) ON CONFLICT DO UPDATE SET count = count + 1").bind(
          today(), name, valid(value) ? value : "other", per ? labels[per] : ""));
    }
  }
  await env.DB.batch(statements);
}

async function handleManifest(request, url, env, ctx) {
  const query = url.searchParams;
  const board = query.get("board");
  if (!BOARDS.includes(board)) return plain(404, "unknown board");
  let manifest;
  try {
    manifest = await latestManifest(board, url.origin, env, ctx);
  } catch {
    return plain(502, "no release information from GitHub");
  }
  const passed = new URLSearchParams();
  for (const name of ["from", "model"]) if (query.has(name)) passed.set(name, query.get(name).slice(0, 16));
  for (const build of manifest.builds) {
    const path = build.ota.path.slice(`${REPO}/releases/download/`.length);
    build.ota.path = `${url.origin}/v1/firmware/${path}?${passed}`;
  }
  if (request.method === "GET")
    ctx.waitUntil(count(request, env, "check", { board, to: manifest.version, why: known(REASONS, query.get("why")) }, query).catch(() => {}));
  // A string body, so the answer has a Content-Length: the dongle needs it.
  return new Response(JSON.stringify(manifest), {
    headers: { "content-type": "application/json", "cache-control": "no-store, no-transform" },
  });
}

async function handleFirmware(request, url, [, version, board], env, ctx) {
  if (!BOARDS.includes(board)) return plain(404, "unknown board");
  const file = url.pathname.slice("/v1/firmware/".length);
  let answer;
  try {
    answer = await fetch(`${REPO}/releases/download/${file}`, { method: request.method, headers: HEADERS });
  } catch {
    return plain(502, "no answer from GitHub");
  }
  const size = Number(answer.headers.get("content-length"));
  if (answer.status === 404) return plain(404, "no such release");
  if (!answer.ok || !size) return plain(502, "GitHub didn't send the file");
  const headers = { "content-type": "application/octet-stream", "cache-control": "no-store, no-transform" };
  if (request.method === "HEAD") return new Response(null, { headers: { ...headers, "content-length": String(size) } });
  ctx.waitUntil(count(request, env, "download", { board, to: version, why: "" }, url.searchParams).catch(() => {}));
  // Keeps the Content-Length, which the dongle needs.
  const { readable, writable } = new FixedLengthStream(size);
  ctx.waitUntil(answer.body.pipeTo(writable).catch(() => {}));
  return new Response(readable, { headers });
}

async function loginOk(request, password) {
  const [scheme, value] = (request.headers.get("authorization") ?? "").split(" ");
  if (scheme?.toLowerCase() !== "basic" || !value) return false;
  let given;
  try {
    given = new TextDecoder().decode(Uint8Array.from(atob(value), (c) => c.charCodeAt(0)));
  } catch {
    return false;
  }
  // Hashed first: both have the same length then, and the comparison takes the same time for any password.
  const hash = (text) => crypto.subtle.digest("SHA-256", new TextEncoder().encode(text));
  const [a, b] = await Promise.all([hash(given.slice(given.indexOf(":") + 1)), hash(password)]);
  return crypto.subtle.timingSafeEqual(a, b);
}

async function handleStats(request, url, env) {
  if (!env.STATS_PASSWORD) return plain(503, "STATS_PASSWORD is not set");
  if (!(await loginOk(request, env.STATS_PASSWORD)))
    return plain(401, "login needed", { "www-authenticate": 'Basic realm="Riden dongle updates", charset="UTF-8"' });
  return new Response(await statsPage(env.DB, url.searchParams.get("days"), today()), {
    headers: {
      "content-type": "text/html; charset=utf-8",
      "cache-control": "no-store",
      "content-security-policy": "default-src 'none'; style-src 'unsafe-inline'; frame-ancestors 'none'",
      "referrer-policy": "no-referrer",
      "x-robots-tag": "noindex",
    },
  });
}

export default {
  async fetch(request, env, ctx) {
    const url = new URL(request.url);
    if (request.method !== "GET" && request.method !== "HEAD") return plain(405, "GET only", { allow: "GET, HEAD" });
    if (url.pathname === "/v1/manifest") return handleManifest(request, url, env, ctx);
    const firmware = FIRMWARE.exec(url.pathname);
    if (firmware) return handleFirmware(request, url, firmware, env, ctx);
    if (url.pathname === "/stats") return handleStats(request, url, env);
    if (url.pathname === "/") return Response.redirect(REPO, 302);
    return plain(404, "not found");
  },
};
