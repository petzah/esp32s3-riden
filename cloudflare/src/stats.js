// The /stats page: made on the server, without scripts.

const RANGES = [["7", "7 days"], ["30", "30 days"], ["90", "90 days"], ["365", "1 year"], ["all", "All"]];
const CHECKS_PER_DAY = 4; // a dongle asks every 6 hours

const escape = (text) => String(text).replace(/[&<>"']/g, (c) => `&#${c.charCodeAt(0)};`);
const number = (n) => Math.round(n).toLocaleString("en-GB");
const shift = (day, days) => new Date(Date.parse(day) + days * 86400000).toISOString().slice(0, 10);

const CSS = `
:root{color-scheme:light dark;--page:#f6f6f6;--surface:#fff;--ink:#191919;--soft:#666;--line:#e4e4e4;--series:#257de0}
@media(prefers-color-scheme:dark){:root{--page:#101010;--surface:#191919;--ink:#efefef;--soft:#9c9c9c;--line:#333;--series:#338ced}}
*{box-sizing:border-box}body{margin:0;background:var(--page);color:var(--ink);font:15px/1.45 system-ui,sans-serif}
main{max-width:1080px;margin:0 auto;padding:24px 16px 48px}h1{font-size:22px;margin:0 0 12px}h2{font-size:15px;margin:0 0 2px}
p{margin:0;color:var(--soft);font-size:13px}nav{display:flex;flex-wrap:wrap;gap:6px;margin-bottom:16px}
nav a{color:var(--ink);text-decoration:none;padding:5px 12px;border:1px solid var(--line);border-radius:6px;background:var(--surface)}
nav a[aria-current]{border-color:var(--series);box-shadow:inset 0 0 0 1px var(--series)}
.grid{display:grid;grid-template-columns:repeat(auto-fit,minmax(min(100%,310px),1fr));gap:12px;margin-bottom:12px}
section{break-inside:avoid;background:var(--surface);border:1px solid var(--line);border-radius:8px;padding:14px 16px;min-width:0}
.tables{columns:310px;column-gap:12px}.tables section{margin-bottom:12px}
.big{font-size:32px;font-weight:600;line-height:1.2}svg{display:block;width:100%;height:auto;margin-top:8px}
svg text{fill:var(--soft);font-size:14px}svg .bar{fill:var(--series)}svg .hit{fill:transparent}svg g:hover .hit{fill:var(--ink);opacity:.07}
svg line{stroke:var(--line)}table{width:100%;border-collapse:collapse;margin-top:8px}
th{text-align:left;font-weight:400;font-size:13px;color:var(--soft)}td,th{padding:4px 8px 4px 0;border-bottom:1px solid var(--line);white-space:nowrap}
tr:last-child td{border-bottom:0}.n{text-align:right;font-variant-numeric:tabular-nums;white-space:nowrap;padding-right:0}
.share{width:99%;min-width:40px}.share i{display:block;height:8px;border-radius:0 4px 4px 0;background:var(--series);min-width:1px}
details{margin-top:8px}summary{cursor:pointer;color:var(--soft);font-size:13px}`;

// Columns over time, one series: `points` is [[label, value], ...] without gaps.
function columns(title, points, unit) {
  const width = 640, height = 170, left = 56, bottom = 24, top = 10;
  const peak = Math.max(1, ...points.map((p) => p[1]));
  const step = 10 ** Math.floor(Math.log10(peak));
  const max = Math.max(2, [1, 2, 5, 10].map((f) => f * step).find((m) => m >= peak));
  const slot = (width - left) / points.length;
  const bar = Math.min(24, Math.max(1, slot - 2));
  const y = (v) => top + (height - top - bottom) * (1 - v / max);
  const grid = [0, max / 2, max].map((v) =>
    `<line x1="${left}" x2="${width}" y1="${y(v)}" y2="${y(v)}"/><text x="${left - 6}" y="${y(v) + 5}" text-anchor="end">${number(v)}</text>`);
  const every = Math.ceil(points.length / 6);
  const marks = points.map(([label, value], i) => {
    const x = left + i * slot, bx = x + (slot - bar) / 2, r = Math.min(4, bar / 2, y(0) - y(value));
    const shape = value === 0 ? "" :
      `<path class="bar" d="M${bx} ${y(0)}V${y(value) + r}q0 ${-r} ${r} ${-r}h${bar - 2 * r}q${r} 0 ${r} ${r}V${y(0)}z"/>`;
    const tick = i % every ? "" : `<text x="${x + slot / 2}" y="${height - 4}" text-anchor="middle">${escape(label.slice(label.length > 7 ? 5 : 0))}</text>`;
    return `<g><title>${escape(label)}: ${number(value)} ${unit}</title><rect class="hit" x="${x}" y="${top}" width="${slot}" height="${height - top - bottom}"/>${shape}${tick}</g>`;
  });
  const rows = points.filter((p) => p[1]).reverse().map((p) => `<tr><td>${escape(p[0])}</td><td class="n">${number(p[1])}</td></tr>`);
  return `<section><h2>${title}</h2><svg viewBox="0 0 ${width} ${height}" role="img" aria-label="${title}">${grid.join("")}${marks.join("")}</svg>
<details><summary>As a table</summary><table>${rows.join("") || "<tr><td>Nothing yet</td></tr>"}</table></details></section>`;
}

// A table with a bar for each row's share of all, or (with two columns, `within`) of those with the same first value.
function shares(title, note, heads, rows, within = false) {
  const total = (row) => rows.reduce((sum, r) => sum + (within && r.a !== row.a ? 0 : r.n), 0);
  const lines = rows.map((r) => {
    const share = (100 * r.n) / total(r);
    return `<tr>${[r.a, r.b].slice(0, heads.length).map((c) => `<td>${escape(c)}</td>`).join("")}<td class="share"><i style="width:${share.toFixed(1)}%"></i></td><td class="n">${number(r.n)} · ${share < 1 ? "&lt;1" : Math.round(share)}%</td></tr>`;
  });
  const head = `<tr>${heads.map((h) => `<th>${h}</th>`).join("")}<th></th><th class="n">Count</th></tr>`;
  return `<section><h2>${title}</h2><p>${note}</p><table>${lines.length ? head + lines.join("") : "<tr><td>Nothing yet</td></tr>"}</table></section>`;
}

export async function statsPage(db, wanted, today) {
  const range = RANGES.some((r) => r[0] === wanted) ? wanted : "30";
  const since = range === "all" ? "0000" : shift(today, 1 - Number(range));
  const all = (sql, ...values) => db.prepare(sql).bind(...values);
  const requests = (columns, kind, order = "n DESC") =>
    all(`SELECT ${columns}, SUM(count) n FROM requests WHERE kind = '${kind}' AND day >= ? GROUP BY a${columns.includes(" b") ? ", b" : ""} ORDER BY ${order} LIMIT 100`, since);
  const extra = (name) =>
    all("SELECT per a, value b, SUM(count) n FROM extras WHERE name = ? AND day >= ? GROUP BY a, b ORDER BY a DESC, n DESC LIMIT 200", name, since);
  const results = await db.batch([
    all("SELECT day, kind, SUM(count) n FROM requests WHERE day >= ? GROUP BY day, kind ORDER BY day", since),
    all("SELECT COUNT(DISTINCT day) days, SUM(count) n FROM requests WHERE kind = 'check' AND why = 'timer' AND day >= ? AND day < ?", shift(today, -7), today),
    requests("from_version a", "check"), requests("to_version a, from_version b", "download"),
    requests("board a", "check"), requests("model a", "check"), requests("why a", "check"),
    extra("psu"), extra("reset"), extra("update"), extra("signal"), extra("mem"), extra("ha"),
  ]);
  const [daily, active, versions, updates, boards, models, reasons, psu, reset, update, signal, mem, ha] = results.map((r) => r.results);

  // Every day (or month, for the long ranges) of the range, also those without any request.
  const first = range === "all" || range === "365" ? daily[0]?.day ?? today : since;
  const monthly = (Date.parse(today) - Date.parse(first)) / 86400000 > 92;
  const totals = { check: new Map(), download: new Map() };
  for (let day = first; day <= today; day = shift(day, 1))
    for (const map of Object.values(totals)) map.set(monthly ? day.slice(0, 7) : day, 0);
  for (const { day, kind, n } of daily) {
    const label = monthly ? day.slice(0, 7) : day;
    totals[kind].set(label, totals[kind].get(label) + n);
  }
  const sum = (kind) => [...totals[kind].values()].reduce((a, b) => a + b, 0);
  const per = monthly ? "per month" : "per day";
  const dongles = active[0]?.days ? number(Math.max(1, active[0].n / active[0].days / CHECKS_PER_DAY)) : "–";
  const nav = RANGES.map(([id, name]) => `<a href="?days=${id}"${id === range ? ' aria-current="page"' : ""}>${name}</a>`).join("");
  const tile = (title, value, note) => `<section><h2>${title}</h2><div class="big">${value}</div><p>${note}</p></section>`;

  return `<!DOCTYPE html><html lang="en"><head><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>Riden dongle updates</title><style>${CSS}</style></head><body><main><h1>Riden dongle updates</h1><nav aria-label="Period">${nav}</nav>
<div class="grid">${tile("Active dongles", dongles, "Estimate from the last 7 full days: each one asks about 4 times a day")}${tile("Updates", number(sum("download")), "Downloads started by a dongle")}${tile("Checks", number(sum("check")), "Looks for a new release")}</div>
<div class="grid">${columns(`Updates ${per}`, [...totals.download], "updates")}${columns(`Checks ${per}`, [...totals.check], "checks")}</div>
<div class="tables">${[
    shares("Versions in use", "By number of checks", ["Version"], versions),
    shares("Updates per release", "Downloads", ["To", "From"], updates),
    shares("Installation result", "Once after each installation, by the version running then", ["Version", "Result"], update, true),
    shares("Last restart", "Once after each start of the dongle, share per version", ["Version", "Cause"], reset, true),
    shares("Boards", "By number of checks", ["Board"], boards),
    shares("PSU models", "By number of checks", ["Model"], models),
    shares("PSU firmware", "By number of checks, share per model", ["Model", "Firmware"], psu, true),
    shares("WiFi signal", "By number of checks, share per board", ["Board", "Signal"], signal, true),
    shares("Lowest free memory", "By number of checks, share per board", ["Board", "Memory"], mem, true),
    shares("Home Assistant paired", "By number of checks", ["Paired"], ha.map((r) => ({ a: r.b, n: r.n }))),
    shares("Reason for the check", "", ["Reason"], reasons),
  ].join("")}</div><p style="margin-top:8px">Days are in UTC. Only dongles from 2.8.0 on are counted.</p></main></body></html>`;
}
