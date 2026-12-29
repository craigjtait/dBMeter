#pragma once

// Single-file UI. No CDN, no fonts, no images — works on the soft-AP
// with no upstream internet. Dynamic values go through textContent only.

static const char WEB_PAGE[] = R"html(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<meta name="color-scheme" content="dark">
<meta http-equiv="Content-Security-Policy" content="default-src 'none'; style-src 'unsafe-inline'; script-src 'unsafe-inline'; connect-src 'self' ws: wss:; base-uri 'none'; form-action 'none'">
<title>DbMeter</title>
<style>
  :root {
    --bg: #07080c;
    --panel: #12141c;
    --muted: #8b93a7;
    --line: #2a3142;
    --off: #1b2030;
    --g: #3ee07a;
    --y: #f0c43a;
    --r: #ff5a4e;
  }
  * { box-sizing: border-box; }
  html, body { margin: 0; min-height: 100%; background: var(--bg); color: #eef2ff; font-family: ui-sans-serif, system-ui, -apple-system, sans-serif; }
  body { display: flex; flex-direction: column; align-items: center; padding: 1.25rem 1rem 2rem; }
  header { width: min(42rem, 100%); display: flex; justify-content: space-between; align-items: baseline; margin-bottom: 1.5rem; }
  h1 { margin: 0; font-size: 0.95rem; letter-spacing: 0.18em; text-transform: uppercase; color: var(--muted); font-weight: 600; }
  #live { font-size: 0.75rem; letter-spacing: 0.12em; text-transform: uppercase; color: var(--muted); }
  #live.on { color: var(--g); }
  #live.on::before { content: ""; display: inline-block; width: 0.5rem; height: 0.5rem; margin-right: 0.4rem; border-radius: 50%; background: var(--g); box-shadow: 0 0 8px var(--g); }
  main { width: min(42rem, 100%); background: var(--panel); border: 1px solid var(--line); border-radius: 1.25rem; padding: 1.75rem 1.25rem 1.5rem; }
  .readout { text-align: center; }
  #db { font-size: clamp(5rem, 22vw, 8.5rem); font-weight: 700; line-height: 0.9; font-variant-numeric: tabular-nums; letter-spacing: -0.05em; }
  .unit { margin-top: 0.35rem; color: var(--muted); letter-spacing: 0.2em; font-size: 0.95rem; }
  .bar { display: grid; grid-template-columns: repeat(12, 1fr); gap: 0.35rem; margin: 1.75rem 0 1.5rem; height: 3.25rem; }
  .seg { border-radius: 0.35rem; background: var(--off); outline: 1px solid #0000; }
  .seg.g.on { background: var(--g); box-shadow: 0 0 10px #3ee07a66; }
  .seg.y.on { background: var(--y); box-shadow: 0 0 10px #f0c43a66; }
  .seg.r.on { background: var(--r); box-shadow: 0 0 10px #ff5a4e66; }
  .minmax { display: flex; justify-content: space-between; gap: 1rem; }
  .stat { flex: 1; background: #0c0e14; border: 1px solid var(--line); border-radius: 0.85rem; padding: 0.85rem 1rem; }
  .stat span { display: block; color: var(--muted); font-size: 0.7rem; letter-spacing: 0.16em; }
  .stat strong { display: block; margin-top: 0.2rem; font-size: 1.75rem; font-variant-numeric: tabular-nums; }
  footer { width: min(42rem, 100%); margin-top: 0.9rem; color: var(--muted); font-size: 0.8rem; display: flex; justify-content: space-between; }
</style>
</head>
<body>
<header>
  <h1>DbMeter</h1>
  <div id="live">connecting</div>
</header>
<main>
  <div class="readout">
    <div id="db">—</div>
    <div class="unit">dBA</div>
  </div>
  <div class="bar" id="bar" aria-label="level bar"></div>
  <div class="minmax">
    <div class="stat"><span>Min</span><strong id="min">—</strong></div>
    <div class="stat"><span>Max</span><strong id="max">—</strong></div>
  </div>
</main>
<footer>
  <span id="meta">125 ms · A-weight</span>
  <span>30–120 dB</span>
</footer>
<script>
(function () {
  const dbEl = document.getElementById("db");
  const minEl = document.getElementById("min");
  const maxEl = document.getElementById("max");
  const liveEl = document.getElementById("live");
  const metaEl = document.getElementById("meta");
  const bar = document.getElementById("bar");
  const segs = [];

  function clampInt(v, lo, hi) {
    v = Number(v);
    if (!Number.isFinite(v)) return null;
    v = Math.round(v);
    if (v < lo || v > hi) return null;
    return v;
  }

  function rebuildBar(n) {
    if (n === segs.length) return;
    segs.length = 0;
    while (bar.firstChild) bar.removeChild(bar.firstChild);
    bar.style.gridTemplateColumns = "repeat(" + n + ", 1fr)";
    for (let i = 0; i < n; i++) {
      const s = document.createElement("div");
      const dbAt = 30 + Math.floor(((i + 1) * 90) / n);
      s.className = "seg " + (dbAt <= 60 ? "g" : dbAt <= 90 ? "y" : "r");
      bar.appendChild(s);
      segs.push(s);
    }
  }

  function ledsFromDb(db, n) {
    const x = Math.round((Number(db) - 30) * n / 90);
    return Math.max(0, Math.min(n, x));
  }

  rebuildBar(12);

  function apply(msg) {
    if (!msg || typeof msg !== "object") return;
    const db = Number(msg.db);
    const mn = Number(msg.min);
    const mx = Number(msg.max);
    if (!Number.isFinite(db)) return;
    dbEl.textContent = String(Math.round(db));
    if (Number.isFinite(mn)) minEl.textContent = String(Math.round(mn));
    if (Number.isFinite(mx)) maxEl.textContent = String(Math.round(mx));
    const ledN = clampInt(msg.led_n, 1, 255) || segs.length || 12;
    rebuildBar(ledN);
    const fromFw = clampInt(msg.leds, 0, ledN);
    const n = fromFw == null ? ledsFromDb(db, ledN) : fromFw;
    for (let i = 0; i < segs.length; i++) segs[i].classList.toggle("on", i < n);
    const tavg = Number.isFinite(Number(msg.tavg_ms)) ? Number(msg.tavg_ms) : 125;
    const w = (typeof msg.weight === "string" && msg.weight.length === 1) ? msg.weight : "A";
    metaEl.textContent = tavg + " ms · " + w + "-weight";
    if (db >= 90) dbEl.style.color = "var(--r)";
    else if (db >= 60) dbEl.style.color = "var(--y)";
    else dbEl.style.color = "var(--g)";
  }

  function setLive(on, label) {
    liveEl.textContent = label;
    liveEl.classList.toggle("on", on);
  }

  let ws;
  let pollTimer = 0;
  let retry = 0;

  async function pollOnce() {
    const r = await fetch("/api/level", { cache: "no-store" });
    if (!r.ok) throw new Error("level");
    apply(await r.json());
  }

  function startPoll() {
    if (pollTimer) return;
    setLive(false, "polling");
    pollTimer = setInterval(function () {
      pollOnce().catch(function () {});
    }, 500);
    pollOnce().catch(function () {});
  }

  function stopPoll() {
    if (!pollTimer) return;
    clearInterval(pollTimer);
    pollTimer = 0;
  }

  function connectWs() {
    const proto = location.protocol === "https:" ? "wss:" : "ws:";
    ws = new WebSocket(proto + "//" + location.host + "/ws");
    ws.onopen = function () {
      retry = 0;
      stopPoll();
      setLive(true, "live");
    };
    ws.onmessage = function (ev) {
      try { apply(JSON.parse(ev.data)); } catch (e) {}
    };
    ws.onclose = function () {
      setLive(false, "reconnecting");
      startPoll();
      const wait = Math.min(8000, 400 * Math.pow(2, retry++));
      setTimeout(connectWs, wait);
    };
    ws.onerror = function () { try { ws.close(); } catch (e) {} };
  }

  connectWs();
})();
</script>
</body>
</html>
)html";
