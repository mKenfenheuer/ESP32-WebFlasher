// Single-page web UI, served from flash. No external assets, so it also works
// when the flasher runs its own access point without internet access.
#pragma once

#include <Arduino.h>

static const char INDEX_HTML[] PROGMEM = R"HTML(<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>ESP32 Web Flasher</title>
<style>
:root{--bg:#f4f5f7;--card:#fff;--text:#1d2330;--muted:#6b7385;--line:#e2e5eb;--accent:#2563eb;--accent-text:#fff;
--ok:#15803d;--ok-bg:#dcfce7;--err:#b91c1c;--err-bg:#fee2e2;--busy:#1d4ed8;--busy-bg:#dbeafe;--mono:ui-monospace,SFMono-Regular,Menlo,Consolas,monospace;--term:#0f141c;--term-text:#d7dde8}
@media (prefers-color-scheme:dark){:root{--bg:#0f1218;--card:#171b24;--text:#e5e8ef;--muted:#8b93a7;--line:#2a303d;--accent:#3b82f6;
--ok:#4ade80;--ok-bg:#14301f;--err:#f87171;--err-bg:#3a1717;--busy:#93c5fd;--busy-bg:#172554;--term:#0b0e13}}
*{box-sizing:border-box}
body{margin:0;font:14px/1.45 system-ui,-apple-system,Segoe UI,Roboto,sans-serif;background:var(--bg);color:var(--text)}
header{display:flex;align-items:center;justify-content:space-between;gap:12px;padding:14px 22px;border-bottom:1px solid var(--line);background:var(--card)}
header h1{font-size:17px;margin:0;font-weight:650}
header .host{color:var(--muted);font-size:13px}
a{color:var(--accent);text-decoration:none}a:hover{text-decoration:underline}
main{display:grid;grid-template-columns:minmax(0,1.15fr) minmax(0,1fr);gap:16px;padding:16px 22px;max-width:1400px;margin:0 auto}
@media (max-width:980px){main{grid-template-columns:1fr}}
.col{display:flex;flex-direction:column;gap:16px;min-width:0}
.card{background:var(--card);border:1px solid var(--line);border-radius:10px;padding:16px}
.card h2{font-size:14px;margin:0 0 12px;font-weight:650;display:flex;align-items:center;gap:8px}
.card h2 .spacer{flex:1}
.row{display:flex;flex-wrap:wrap;gap:10px;align-items:center}
.muted{color:var(--muted)}
.small{font-size:12px}
button{font:inherit;border:1px solid var(--line);background:var(--card);color:var(--text);border-radius:7px;padding:7px 13px;cursor:pointer}
button:hover:not(:disabled){border-color:var(--accent)}
button:disabled{opacity:.5;cursor:default}
button.primary{background:var(--accent);border-color:var(--accent);color:var(--accent-text);font-weight:600}
button.danger{color:var(--err)}
button.icon{padding:3px 8px}
input,select{font:inherit;color:var(--text);background:var(--bg);border:1px solid var(--line);border-radius:6px;padding:6px 8px}
input[type=checkbox]{width:16px;height:16px;accent-color:var(--accent)}
label.opt{display:flex;flex-direction:column;gap:4px;font-size:12px;color:var(--muted)}
label.chk{display:flex;align-items:center;gap:6px}
.badge{display:inline-block;padding:2px 9px;border-radius:999px;font-size:12px;font-weight:600;background:var(--line);color:var(--muted)}
.badge.ok{background:var(--ok-bg);color:var(--ok)}.badge.error{background:var(--err-bg);color:var(--err)}.badge.busy{background:var(--busy-bg);color:var(--busy)}
.target{display:grid;grid-template-columns:auto 1fr;gap:4px 16px;margin-bottom:12px}
.target dt{color:var(--muted)}.target dd{margin:0;font-weight:500;overflow-wrap:anywhere}
.progress{height:10px;background:var(--line);border-radius:999px;overflow:hidden;margin:6px 0 4px}
.progress>div{height:100%;width:0;background:var(--accent);transition:width .3s}
.progress.ok>div{background:var(--ok)}.progress.error>div{background:var(--err)}
.options{display:flex;flex-wrap:wrap;gap:14px;align-items:flex-end;padding:12px 0;margin:12px 0;border-top:1px solid var(--line);border-bottom:1px solid var(--line)}
table{width:100%;border-collapse:collapse}
th,td{text-align:left;padding:7px 6px;border-bottom:1px solid var(--line)}
th{font-size:12px;color:var(--muted);font-weight:600}
td.mono,.mono{font-family:var(--mono);font-size:13px}
.num{text-align:right;white-space:nowrap}
.empty{color:var(--muted);text-align:center;padding:18px}
.drop{border:1.5px dashed var(--line);border-radius:9px;padding:16px;text-align:center;color:var(--muted);margin-top:12px;cursor:pointer}
.drop.over{border-color:var(--accent);color:var(--accent)}
.pending{margin-top:10px}
.pending input.off{width:100px;font-family:var(--mono)}
.storage{height:6px;background:var(--line);border-radius:999px;overflow:hidden;flex:1;min-width:80px}
.storage>div{height:100%;background:var(--muted)}
pre.term{background:var(--term);color:var(--term-text);font:12px/1.45 var(--mono);border-radius:8px;padding:10px 12px;margin:0;height:260px;overflow:auto;white-space:pre-wrap;word-break:break-all}
pre.term.log{height:200px}
details summary{cursor:pointer;font-weight:650}
.grid2{display:grid;grid-template-columns:repeat(auto-fill,minmax(150px,1fr));gap:10px;margin-top:12px}
.grid2 input{width:100%}
.toast{position:fixed;right:18px;bottom:18px;max-width:420px;padding:11px 15px;border-radius:9px;background:var(--text);color:var(--bg);box-shadow:0 6px 24px rgba(0,0,0,.25);opacity:0;transform:translateY(10px);transition:.25s;pointer-events:none;z-index:9}
.toast.show{opacity:1;transform:none}
.toast.error{background:var(--err);color:#fff}
.hint{font-size:12px;color:var(--muted);margin-top:8px}
.wifistate{margin-top:12px;padding:8px 10px;border-radius:7px;background:var(--bg);font-size:13px}
</style>
</head>
<body>
<header>
  <h1>ESP32 Web Flasher</h1>
  <span class="host"><span id="host">connecting...</span> · <a href="#wifiCard">WiFi</a> · <a href="#wiringCard">Wiring</a></span>
</header>
<main>
<div class="col">
  <section class="card">
    <h2>Target <span class="spacer"></span><span class="badge" id="state">idle</span></h2>
    <dl class="target">
      <dt>Chip</dt><dd id="chip">not detected</dd>
      <dt>Status</dt><dd id="phase">Idle</dd>
      <dt>Wiring</dt><dd id="wiringSummary" class="small">...</dd>
    </dl>
    <div class="progress" id="bar"><div></div></div>
    <div class="row small muted"><span id="pct">&nbsp;</span><span class="spacer" style="flex:1"></span><span id="bytes"></span></div>
    <div class="options">
      <label class="opt">Baud rate
        <select id="baud"><option>115200</option><option>230400</option><option selected>460800</option><option>921600</option></select></label>
      <label class="opt">Flash size
        <select id="flashSize"><option value="1048576">1 MB</option><option value="2097152">2 MB</option><option value="4194304" selected>4 MB</option><option value="8388608">8 MB</option><option value="16777216">16 MB</option><option value="33554432">32 MB</option></select></label>
      <label class="chk"><input type="checkbox" id="verify" checked> Verify (MD5)</label>
      <label class="chk"><input type="checkbox" id="resetAfter" checked> Reset after flashing</label>
    </div>
    <div class="row">
      <button class="primary" id="btnFlash">Flash selected images</button>
      <button id="btnDetect">Detect chip</button>
      <button id="btnReset">Reset target</button>
      <button class="danger" id="btnCancel" hidden>Cancel</button>
    </div>
  </section>

  <section class="card">
    <h2>Firmware images <span class="spacer"></span>
      <span class="small muted" id="fsText"></span><span class="storage" style="max-width:120px"><div id="fsBar"></div></span></h2>
    <table>
      <thead><tr><th style="width:28px"></th><th>Offset</th><th>File</th><th class="num">Size</th><th style="width:40px"></th></tr></thead>
      <tbody id="files"><tr><td colspan="5" class="empty">Loading...</td></tr></tbody>
    </table>
    <div class="drop" id="drop">Drop .bin files here or click to choose<input type="file" id="fileInput" accept=".bin,application/octet-stream" multiple hidden></div>
    <div class="pending" id="pendingBox" hidden>
      <table><thead><tr><th>Offset</th><th>File</th><th class="num">Size</th><th style="width:40px"></th></tr></thead><tbody id="pending"></tbody></table>
      <div class="row" style="margin-top:10px"><button class="primary" id="btnDirect">Flash now (not stored)</button><button id="btnUpload">Store on flasher</button><button id="btnClearPending">Clear</button><span class="small muted" id="uploadStatus"></span></div>
      <div class="hint"><b>Flash now</b> streams the files straight into the target without storing them (any size). <b>Store on flasher</b> keeps them in the list above for flashing more boards later. Typical offsets: bootloader 0x1000 (ESP32, ESP32-S2), 0x0 (S3, C2, C3, C6, H2), 0x2000 (C5, P4); partition table 0x8000; boot_app0 0xe000; application 0x10000; merged image 0x0.</div>
    </div>
  </section>
  <section class="card" id="wiringCard">
    <h2>Target wiring</h2>
    <div class="grid2" id="pinFields"></div>
    <div class="row" style="margin-top:12px"><button class="primary" id="btnSavePins">Save wiring</button></div>
    <div class="hint">Connect GND of both boards. RX goes to the target's TX0, TX to its RX0. BOOT goes to the target's boot strapping pin: GPIO0 on ESP32, S2 and S3, GPIO9 on C2, C3, C6 and H2, GPIO28 on C5, GPIO35 on P4. EN and BOOT are optional: without EN, press RESET on the target when asked.</div>
  </section>
</div>

<div class="col">
  <section class="card">
    <h2>Serial monitor <span class="spacer"></span>
      <label class="chk small"><input type="checkbox" id="monOn"> enabled</label>
      <select id="monBaud" class="small"><option>9600</option><option>57600</option><option selected>115200</option><option>230400</option><option>460800</option><option>921600</option></select>
      <button class="icon small" id="btnMonClear">Clear</button></h2>
    <pre class="term" id="mon"></pre>
    <div class="hint">Shows the target's UART output while no job is running. After flashing, the boot log of the new firmware appears here.</div>
  </section>

  <section class="card">
    <h2>Log <span class="spacer"></span><button class="icon small" id="btnLogClear">Clear</button></h2>
    <pre class="term log" id="log"></pre>
  </section>

  <section class="card" id="wifiCard">
    <h2>WiFi</h2>
    <form onsubmit="return false">
    <div class="wifistate" id="wifiState">...</div>
    <div class="grid2">
      <label class="opt">Network (SSID)
        <span class="row" style="flex-wrap:nowrap;gap:6px"><input id="cfgSsid" list="ssidList" autocomplete="off" placeholder="empty: access point only"><button type="button" class="icon" id="btnScan">Scan</button></span>
        <datalist id="ssidList"></datalist></label>
      <label class="opt">Password<input id="cfgPass" type="password" autocomplete="new-password" placeholder="unchanged"></label>
      <label class="opt">Access point password<input id="cfgApPass" type="password" autocomplete="new-password" placeholder="unchanged"></label>
    </div>
    <div class="row" style="margin-top:12px"><button class="primary" id="btnSaveWifi">Save WiFi</button><button type="button" id="btnReboot">Restart flasher</button></div>
    </form>
    <div class="hint">Applies at once. The flasher joins this network; if the network is not found or rejects the password, it opens its own access point (shown above) and keeps retrying in the background. Leave the network empty for access point only.</div>
  </section>
</div>
</main>
<div class="toast" id="toast"></div>

<script>
const $ = id => document.getElementById(id);
const store = {
  get(k, d) { try { const v = localStorage.getItem('wf.' + k); return v === null ? d : JSON.parse(v); } catch (e) { return d; } },
  set(k, v) { try { localStorage.setItem('wf.' + k, JSON.stringify(v)); } catch (e) {} }
};
const hex = n => '0x' + n.toString(16).padStart(n < 0x10000 ? 4 : 5, '0');
const kb = n => n < 1024 ? n + ' B' : n < 1048576 ? (n / 1024).toFixed(1) + ' KB' : (n / 1048576).toFixed(2) + ' MB';

let files = [];
let selected = new Set(store.get('selected', []));
let pending = [];
let logSeq = 0, monPos = 0;
let lastState = null, lastJobId = null, chip = '';
let busy = false;

function toast(msg, isError) {
  const t = $('toast');
  t.textContent = msg;
  t.className = 'toast show' + (isError ? ' error' : '');
  clearTimeout(toast.timer);
  toast.timer = setTimeout(() => t.className = 'toast', isError ? 6000 : 3000);
}

async function api(path, params) {
  const opts = params ? { method: 'POST', body: new URLSearchParams(params) } : {};
  const res = await fetch(path, opts);
  let data = {};
  try { data = await res.json(); } catch (e) {}
  if (!res.ok || data.ok === false) throw new Error(data.error || res.statusText);
  return data;
}

// ---------- options persistence
for (const id of ['baud', 'flashSize']) {
  const el = $(id), v = store.get(id, null);
  if (v !== null) el.value = v;
  el.onchange = () => store.set(id, el.value);
}
for (const id of ['verify', 'resetAfter']) {
  const el = $(id), v = store.get(id, null);
  if (v !== null) el.checked = v;
  el.onchange = () => store.set(id, el.checked);
}

// ---------- images
function saveSelection() { store.set('selected', [...selected]); }

function renderFiles() {
  const tb = $('files');
  tb.innerHTML = '';
  if (!files.length) {
    tb.innerHTML = '<tr><td colspan="5" class="empty">No images stored yet. Upload one below.</td></tr>';
    return;
  }
  for (const f of files) {
    const tr = document.createElement('tr');
    const cb = document.createElement('input');
    cb.type = 'checkbox';
    cb.checked = selected.has(f.file);
    cb.onchange = () => { cb.checked ? selected.add(f.file) : selected.delete(f.file); saveSelection(); };
    const del = document.createElement('button');
    del.className = 'icon danger';
    del.title = 'Delete';
    del.textContent = '✕';
    del.onclick = async () => {
      if (!confirm('Delete ' + f.name + '?')) return;
      try { await api('/api/delete', { file: f.file }); selected.delete(f.file); saveSelection(); loadFiles(); }
      catch (e) { toast(e.message, true); }
    };
    const cells = [cb, hex(f.offset), f.name, kb(f.size), del];
    cells.forEach((c, i) => {
      const td = document.createElement('td');
      if (c instanceof Node) td.appendChild(c); else td.textContent = c;
      if (i === 1) td.className = 'mono';
      if (i === 3) td.className = 'num';
      tr.appendChild(td);
    });
    tb.appendChild(tr);
  }
}

async function loadFiles() {
  try {
    const d = await api('/api/files');
    files = d.files.sort((a, b) => a.offset - b.offset || a.name.localeCompare(b.name));
    const known = new Set(files.map(f => f.file));
    selected = new Set([...selected].filter(f => known.has(f)));
    saveSelection();
    renderFiles();
    $('fsText').textContent = kb(d.fsTotal - d.fsUsed) + ' free';
    $('fsBar').style.width = (100 * d.fsUsed / d.fsTotal).toFixed(1) + '%';
  } catch (e) { toast('Loading images failed: ' + e.message, true); }
}

function bootloaderOffset() {
  if (/^ESP32(-S2)?$/.test(chip)) return 0x1000;
  if (/^ESP32-(C5|P4)$/.test(chip)) return 0x2000;
  if (chip && chip !== 'unknown') return 0x0;
  return 0x1000;
}

function guessOffset(name) {
  const n = name.toLowerCase();
  if (/boot_app0|ota_?data/.test(n)) return 0xe000;
  if (/bootloader/.test(n)) return bootloaderOffset();
  if (/partition/.test(n)) return 0x8000;
  if (/merged|factory|full|combined/.test(n)) return 0x0;
  return 0x10000;
}

function addPending(list) {
  for (const file of list) pending.push({ file, offset: hex(guessOffset(file.name)) });
  renderPending();
}

function renderPending() {
  $('pendingBox').hidden = !pending.length;
  const tb = $('pending');
  tb.innerHTML = '';
  pending.forEach((p, idx) => {
    const tr = document.createElement('tr');
    const off = document.createElement('input');
    off.className = 'off';
    off.value = p.offset;
    off.oninput = () => p.offset = off.value.trim();
    const rm = document.createElement('button');
    rm.className = 'icon';
    rm.textContent = '✕';
    rm.onclick = () => { pending.splice(idx, 1); renderPending(); };
    [off, p.file.name, kb(p.file.size), rm].forEach((c, i) => {
      const td = document.createElement('td');
      if (c instanceof Node) td.appendChild(c); else td.textContent = c;
      if (i === 2) td.className = 'num';
      tr.appendChild(td);
    });
    tb.appendChild(tr);
  });
}

function uploadOne(p, onProgress) {
  return new Promise((resolve, reject) => {
    const fd = new FormData();
    fd.append('file', p.file, p.file.name);
    const xhr = new XMLHttpRequest();
    xhr.open('POST', '/api/upload?offset=' + encodeURIComponent(p.offset));
    xhr.upload.onprogress = e => e.lengthComputable && onProgress(e.loaded / e.total);
    xhr.onload = () => {
      let d = {};
      try { d = JSON.parse(xhr.responseText); } catch (e) {}
      xhr.status === 200 && d.ok ? resolve(d) : reject(new Error(d.error || ('HTTP ' + xhr.status)));
    };
    xhr.onerror = () => reject(new Error('network error'));
    xhr.send(fd);
  });
}

function pendingOffsetsValid() {
  for (const p of pending) {
    if (!/^(0x[0-9a-f]+|\d+)$/i.test(p.offset) || Number(p.offset) % 0x1000) {
      toast(p.file.name + ': offset must be a multiple of 0x1000', true);
      return false;
    }
  }
  return true;
}

// Stores all pending files on the flasher.
async function uploadAll() {
  if (!pending.length || !pendingOffsetsValid()) return;
  $('btnUpload').disabled = $('btnDirect').disabled = true;
  try {
    while (pending.length) {
      const p = pending[0];
      const d = await uploadOne(p, f => $('uploadStatus').textContent = p.file.name + ' ' + Math.round(f * 100) + '%');
      // Select the new image and deselect any other image at the same offset.
      for (const f of files) if (f.offset === Number(p.offset)) selected.delete(f.file);
      selected.add(d.file);
      saveSelection();
      pending.shift();
      renderPending();
      await loadFiles();
    }
    $('uploadStatus').textContent = '';
    toast('Stored on the flasher');
  } catch (e) {
    $('uploadStatus').textContent = '';
    toast('Upload failed: ' + e.message, true);
  } finally {
    $('btnUpload').disabled = $('btnDirect').disabled = busy;
  }
}

// Streams all pending files straight to the target; nothing is stored. The
// flasher answers once the job is done. Its web server is busy meanwhile, so
// progress comes from the upload itself (which runs at flash speed).
let directRunning = false;
function flashDirect() {
  if (!pending.length || !pendingOffsetsValid()) return;
  const list = pending.slice();
  const q = new URLSearchParams({
    offsets: list.map(p => p.offset).join(','),
    sizes: list.map(p => p.file.size).join(','),
    names: list.map(p => p.file.name.replace(/,/g, '_')).join(','),
    baud: $('baud').value, flashSize: $('flashSize').value,
    verify: $('verify').checked ? 1 : 0, reset: $('resetAfter').checked ? 1 : 0
  });
  const fd = new FormData();
  for (const p of list) fd.append('file', p.file, p.file.name);
  const total = list.reduce((n, p) => n + p.file.size, 0);
  const t0 = Date.now();
  directRunning = true;
  for (const id of ['btnDirect', 'btnUpload', 'btnFlash', 'btnDetect', 'btnReset']) $(id).disabled = true;
  const show = (phase, frac) => {
    $('state').textContent = 'busy'; $('state').className = 'badge busy';
    $('phase').textContent = phase;
    $('bar').className = 'progress';
    $('bar').firstElementChild.style.width = Math.floor(frac * 100) + '%';
    $('pct').textContent = Math.floor(frac * 100) + '%';
    $('bytes').textContent = kb(Math.round(frac * total)) + ' / ' + kb(total) + ' \u00b7 ' + ((Date.now() - t0) / 1000).toFixed(1) + ' s';
  };
  show('Connecting to target...', 0);
  const xhr = new XMLHttpRequest();
  xhr.open('POST', '/api/flash-direct?' + q);
  xhr.upload.onprogress = e => {
    if (!e.lengthComputable) return;
    const f = e.loaded / e.total;
    show(f < 1 ? 'Flashing directly (not stored)' : 'Finishing and verifying...', Math.min(f, 0.99));
  };
  const done = (ok, msg) => {
    directRunning = false;
    $('uploadStatus').textContent = '';
    if (ok) { pending = []; renderPending(); toast('Flashed ' + list.length + ' file' + (list.length > 1 ? 's' : '') + ' directly'); }
    else toast('Direct flash failed: ' + msg, true);
    poll();
  };
  xhr.onload = () => {
    let d = {};
    try { d = JSON.parse(xhr.responseText); } catch (e) {}
    done(xhr.status === 200 && d.ok, d.error || ('HTTP ' + xhr.status));
  };
  xhr.onerror = () => done(false, 'network error');
  xhr.send(fd);
}

const drop = $('drop');
drop.onclick = () => $('fileInput').click();
$('fileInput').onchange = e => { addPending(e.target.files); e.target.value = ''; };
drop.ondragover = e => { e.preventDefault(); drop.classList.add('over'); };
drop.ondragleave = () => drop.classList.remove('over');
drop.ondrop = e => { e.preventDefault(); drop.classList.remove('over'); addPending(e.dataTransfer.files); };
$('btnUpload').onclick = uploadAll;
$('btnDirect').onclick = flashDirect;
$('btnClearPending').onclick = () => { pending = []; renderPending(); };

// ---------- jobs
async function startFlash(fileNames) {
  try {
    await api('/api/flash', {
      files: fileNames.join(','),
      baud: $('baud').value, flashSize: $('flashSize').value,
      verify: $('verify').checked ? 1 : 0, reset: $('resetAfter').checked ? 1 : 0
    });
    poll();
  } catch (e) { toast(e.message, true); }
}
$('btnFlash').onclick = () => {
  const chosen = files.filter(f => selected.has(f.file)).map(f => f.file);
  if (!chosen.length) return toast('Select at least one image', true);
  startFlash(chosen);
};
$('btnDetect').onclick = () => api('/api/detect', {}).then(poll).catch(e => toast(e.message, true));
$('btnReset').onclick = () => api('/api/reset', {}).then(poll).catch(e => toast(e.message, true));
$('btnCancel').onclick = () => {
  if (!confirm('Cancel the job? The region being written stays erased, so the target will not boot until it is flashed again.')) return;
  api('/api/cancel', {}).catch(e => toast(e.message, true));
};

// ---------- monitor & log
function monitorParams(clear) {
  return { enabled: $('monOn').checked ? 1 : 0, baud: $('monBaud').value, clear: clear ? 1 : 0 };
}
$('monOn').onchange = () => api('/api/monitor', monitorParams()).then(poll).catch(e => toast(e.message, true));
$('monBaud').onchange = $('monOn').onchange;
$('btnMonClear').onclick = () => { $('mon').textContent = ''; monPos = 0; api('/api/monitor', monitorParams(true)).catch(() => {}); };
$('btnLogClear').onclick = () => $('log').textContent = '';

function appendTerm(el, text, max) {
  if (!text) return;
  const atBottom = el.scrollHeight - el.scrollTop - el.clientHeight < 30;
  el.textContent += text;
  if (el.textContent.length > max) el.textContent = el.textContent.slice(-max * 0.8);
  if (atBottom) el.scrollTop = el.scrollHeight;
}

// ---------- status polling
let pollTimer = null, monitorSynced = false;
async function poll() {
  clearTimeout(pollTimer);
  // During a direct flash the request itself shows the progress.
  if (directRunning) { pollTimer = setTimeout(poll, 1000); return; }
  let next = 1000;
  try {
    const s = await api('/api/status?log=' + logSeq + '&mon=' + monPos);
    if (directRunning) { pollTimer = setTimeout(poll, 1000); return; }
    busy = s.state === 'busy';
    next = busy ? 400 : s.monitor.enabled ? 300 : 1000;

    const st = $('state');
    st.textContent = s.state;
    st.className = 'badge ' + (s.state === 'idle' ? '' : s.state);
    chip = s.chip || '';
    $('chip').textContent = chip || 'not detected';
    $('phase').textContent = s.state === 'error' && s.error ? 'Failed: ' + s.error : s.phase;

    const pct = s.total ? Math.floor(100 * s.done / s.total) : (s.state === 'ok' ? 100 : 0);
    $('bar').className = 'progress ' + (s.state === 'ok' || s.state === 'error' ? s.state : '');
    $('bar').firstElementChild.style.width = pct + '%';
    $('pct').textContent = s.total ? pct + '%' : ' ';
    $('bytes').textContent = s.total ? kb(s.done) + ' / ' + kb(s.total) + ' · ' + (s.elapsedMs / 1000).toFixed(1) + ' s' : '';

    for (const id of ['btnFlash', 'btnDetect', 'btnReset', 'btnUpload', 'btnDirect']) $(id).disabled = busy;
    $('btnCancel').hidden = !busy;

    if (s.log.length) appendTerm($('log'), s.log.join('\n') + '\n', 50000);
    logSeq = s.logSeq;
    if (s.monitor.pos < monPos) monPos = 0;
    appendTerm($('mon'), s.monitor.text, 200000);
    monPos = s.monitor.pos;
    if (!monitorSynced) {
      $('monOn').checked = s.monitor.enabled;
      $('monBaud').value = String(s.monitor.baud);
      monitorSynced = true;
    }

    if (lastJobId !== null && !busy && (lastState === 'busy' || s.jobId !== lastJobId)) {
      if (s.state === 'ok') toast('Job finished');
      if (s.state === 'error') toast('Job failed: ' + s.error, true);
    }
    lastState = s.state;
    lastJobId = s.jobId;
    document.title = (busy && s.total ? pct + '% · ' : '') + 'ESP32 Web Flasher';
  } catch (e) {
    $('state').textContent = 'offline';
    $('state').className = 'badge error';
    next = 2000;
  }
  pollTimer = setTimeout(poll, next);
}

// ---------- settings
function describeWifi(w) {
  const parts = [];
  if (w.connected) parts.push('WiFi ' + w.ssid + ' · ' + w.ip + ' (' + w.rssi + ' dBm)');
  else if (w.ssid) parts.push('WiFi ' + w.ssid + ': ' + (w.lastError || 'connecting...'));
  if (w.apActive) parts.push('Access point ' + w.apSsid + ' · ' + w.apIp + (w.apClients ? ' (' + w.apClients + ' client' + (w.apClients > 1 ? 's' : '') + ')' : ''));
  return parts.join(' · ') || 'WiFi not configured';
}

const PIN_FIELDS = [
  { key: 'rx', label: 'RX (to target TX0)', optional: false },
  { key: 'tx', label: 'TX (to target RX0)', optional: false },
  { key: 'en', label: 'EN (to target EN)', optional: true },
  { key: 'boot', label: 'BOOT (to target IO0)', optional: true },
];
let pinLabels = {};
const pinName = g => g < 0 ? 'not connected' : (pinLabels[g] ? pinLabels[g] + ' · GPIO' + g : 'GPIO' + g);

function renderPinFields(pins) {
  const box = $('pinFields');
  box.innerHTML = '';
  const labeled = Object.keys(pinLabels).map(Number).sort((a, b) => a - b);
  for (const f of PIN_FIELDS) {
    const lab = document.createElement('label');
    lab.className = 'opt';
    lab.textContent = f.label;
    let el;
    if (labeled.length) {
      // Board with known pin names: offer its header pins.
      el = document.createElement('select');
      const opts = (f.optional ? [-1] : []).concat(labeled);
      if (!opts.includes(pins[f.key])) opts.push(pins[f.key]);
      for (const g of opts) {
        const o = document.createElement('option');
        o.value = g;
        o.textContent = pinName(g);
        el.appendChild(o);
      }
    } else {
      el = document.createElement('input');
      el.type = 'number';
      el.min = f.optional ? -1 : 0;
      el.placeholder = f.optional ? '-1: not connected' : '';
    }
    el.id = 'pin_' + f.key;
    el.value = pins[f.key];
    lab.appendChild(el);
    box.appendChild(lab);
  }
}

let configLoaded = false;
async function loadConfig() {
  try {
    const c = await api('/api/config');
    $('host').textContent = describeWifi(c.wifi) + ' · ' + c.hostChip;
    const w = c.wifi;
    let st = w.ssid ? (w.connected ? 'Connected to ' + w.ssid + ', IP ' + w.ip + ', ' + w.rssi + ' dBm.'
                                   : 'Not connected to ' + w.ssid + (w.lastError ? ' (' + w.lastError + ')' : '') + ', retrying in the background.')
                    : 'No network set.';
    st += w.apActive ? ' Access point ' + w.apSsid + ' is open (' + w.apIp + ').' : ' Access point ' + w.apSsid + ' is closed.';
    $('wifiState').textContent = st;
    pinLabels = c.pinLabels || {};
    const p = c.pins;
    $('wiringSummary').textContent = 'RX ' + pinName(p.rx) + ', TX ' + pinName(p.tx) + ', EN ' + pinName(p.en) + ', BOOT ' + pinName(p.boot);
    if (!configLoaded) {  // don't overwrite fields while the user edits them
      $('cfgSsid').value = c.ssid;
      $('cfgPass').placeholder = c.hasPass ? 'unchanged' : 'none';
      renderPinFields(p);
      configLoaded = true;
    }
  } catch (e) { $('host').textContent = 'offline'; }
}
setInterval(loadConfig, 5000);

$('btnScan').onclick = async () => {
  const b = $('btnScan');
  b.disabled = true; b.textContent = 'Scanning...';
  try {
    for (let i = 0; i < 30; i++) {
      const d = await api('/api/scan');
      if (!d.running) {
        const nets = (d.networks || []).sort((a, b) => b.rssi - a.rssi);
        $('ssidList').innerHTML = '';
        for (const n of nets) {
          const o = document.createElement('option');
          o.value = n.ssid;
          o.label = n.rssi + ' dBm' + (n.open ? ', open' : '');
          $('ssidList').appendChild(o);
        }
        toast(nets.length + ' network' + (nets.length === 1 ? '' : 's') + ' found; pick one in the SSID field');
        $('cfgSsid').focus();
        break;
      }
      await new Promise(r => setTimeout(r, 700));
    }
  } catch (e) { toast('Scan failed: ' + e.message, true); }
  b.disabled = false; b.textContent = 'Scan';
};

$('btnSaveWifi').onclick = async () => {
  const p = { ssid: $('cfgSsid').value.trim() };
  if ($('cfgPass').value) p.pass = $('cfgPass').value;
  if ($('cfgApPass').value) p.appass = $('cfgApPass').value;
  try {
    await api('/api/config', p);
    toast(p.ssid ? 'Saved. Connecting to ' + p.ssid + '. If that fails, the access point opens (again).' : 'Saved. Access point only.');
    $('cfgPass').value = ''; $('cfgApPass').value = '';
    configLoaded = false;
    setTimeout(loadConfig, 1500);
  } catch (e) { toast(e.message, true); }
};

$('btnSavePins').onclick = async () => {
  const p = {};
  for (const f of PIN_FIELDS) {
    const v = $('pin_' + f.key).value.trim();
    p[f.key] = v === '' ? -1 : v;
  }
  try {
    await api('/api/config', p);
    toast('Wiring saved');
    configLoaded = false;
    loadConfig();
  } catch (e) { toast(e.message, true); }
};
$('btnReboot').onclick = () => confirm('Restart the flasher?') && api('/api/reboot', {}).then(() => toast('Restarting...')).catch(() => {});

loadConfig();
loadFiles();
poll();
</script>
</body>
</html>
)HTML";
