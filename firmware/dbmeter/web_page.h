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
  .chart { margin-top: 1.25rem; }
  .chart canvas { width: 100%; height: 9.5rem; display: block; background: #0c0e14; border: 1px solid var(--line); border-radius: 0.85rem; }
  .chart-meta { display: flex; justify-content: space-between; margin-top: 0.4rem; color: var(--muted); font-size: 0.7rem; letter-spacing: 0.14em; text-transform: uppercase; }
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
  <div class="chart">
    <canvas id="hist" width="840" height="160" aria-label="five minute dB history"></canvas>
    <div class="chart-meta"><span>−5 min · RAM</span><span>now</span></div>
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
  const histCanvas = document.getElementById("hist");
  const segs = [];
  const HIST_CAP_MAX = 4096;
  const HIST_CAP_DEFAULT = 2400;
  let histSamples = [];
  let histCap = HIST_CAP_DEFAULT;
  let histHs = null;
  let histDrawQueued = false;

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

  function clampDb(v) {
    v = Number(v);
    if (!Number.isFinite(v)) return null;
    v = Math.round(v);
    if (v < 0 || v > 254) return null;
    return v;
  }

  function queueHistDraw() {
    if (histDrawQueued) return;
    histDrawQueued = true;
    requestAnimationFrame(function () {
      histDrawQueued = false;
      drawHist();
    });
  }

  function drawHist() {
    if (!histCanvas || typeof histCanvas.getContext !== "function") return;
    try {
      const dpr = Math.min(window.devicePixelRatio || 1, 2);
      const cssW = histCanvas.clientWidth || 840;
      const cssH = histCanvas.clientHeight || 160;
      const w = Math.max(1, Math.floor(cssW * dpr));
      const h = Math.max(1, Math.floor(cssH * dpr));
      if (histCanvas.width !== w) histCanvas.width = w;
      if (histCanvas.height !== h) histCanvas.height = h;
      const ctx = histCanvas.getContext("2d");
      if (!ctx) return;
      ctx.clearRect(0, 0, w, h);
      const padL = Math.round(28 * dpr);
      const padR = Math.round(8 * dpr);
      const padT = Math.round(8 * dpr);
      const padB = Math.round(8 * dpr);
      const gw = Math.max(1, w - padL - padR);
      const gh = Math.max(1, h - padT - padB);
      function yOf(db) {
        const v = Math.max(30, Math.min(120, db));
        return padT + (1 - (v - 30) / 90) * gh;
      }
      ctx.lineWidth = Math.max(1, dpr);
      ctx.font = Math.round(10 * dpr) + "px ui-sans-serif, system-ui, sans-serif";
      ctx.textBaseline = "middle";
      const ticks = [120, 90, 60, 30];
      for (let t = 0; t < ticks.length; t++) {
        const y = yOf(ticks[t]);
        ctx.strokeStyle = "#2a3142";
        ctx.beginPath();
        ctx.moveTo(padL, y);
        ctx.lineTo(w - padR, y);
        ctx.stroke();
        ctx.fillStyle = "#8b93a7";
        ctx.textAlign = "right";
        ctx.fillText(String(ticks[t]), padL - 4 * dpr, y);
      }
      const n = histSamples.length;
      const cap = histCap > 1 ? histCap : HIST_CAP_DEFAULT;
      if (n < 2) return;
      const grad = ctx.createLinearGradient(0, padT, 0, padT + gh);
      grad.addColorStop(0, "#ff5a4e");
      grad.addColorStop(0.333, "#f0c43a");
      grad.addColorStop(0.666, "#3ee07a");
      grad.addColorStop(1, "#3ee07a");
      ctx.beginPath();
      for (let i = 0; i < n; i++) {
        const x = padL + ((i + (cap - n)) / (cap - 1)) * gw;
        const y = yOf(histSamples[i]);
        if (i === 0) ctx.moveTo(x, y);
        else ctx.lineTo(x, y);
      }
      ctx.strokeStyle = grad;
      ctx.lineWidth = Math.max(1.5, 1.25 * dpr);
      ctx.lineJoin = "round";
      ctx.stroke();
      const lastX = padL + ((n - 1 + (cap - n)) / (cap - 1)) * gw;
      ctx.lineTo(lastX, padT + gh);
      ctx.lineTo(padL + ((cap - n) / (cap - 1)) * gw, padT + gh);
      ctx.closePath();
      ctx.globalAlpha = 0.18;
      ctx.fillStyle = grad;
      ctx.fill();
      ctx.globalAlpha = 1;
    } catch (e) {}
  }

  function ingestHistory(msg) {
    if (!msg || typeof msg !== "object" || !Array.isArray(msg.samples)) return;
    const cap = clampInt(msg.n, 1, HIST_CAP_MAX) || HIST_CAP_DEFAULT;
    const out = [];
    const limit = Math.min(msg.samples.length, cap);
    for (let i = 0; i < limit; i++) {
      const v = clampDb(msg.samples[i]);
      if (v == null) continue;
      out.push(v);
    }
    histCap = cap;
    histSamples = out;
    const seq = Number(msg.seq);
    histHs = Number.isFinite(seq) ? seq : histHs;
    queueHistDraw();
  }

  function loadHistory() {
    fetch("/api/history", { cache: "no-store" }).then(function (r) {
      if (!r.ok) throw new Error("history");
      return r.json();
    }).then(ingestHistory).catch(function () {});
  }

  function applyHistSample(db, hs) {
    if (!Number.isFinite(hs)) return;
    if (histHs == null) {
      histHs = hs;
      return;
    }
    if (hs === histHs) return;
    if (hs === histHs + 1 || (histHs === 4294967295 && hs === 0)) {
      const v = clampDb(db);
      if (v != null) {
        histSamples.push(v);
        if (histSamples.length > histCap) histSamples.splice(0, histSamples.length - histCap);
        queueHistDraw();
      }
      histHs = hs;
      return;
    }
    histHs = hs;
    loadHistory();
  }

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
    try { applyHistSample(db, Number(msg.hs)); } catch (e) {}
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
      loadHistory();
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
  loadHistory();
  window.addEventListener("resize", queueHistDraw);
})();
</script>
</body>
</html>
)html";
