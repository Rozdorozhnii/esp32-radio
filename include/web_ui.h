#pragma once
#include <Arduino.h>

const char INDEX_HTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html lang="uk">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>ESP32 Radio</title>
<style>
  :root { --bg:#111; --card:#1c1c1e; --fg:#eee; --muted:#888; --accent:#4ea1ff; }
  * { box-sizing: border-box; }
  body { margin:0; font-family:system-ui, sans-serif; background:var(--bg); color:var(--fg); display:flex; justify-content:center; }
  main { width:100%; max-width:480px; padding:16px; }
  header { display:flex; justify-content:space-between; align-items:baseline; }
  h1 { font-size:1.3rem; margin:0 0 12px; }
  .muted { color:var(--muted); font-size:.85rem; }
  .card { background:var(--card); border-radius:12px; padding:16px; margin-bottom:12px; }
  #now { font-size:1.4rem; font-weight:600; margin:4px 0 8px; }
  .controls { display:flex; gap:12px; justify-content:center; margin:12px 0; }
  button { background:#2c2c2e; color:var(--fg); border:0; border-radius:10px; padding:12px 18px; font-size:1.2rem; cursor:pointer; }
  button:active { transform:scale(.96); }
  button.primary { background:var(--accent); color:#000; }
  input[type=range] { width:100%; }
  ul { list-style:none; margin:0; padding:0; }
  li { padding:12px; border-radius:8px; cursor:pointer; }
  li:hover { background:#2c2c2e; }
  li.active { background:var(--accent); color:#000; font-weight:600; }
  .row { display:flex; gap:8px; }
  .row button { flex:1; font-size:.95rem; }
</style>
</head>
<body>
<main>
  <header>
    <h1>📻 ESP32 Radio</h1>
    <span class="muted" id="version"></span>
  </header>

  <section class="card">
    <div class="muted" id="state">…</div>
    <div id="now">—</div>
    <div class="muted">Wi-Fi: <span id="rssi">—</span> dBm</div>
    <div class="controls">
      <button onclick="cmd('/api/prev')">⏮</button>
      <button class="primary" onclick="cmd('/api/pause')">⏯</button>
      <button onclick="cmd('/api/next')">⏭</button>
    </div>
    <label class="muted">Гучність: <span id="volLabel">—</span>%</label>
    <input type="range" id="vol" min="0" max="100">
  </section>

  <section class="card">
    <ul id="stations"></ul>
  </section>

  <section class="card row">
    <button onclick="sync()">🔄 Оновити з GitHub</button>
    <button onclick="location.href='/update'">⬆ OTA</button>
  </section>

  <p class="muted" id="msg"></p>
</main>

<script>
  const $ = (id) => document.getElementById(id);
  let current = -1;
  let dragging = false;

  async function post(path, data) {
    const opts = { method: 'POST' };
    if (data) opts.body = new URLSearchParams(data);
    const res = await fetch(path, opts);
    if (!res.ok) $('msg').textContent = 'Помилка: ' + res.status;
  }

  async function cmd(path, data) {
    await post(path, data);
    setTimeout(refresh, 500);
  }

  async function loadStations() {
    const list = await (await fetch('/api/stations')).json();
    $('stations').innerHTML = '';
    list.forEach((s, i) => {
      const li = document.createElement('li');
      li.textContent = `${i + 1}. ${s.name}`;
      li.onclick = () => cmd('/api/play', { index: i });
      $('stations').appendChild(li);
    });
    highlight();
  }

  function highlight() {
    [...$('stations').children].forEach((li, i) => li.classList.toggle('active', i === current));
  }

  async function refresh() {
    try {
      const s = await (await fetch('/api/status')).json();
      $('version').textContent = s.version;
      $('now').textContent = s.stationName;
      $('state').textContent = s.playing ? '▶ Грає' : '⏸ Пауза';
      $('rssi').textContent = s.rssi;
      if (!dragging) {
        $('vol').value = s.volume;
        $('volLabel').textContent = s.volume;
      }
      if (s.station !== current) {
        current = s.station;
        highlight();
      }
    } catch (e) {
      $('msg').textContent = 'Немає зв\'язку з радіо';
    }
  }

  async function sync() {
    if (!confirm('Завантажити список станцій з GitHub?\nПоточний список на радіо буде замінено.')) return;
    $('msg').textContent = 'Синхронізація…';
    await post('/api/stations/sync');
    setTimeout(async () => {
      await loadStations();
      await refresh();
      $('msg').textContent = 'Список оновлено';
    }, 4000);
  }

  $('vol').addEventListener('input', (e) => {
    dragging = true;
    $('volLabel').textContent = e.target.value;
  });
  $('vol').addEventListener('change', async (e) => {
    await post('/api/volume', { value: e.target.value });
    dragging = false;
  });

  loadStations();
  refresh();
  setInterval(refresh, 2000);
</script>
</body>
</html>
)rawliteral";
