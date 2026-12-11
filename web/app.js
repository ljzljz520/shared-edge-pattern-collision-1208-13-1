'use strict';

/* 二维排样台面前端：所有冲突判定均来自原生 /api/*，Canvas 只负责拾取与绘制。 */

const $ = (id) => document.getElementById(id);

const VERDICT_CN = {
  none: '无接触',
  vertex_touch: '顶点相触',
  edge_touch: '共边贴合',
  overlap: '侵入冲突',
};
const CATEGORY_CN = {
  edge_touch: '贴共边 ×20',
  vertex_touch: '碰顶点 ×20',
  intrusion: '侵入 0.1mm ×20',
};
const ZONE_COLORS = { ZONE_A: '#4c8dff', ZONE_B: '#a371f7' };
const MARKER_COLOR = {
  overlap: '#ff5252',
  edge_touch: '#35d0c6',
  vertex_touch: '#ffb020',
};

const canvas = $('board');
const ctx = canvas.getContext('2d');

const state = {
  mode: 'table',
  scene: null,
  baseP3: null,
  pairMap: new Map(),
  samples: null,
  records: new Map(),
  verifyRunning: false,
  benchRunning: false,
  view: { scale: 1, fitScale: 1, ox: 0, oy: 0, w: 0, h: 0, dpr: 1 },
  selectedId: null,
  hoverId: null,
  focusKey: null,
  drag: null,
  pointer: { sx: 0, sy: 0 },
  lastWarning: null,
  dragDelta: { dx: 0, dy: 0 },
  latencies: [],
  queuedJob: null,
  moveBusy: false,
  autoRunning: false,
  toastTimer: null,
  cutTicket: null,
  cutWithdrawn: [],
};

/* ---------------- 通用工具 ---------------- */

function esc(s) {
  return String(s == null ? '' : s)
    .replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;')
    .replace(/"/g, '&quot;').replace(/'/g, '&#39;');
}

function pairKey(a, b) {
  return [a, b].sort().join('|');
}

function percentile(sorted, p) {
  if (!sorted.length) return 0;
  const pos = p * (sorted.length - 1);
  const lo = Math.floor(pos), hi = Math.ceil(pos);
  if (lo === hi) return sorted[lo];
  return sorted[lo] * (1 - (pos - lo)) + sorted[hi] * (pos - lo);
}

function statsOf(values) {
  const s = [...values].sort((a, b) => a - b);
  return {
    p50: percentile(s, 0.5),
    p95: percentile(s, 0.95),
    p99: percentile(s, 0.99),
    max: s[s.length - 1] || 0,
  };
}

function showToast(msg, kind) {
  const t = $('toast');
  t.textContent = msg;
  t.className = 'toast' + (kind ? ' ' + kind : '');
  t.classList.remove('hidden');
  clearTimeout(state.toastTimer);
  state.toastTimer = setTimeout(() => t.classList.add('hidden'), 3600);
}

function setEngineOnline(online) {
  const pill = $('engineStatus');
  pill.textContent = online ? '原生内核在线' : '内核连接中断';
  pill.classList.toggle('off', !online);
}

function downloadFile(filename, content, mime) {
  const blob = new Blob([content], { type: mime });
  const url = URL.createObjectURL(blob);
  const a = document.createElement('a');
  a.href = url;
  a.download = filename;
  document.body.appendChild(a);
  a.click();
  a.remove();
  setTimeout(() => URL.revokeObjectURL(url), 5000);
}

/* ---------------- 坐标变换 ---------------- */

function toWorld(sx, sy) {
  const v = state.view;
  return { x: (sx - v.ox) / v.scale, y: (v.oy - sy) / v.scale };
}

function toScreen(x, y) {
  const v = state.view;
  return { sx: v.ox + x * v.scale, sy: v.oy - y * v.scale };
}

function resizeCanvas() {
  const wrap = $('tableView');
  const w = wrap.clientWidth || 800;
  const h = wrap.clientHeight || 560;
  const dpr = Math.min(2, window.devicePixelRatio || 1);
  canvas.width = Math.round(w * dpr);
  canvas.height = Math.round(h * dpr);
  state.view.w = w;
  state.view.h = h;
  state.view.dpr = dpr;
}

function fitView() {
  const v = state.view;
  let x0 = -150, x1 = 3350, y0 = -120, y1 = 1320;
  if (state.scene && state.scene.zones && state.scene.zones.length) {
    x0 = Math.min(...state.scene.zones.map((z) => z.x0Mm)) - 120;
    x1 = Math.max(...state.scene.zones.map((z) => z.x1Mm)) + 120;
    y0 = Math.min(...state.scene.zones.map((z) => z.y0Mm)) - 120;
    y1 = Math.max(...state.scene.zones.map((z) => z.y1Mm)) + 120;
  }
  const s = Math.min(v.w / (x1 - x0), v.h / (y1 - y0));
  v.scale = s;
  v.fitScale = s;
  v.ox = v.w / 2 - ((x0 + x1) / 2) * s;
  v.oy = v.h / 2 + ((y0 + y1) / 2) * s;
  updateZoomLabel();
}

function zoomAt(sx, sy, factor) {
  const v = state.view;
  const wx = (sx - v.ox) / v.scale;
  const wy = (v.oy - sy) / v.scale;
  const ns = Math.min(v.fitScale * 14, Math.max(v.fitScale * 0.3, v.scale * factor));
  v.scale = ns;
  v.ox = sx - wx * ns;
  v.oy = sy + wy * ns;
  updateZoomLabel();
}

function updateZoomLabel() {
  $('zoomLabel').textContent = Math.round((state.view.scale / state.view.fitScale) * 100) + '%';
}

/* ---------------- 几何拾取（仅用于选择，不参与判定） ---------------- */

function pointOnSegmentTol(px, py, ax, ay, bx, by, tolMm) {
  const dx = bx - ax, dy = by - ay;
  const len2 = dx * dx + dy * dy;
  if (len2 === 0) return Math.hypot(px - ax, py - ay) <= tolMm;
  let t = ((px - ax) * dx + (py - ay) * dy) / len2;
  t = Math.max(0, Math.min(1, t));
  const qx = ax + t * dx, qy = ay + t * dy;
  return Math.hypot(px - qx, py - qy) <= tolMm;
}

function hitPiece(wx, wy) {
  if (!state.scene) return null;
  const pieces = state.scene.pieces;
  for (let pi = pieces.length - 1; pi >= 0; --pi) {
    const pts = pieces[pi].contourMm;
    let inside = false;
    for (let i = 0, j = pts.length - 1; i < pts.length; j = i++) {
      const [x1, y1] = pts[j], [x2, y2] = pts[i];
      if (pointOnSegmentTol(wx, wy, x1, y1, x2, y2, 1.6)) return pieces[pi].id;
      if (((y1 > wy) !== (y2 > wy)) &&
          wx < ((x2 - x1) * (wy - y1)) / (y2 - y1) + x1) {
        inside = !inside;
      }
    }
    if (inside) return pieces[pi].id;
  }
  return null;
}

/* ---------------- API 与状态合并 ---------------- */

async function fetchJson(url, options) {
  const res = await fetch(url, options);
  const data = await res.json().catch(() => null);
  return { res, data };
}

function applyExport(exp) {
  state.scene = exp;
  state.pairMap.clear();
  for (const r of exp.results || []) {
    state.pairMap.set(pairKey(r.a, r.b), r);
  }
  renderPairLists();
  renderSceneInfo();
}

function recordLatency(ms) {
  state.latencies.push(ms);
  if (state.latencies.length > 600) state.latencies.shift();
  updatePerfPanel(statsOf(state.latencies));
}

function updatePerfPanel(st) {
  $('p50').textContent = st.p50.toFixed(2) + ' ms';
  const p95El = $('p95');
  p95El.textContent = st.p95.toFixed(2) + ' ms';
  p95El.style.color = st.p95 < 35 ? 'var(--green)' : 'var(--red)';
  const bar = $('p95bar');
  bar.style.width = Math.min(100, (st.p95 / 35) * 100) + '%';
  bar.style.background = st.p95 < 35 ? 'var(--green)' : 'var(--red)';
}

function renderMetrics(warning) {
  if (!warning) return;
  $('mPiece').textContent = warning.movedId || '—';
  $('mCand').textContent = warning.local ? warning.local.candidates : '—';
  $('mCalls').textContent = warning.local ? warning.local.nativeCalls : '—';
  $('mCoreUs').textContent = warning.local ? Number(warning.local.wallUs).toFixed(2) + ' µs' : '—';
}

async function postMove(id, pointsMm, opts = {}) {
  const t0 = performance.now();
  const { res, data } = await fetchJson('/api/move', {
    method: 'POST',
    headers: { 'content-type': 'application/json' },
    body: JSON.stringify({ id, pointsMm }),
  });
  const ms = performance.now() - t0;
  if (!res.ok || !data || !data.ok) {
    throw new Error((data && data.error) || ('HTTP ' + res.status));
  }
  applyExport(data.export);
  state.lastWarning = data.warning;
  renderMetrics(data.warning);
  if (opts.track !== false) recordLatency(ms);
  renderHud();
  setEngineOnline(true);
  return { data, ms };
}

/* 拖拽请求合并：同一时刻只保留一个在途请求，排队中的永远是最新姿势。 */
function requestMove(id, pose) {
  state.queuedJob = { id, pose };
  if (state.moveBusy) return;
  state.moveBusy = true;
  (async () => {
    while (state.queuedJob) {
      const job = state.queuedJob;
      state.queuedJob = null;
      try {
        await postMove(job.id, job.pose);
      } catch (e) {
        showToast('拖拽判定请求失败：' + e.message, 'bad');
        setEngineOnline(false);
      }
    }
    state.moveBusy = false;
  })();
}

async function runEvaluateAll() {
  const btn = $('btnBatch');
  btn.disabled = true;
  const oldText = btn.textContent;
  btn.textContent = '批量过检中…';
  try {
    const t0 = performance.now();
    const { res, data } = await fetchJson('/api/evaluate-all', { method: 'POST' });
    const ms = performance.now() - t0;
    if (!res.ok || !data || !data.ok) throw new Error((data && data.error) || 'HTTP ' + res.status);
    applyExport(data.export);
    state.lastWarning = data.warning;
    renderMetrics(data.warning);
    renderHud();
    const c = data.warning.conflicts.length;
    showToast(`批量全量过检完成：${data.warning.pairs.length} 对（同一原生内核，耗时 ${ms.toFixed(0)}ms 含网络）；冲突 ${c} 对`, c ? 'bad' : 'good');
  } catch (e) {
    showToast('批量过检失败：' + e.message, 'bad');
  } finally {
    btn.disabled = false;
    btn.textContent = oldText;
  }
}

async function reloadScene() {
  if (!state.baseP3) {
    const { data } = await fetchJson('/api/scene/accept');
    if (!data) return;
    state.baseP3 = data.pieces.find((p) => p.id === 'P3').contourMm.map((p) => [...p]);
    applyExport(data);
  }
  try {
    await postMove('P3', state.baseP3.map((p) => [...p]));
    state.focusKey = null;
    fitView();
    showToast('验收场景已复位：P3 回到与 P2 恰共边的旧位置', 'good');
  } catch (e) {
    showToast('复位失败：' + e.message, 'bad');
  }
}

/* ---------------- 侧边列表 / 场景信息 / HUD ---------------- */

function makePairItem(p, kind) {
  const li = document.createElement('li');
  li.className = 'pair-item ' + (p.conflict ? 'conflict' : p.verdict === 'edge_touch' ? 'edge' : 'point');
  li.dataset.key = pairKey(p.a, p.b);
  const tagClass = p.conflict ? 'tag-conflict' : p.verdict === 'edge_touch' ? 'tag-edge' : 'tag-point';
  const tagText = p.conflict ? '冲突' : VERDICT_CN[p.verdict] || p.verdict;
  const line = document.createElement('div');
  line.className = 'pair-line';
  const names = document.createElement('span');
  names.textContent = `${p.a} ↔ ${p.b}`;
  const tag = document.createElement('span');
  tag.className = 'pair-tag ' + tagClass;
  tag.textContent = tagText;
  line.appendChild(names);
  line.appendChild(tag);
  li.appendChild(line);

  const meta = document.createElement('div');
  meta.className = 'pair-meta';
  if (p.conflict) {
    meta.innerHTML = `侵入深度 <b style="color:var(--red)">${(p.depthUm / 1000).toFixed(3)} mm</b>（${p.depthUm} µm）`
      + ` · 接触点 ${p.contacts.length} · 边对检查 ${p.edgePairChecks}<br>`
      + `<span class="rid">${esc(p.resultId)}</span><br><span class="rid">digest ${esc(p.digest)}</span>`;
  } else {
    meta.innerHTML = `接触点 ${p.contacts.length} · 边对检查 ${p.edgePairChecks}<br>`
      + `<span class="rid">${esc(p.resultId)}</span>`;
  }
  li.appendChild(meta);
  li.title = '点击在台面定位该对';
  return li;
}

function renderPairLists() {
  const conflicts = [];
  const contacts = [];
  for (const p of state.pairMap.values()) {
    if (p.conflict) conflicts.push(p);
    else if (p.verdict === 'edge_touch' || p.verdict === 'vertex_touch') contacts.push(p);
  }
  const byKey = (a, b) => pairKey(a.a, a.b).localeCompare(pairKey(b.a, b.b));
  conflicts.sort(byKey);
  contacts.sort(byKey);

  const cList = $('conflictList');
  cList.replaceChildren();
  if (!conflicts.length) {
    const li = document.createElement('li');
    li.className = 'empty';
    li.textContent = '暂无冲突：贴边、碰点不会亮灯';
    cList.appendChild(li);
  } else {
    for (const p of conflicts) cList.appendChild(makePairItem(p));
  }
  $('conflictCount').textContent = String(conflicts.length);
  $('conflictCount').classList.toggle('danger', conflicts.length > 0);

  const tList = $('contactList');
  tList.replaceChildren();
  if (!contacts.length) {
    const li = document.createElement('li');
    li.className = 'empty';
    li.textContent = '拖动裁片后在此显示共边 / 碰点';
    tList.appendChild(li);
  } else {
    for (const p of contacts) tList.appendChild(makePairItem(p));
  }
  $('contactCount').textContent = String(contacts.length);
}

function renderSceneInfo() {
  const el = $('sceneInfo');
  if (!state.scene) { el.textContent = '载入中…'; return; }
  const zones = state.scene.zones || [];
  const pieces = state.scene.pieces || [];
  const zoneRows = zones.map((z) => `
    <div class="zone-row">
      <span class="dot" style="background:${ZONE_COLORS[z.id] || '#888'}"></span>
      <span><b>${esc(z.name || z.id)}</b> <code>${z.x0Mm}–${z.x1Mm} / ${z.y0Mm}–${z.y1Mm} mm</code></span>
    </div>`).join('');
  const rows = pieces.map((p) => {
    const zoneNames = (p.zones || []).map((zid) =>
      `<span style="color:${ZONE_COLORS[zid] || '#9aa7b8'}">${esc(zid.replace('ZONE_', '布区 '))}</span>`).join(' + ');
    const span = (p.zones || []).length > 1 ? ' <span class="span-badge">横跨双布区</span>' : '';
    return `<tr><td>${esc(p.id)}</td><td>${esc(p.name || '')}</td><td>${zoneNames}${span}</td></tr>`;
  }).join('');
  const s = state.scene.summary || {};
  el.innerHTML = `
    ${zoneRows}
    <table>${rows}</table>
    <div style="margin-top:8px">结果身份 evalId=<code>${state.scene.evalId}</code>
      · 出口条目 ${s.pairResults ?? state.pairMap.size} 对 · 冲突 ${s.conflicts ?? 0}</div>
    <div class="hint">P3 初始横跨 x=1600mm 接缝，可连续拖过两块布区；判定全部来自 <code>${esc(state.scene.core || 'nest.native.intersectContours')}</code></div>`;
}

function renderHud() {
  const hud = $('dragHud');
  const w = state.lastWarning;
  if (!w) { hud.classList.add('hidden'); return; }
  hud.classList.remove('hidden');
  const dragging = !!state.drag;
  const delta = state.dragDelta;
  const pairLines = (w.pairs || []).map((p) => {
    const cls = p.conflict ? 'bad' : (p.verdict === 'edge_touch' ? 'ok' : '');
    const extra = p.conflict ? ` · 侵入 ${(p.depthUm / 1000).toFixed(3)}mm` : '';
    return `<div><span class="${cls}">${esc(p.a)}↔${esc(p.b)}：${VERDICT_CN[p.verdict] || p.verdict}${extra}</span></div>`;
  }).join('');
  hud.innerHTML = `
    <div>当前片 <b>${esc(w.movedId || '—')}</b>${dragging
      ? `　平移 Δx=<b>${delta.dx.toFixed(2)}</b> Δy=<b>${delta.dy.toFixed(2)}</b> mm`
      : '　<span style="color:var(--text-faint)">最近一次姿势</span>'}</div>
    <div>局部候选 <b>${w.local.candidates}</b> · 原生求交 <b>${w.local.nativeCalls}</b> 次 · 内核 <b>${Number(w.local.wallUs).toFixed(2)}</b> µs</div>
    ${pairLines}`;
}

function focusPair(key) {
  const p = state.pairMap.get(key);
  state.focusKey = key;
  if (p && p.contacts && p.contacts.length) {
    const cx = p.contacts.reduce((s, c) => s + c.xMm, 0) / p.contacts.length;
    const cy = p.contacts.reduce((s, c) => s + c.yMm, 0) / p.contacts.length;
    const v = state.view;
    v.ox = v.w / 2 - cx * v.scale;
    v.oy = v.h / 2 + cy * v.scale;
  }
  if (p) state.selectedId = p.a;
}

/* ---------------- Canvas 绘制 ---------------- */

function drawGrid(v) {
  const tl = toWorld(0, 0);
  const br = toWorld(v.w, v.h);
  const wx0 = Math.min(tl.x, br.x), wx1 = Math.max(tl.x, br.x);
  const wy0 = Math.min(tl.y, br.y), wy1 = Math.max(tl.y, br.y);
  const steps = [10, 25, 50, 100, 250, 500, 1000, 2000];
  const minor = steps.find((st) => st * v.scale >= 42) || 2000;
  const major = minor * 5;

  ctx.lineWidth = 1;
  for (let x = Math.ceil(wx0 / minor) * minor; x <= wx1; x += minor) {
    const a = toScreen(x, wy0), b = toScreen(x, wy1);
    const isMajor = Math.round(x / major) * major === x;
    ctx.strokeStyle = isMajor ? 'rgba(140,165,205,0.13)' : 'rgba(140,165,205,0.055)';
    ctx.beginPath(); ctx.moveTo(a.sx, a.sy); ctx.lineTo(b.sx, b.sy); ctx.stroke();
  }
  for (let y = Math.ceil(wy0 / minor) * minor; y <= wy1; y += minor) {
    const a = toScreen(wx0, y), b = toScreen(wx1, y);
    const isMajor = Math.round(y / major) * major === y;
    ctx.strokeStyle = isMajor ? 'rgba(140,165,205,0.13)' : 'rgba(140,165,205,0.055)';
    ctx.beginPath(); ctx.moveTo(a.sx, a.sy); ctx.lineTo(b.sx, b.sy); ctx.stroke();
  }
}

function traceContour(pts) {
  const p0 = toScreen(pts[0][0], pts[0][1]);
  ctx.beginPath();
  ctx.moveTo(p0.sx, p0.sy);
  for (let i = 1; i < pts.length; ++i) {
    const p = toScreen(pts[i][0], pts[i][1]);
    ctx.lineTo(p.sx, p.sy);
  }
  ctx.closePath();
}

function drawZones() {
  const zones = state.scene ? state.scene.zones : [];
  for (const z of zones) {
    const color = ZONE_COLORS[z.id] || '#4c8dff';
    const corners = [[z.x0Mm, z.y0Mm], [z.x1Mm, z.y0Mm], [z.x1Mm, z.y1Mm], [z.x0Mm, z.y1Mm]];
    traceContour(corners);
    ctx.fillStyle = color + '12';
    ctx.fill();
    ctx.strokeStyle = color + '88';
    ctx.lineWidth = 1.4;
    ctx.setLineDash([7, 5]);
    ctx.stroke();
    ctx.setLineDash([]);

    const lp = toScreen(z.x0Mm + 10, z.y1Mm);
    ctx.font = '600 13px "PingFang SC","Microsoft YaHei","WenQuanYi Zen Hei",sans-serif';
    ctx.textAlign = 'left';
    ctx.textBaseline = 'middle';
    ctx.lineWidth = 4;
    ctx.strokeStyle = 'rgba(10,13,18,0.9)';
    ctx.strokeText(`${z.name || z.id}（${z.x0Mm}–${z.x1Mm} mm）`, lp.sx + 10, lp.sy - 12);
    ctx.fillStyle = color;
    ctx.fillText(`${z.name || z.id}（${z.x0Mm}–${z.x1Mm} mm）`, lp.sx + 10, lp.sy - 12);
  }
  if (zones.length >= 2) {
    const seamX = Math.max(...zones.map((z) => z.x0Mm)) === 1600 ? 1600 : null;
    if (seamX != null) {
      const za = zones.find((z) => z.x0Mm === seamX) || zones[1];
      const a = toScreen(seamX, za.y0Mm), b = toScreen(seamX, za.y1Mm);
      ctx.strokeStyle = 'rgba(163,113,247,0.85)';
      ctx.lineWidth = 2;
      ctx.setLineDash([10, 6]);
      ctx.beginPath(); ctx.moveTo(a.sx, a.sy); ctx.lineTo(b.sx, b.sy); ctx.stroke();
      ctx.setLineDash([]);
      const mp = toScreen(seamX, (za.y0Mm + za.y1Mm) / 2);
      ctx.font = '600 11px "PingFang SC","Microsoft YaHei","WenQuanYi Zen Hei",sans-serif';
      ctx.textAlign = 'left';
      ctx.lineWidth = 3.5;
      ctx.strokeStyle = 'rgba(10,13,18,0.9)';
      ctx.strokeText('布区接缝 x=1600', mp.sx + 8, mp.sy);
      ctx.fillStyle = '#c4a8ff';
      ctx.fillText('布区接缝 x=1600', mp.sx + 8, mp.sy);
    }
  }
}

function drawPieces() {
  if (!state.scene) return;
  const conflictIds = new Set();
  for (const p of state.pairMap.values()) if (p.conflict) { conflictIds.add(p.a); conflictIds.add(p.b); }

  for (const piece of state.scene.pieces) {
    const pts = piece.contourMm;
    if (!pts || pts.length < 3) continue;
    const isConf = conflictIds.has(piece.id);
    const isActive = piece.id === state.selectedId || (state.drag && state.drag.id === piece.id) || piece.id === state.hoverId;

    traceContour(pts);
    if (isConf) ctx.fillStyle = 'rgba(255,82,82,0.22)';
    else if (isActive) ctx.fillStyle = 'rgba(76,141,255,0.42)';
    else ctx.fillStyle = 'rgba(76,141,255,0.26)';
    ctx.fill();

    ctx.lineWidth = isConf ? 2.8 : isActive ? 2.4 : 1.7;
    ctx.strokeStyle = isConf ? '#ff5252' : isActive ? '#a9ccff' : '#4c8dff';
    ctx.stroke();

    let cx = 0, cy = 0;
    for (const [x, y] of pts) { cx += x; cy += y; }
    cx /= pts.length; cy /= pts.length;
    const lp = toScreen(cx, cy);
    ctx.textAlign = 'center';
    ctx.textBaseline = 'middle';
    const idY = piece.name ? lp.sy - 8 : lp.sy;
    ctx.font = '700 14px "JetBrains Mono",Consolas,monospace';
    ctx.lineWidth = 4;
    ctx.strokeStyle = 'rgba(8,11,16,0.9)';
    ctx.strokeText(piece.id, lp.sx, idY);
    ctx.fillStyle = isConf ? '#ffd7d7' : '#eaf1fb';
    ctx.fillText(piece.id, lp.sx, idY);
    if (piece.name) {
      ctx.font = '11px "PingFang SC","Microsoft YaHei","WenQuanYi Zen Hei",sans-serif';
      ctx.lineWidth = 3;
      ctx.strokeText(piece.name, lp.sx, lp.sy + 11);
      ctx.fillStyle = 'rgba(214,226,245,0.9)';
      ctx.fillText(piece.name, lp.sx, lp.sy + 11);
    }
  }
}

function drawMarkers(now) {
  for (const p of state.pairMap.values()) {
    if (!p.contacts || !p.contacts.length) continue;
    const color = MARKER_COLOR[p.verdict] || '#9aa7b8';
    const focused = pairKey(p.a, p.b) === state.focusKey;
    p.contacts.forEach((c, idx) => {
      const sp = toScreen(c.xMm, c.yMm);
      if (p.conflict) {
        const pulse = 1.5 * Math.sin(now / 180 + idx);
        ctx.strokeStyle = color;
        ctx.globalAlpha = 0.9;
        ctx.lineWidth = 2;
        ctx.beginPath(); ctx.arc(sp.sx, sp.sy, 6 + pulse, 0, Math.PI * 2); ctx.stroke();
        ctx.globalAlpha = 1;
        ctx.strokeStyle = '#ff8a8a';
        ctx.lineWidth = 1.6;
        const r = 9;
        ctx.beginPath();
        ctx.moveTo(sp.sx - r, sp.sy - r); ctx.lineTo(sp.sx + r, sp.sy + r);
        ctx.moveTo(sp.sx + r, sp.sy - r); ctx.lineTo(sp.sx - r, sp.sy + r);
        ctx.stroke();
        ctx.fillStyle = color;
        ctx.beginPath(); ctx.arc(sp.sx, sp.sy, 2.6, 0, Math.PI * 2); ctx.fill();
      } else if (p.verdict === 'edge_touch') {
        ctx.save();
        ctx.translate(sp.sx, sp.sy);
        ctx.rotate(Math.PI / 4);
        ctx.fillStyle = color;
        ctx.strokeStyle = '#0a0d12';
        ctx.lineWidth = 1.2;
        ctx.fillRect(-4.2, -4.2, 8.4, 8.4);
        ctx.strokeRect(-4.2, -4.2, 8.4, 8.4);
        ctx.restore();
      } else {
        ctx.fillStyle = color;
        ctx.strokeStyle = '#0a0d12';
        ctx.lineWidth = 1.4;
        ctx.beginPath(); ctx.arc(sp.sx, sp.sy, 4.2, 0, Math.PI * 2); ctx.fill(); ctx.stroke();
      }
      if (focused) {
        ctx.strokeStyle = 'rgba(255,255,255,0.95)';
        ctx.lineWidth = 1.6;
        ctx.setLineDash([4, 4]);
        ctx.beginPath(); ctx.arc(sp.sx, sp.sy, 12 + 2 * Math.sin(now / 200), 0, Math.PI * 2); ctx.stroke();
        ctx.setLineDash([]);
      }
    });
  }
}

function drawLoadingHint() {
  ctx.font = '14px "PingFang SC","Microsoft YaHei",sans-serif';
  ctx.textAlign = 'center';
  ctx.textBaseline = 'middle';
  ctx.fillStyle = '#6b7789';
  ctx.fillText('正在从原生内核载入验收台面…', state.view.w / 2, state.view.h / 2);
}

function drawLoop(now) {
  requestAnimationFrame(drawLoop);
  if (state.mode !== 'table') return;
  const v = state.view;
  ctx.setTransform(v.dpr, 0, 0, v.dpr, 0, 0);
  ctx.fillStyle = '#0a0d12';
  ctx.fillRect(0, 0, v.w, v.h);

  if (state.drag && state.drag.kind === 'piece' && state.drag.dirty) {
    updatePieceDragFrame();
  }

  if (state.scene) {
    drawGrid(v);
    drawZones();
    drawPieces();
    drawCutTicket();
    drawMarkers(now || 0);
  } else {
    drawLoadingHint();
  }
}

/* ---------------- 指针交互 ---------------- */

function eventPos(e) {
  const rect = canvas.getBoundingClientRect();
  return { sx: e.clientX - rect.left, sy: e.clientY - rect.top };
}

function updatePieceDragFrame() {
  const d = state.drag;
  const w = toWorld(d.pointer.sx, d.pointer.sy);
  const dx = w.x - d.startWorld.x;
  const dy = w.y - d.startWorld.y;
  state.dragDelta = { dx, dy };
  const pose = d.base.map(([x, y]) => [x + dx, y + dy]);
  const piece = state.scene.pieces.find((p) => p.id === d.id);
  if (piece) piece.contourMm = pose;
  d.dirty = false;
  d.moved = true;
  renderHud();
  requestMove(d.id, pose);
}

function bindCanvasEvents() {
  canvas.addEventListener('pointerdown', (e) => {
    if (state.mode !== 'table') return;
    const pos = eventPos(e);
    const w = toWorld(pos.sx, pos.sy);
    const id = hitPiece(w.x, w.y);
    canvas.setPointerCapture(e.pointerId);
    if (id) {
      const piece = state.scene.pieces.find((p) => p.id === id);
      state.selectedId = id;
      state.focusKey = null;
      if (state.cutTicket) {
        const withdrawn = state.cutWithdrawn.includes(id);
        $('btnCutWithdraw').disabled = withdrawn;
      }
      state.drag = {
        kind: 'piece', id, pointer: pos, dirty: false, moved: false,
        startWorld: w,
        base: piece.contourMm.map((p) => [...p]),
      };
      state.dragDelta = { dx: 0, dy: 0 };
      canvas.style.cursor = 'grabbing';
      renderHud();
    } else {
      state.drag = {
        kind: 'pan', pointer: pos,
        sx0: pos.sx, sy0: pos.sy,
        ox0: state.view.ox, oy0: state.view.oy,
      };
      canvas.style.cursor = 'grabbing';
    }
  });

  canvas.addEventListener('pointermove', (e) => {
    const pos = eventPos(e);
    state.pointer = pos;
    const d = state.drag;
    if (d) {
      d.pointer = pos;
      if (d.kind === 'pan') {
        state.view.ox = d.ox0 + (pos.sx - d.sx0);
        state.view.oy = d.oy0 + (pos.sy - d.sy0);
      } else {
        d.dirty = true;
      }
    } else if (state.scene) {
      const w = toWorld(pos.sx, pos.sy);
      state.hoverId = hitPiece(w.x, w.y);
      canvas.style.cursor = state.hoverId ? 'grab' : 'default';
    }
  });

  const endDrag = (e) => {
    if (!state.drag) return;
    const wasPiece = state.drag.kind === 'piece';
    state.drag = null;
    canvas.style.cursor = state.hoverId ? 'grab' : 'default';
    if (e && canvas.hasPointerCapture && canvas.hasPointerCapture(e.pointerId)) {
      try { canvas.releasePointerCapture(e.pointerId); } catch (_) { /* noop */ }
    }
    if (wasPiece) renderHud();
  };
  canvas.addEventListener('pointerup', endDrag);
  canvas.addEventListener('pointercancel', endDrag);

  canvas.addEventListener('wheel', (e) => {
    e.preventDefault();
    const pos = eventPos(e);
    const factor = e.deltaY < 0 ? 1.12 : 1 / 1.12;
    zoomAt(pos.sx, pos.sy, factor);
  }, { passive: false });

  $('zoomIn').addEventListener('click', () => zoomAt(state.view.w / 2, state.view.h / 2, 1.25));
  $('zoomOut').addEventListener('click', () => zoomAt(state.view.w / 2, state.view.h / 2, 1 / 1.25));
  $('fitView').addEventListener('click', fitView);
}

/* ---------------- 模式切换 ---------------- */

function setMode(mode) {
  state.mode = mode;
  $('modeTable').classList.toggle('active', mode === 'table');
  $('modeSamples').classList.toggle('active', mode === 'samples');
  $('modeBench').classList.toggle('active', mode === 'bench');
  $('tableToolbar').classList.toggle('hidden', mode !== 'table');
  $('tableView').classList.toggle('hidden', mode !== 'table');
  $('samplesView').classList.toggle('hidden', mode !== 'samples');
  $('benchView').classList.toggle('hidden', mode !== 'bench');
  if (mode === 'samples') ensureSamples();
  if (mode === 'table') requestAnimationFrame(resizeCanvas);
}

/* ---------------- 60 对样片视图 ---------------- */

function sampleSvg(s, rec) {
  const all = [...s.a.pointsMm, ...s.b.pointsMm];
  let minX = Infinity, maxX = -Infinity, minY = Infinity, maxY = -Infinity;
  for (const [x, y] of all) {
    minX = Math.min(minX, x); maxX = Math.max(maxX, x);
    minY = Math.min(minY, y); maxY = Math.max(maxY, y);
  }
  const bw = Math.max(1e-6, maxX - minX), bh = Math.max(1e-6, maxY - minY);
  const W = 220, H = 150, pad = 16;
  const sc = Math.min((W - pad * 2) / bw, (H - pad * 2) / bh);
  const ox = (W - bw * sc) / 2 - minX * sc;
  const oy = (H - bh * sc) / 2 + maxY * sc;
  const mp = (x, y) => [ox + x * sc, oy - y * sc];
  const pathOf = (pts) => pts.map(([x, y], i) => {
    const [sx, sy] = mp(x, y);
    return `${i === 0 ? 'M' : 'L'}${sx.toFixed(2)},${sy.toFixed(2)}`;
  }).join(' ') + ' Z';
  let markers = '';
  if (rec && rec.fast && rec.fast.contacts) {
    const color = MARKER_COLOR[rec.fast.verdict] || '#9aa7b8';
    for (const c of rec.fast.contacts) {
      const [sx, sy] = mp(c.xMm, c.yMm);
      markers += `<circle cx="${sx.toFixed(2)}" cy="${sy.toFixed(2)}" r="2.6" fill="${color}" stroke="#0a0d12" stroke-width="0.8"/>`;
    }
  }
  return `<svg viewBox="0 0 ${W} ${H}" role="img" aria-label="${esc(s.id)}">
    <rect width="${W}" height="${H}" fill="#0a0d12"/>
    <path d="${pathOf(s.a.pointsMm)}" fill="rgba(76,141,255,0.28)" stroke="#6ea2ff" stroke-width="1.4" stroke-linejoin="round"/>
    <path d="${pathOf(s.b.pointsMm)}" fill="rgba(255,176,32,0.22)" stroke="#ffb020" stroke-width="1.4" stroke-linejoin="round"/>
    ${markers}
  </svg>`;
}

function renderSamples() {
  const grid = $('samplesGrid');
  grid.replaceChildren();
  for (const s of state.samples || []) {
    const rec = state.records.get(s.id);
    const card = document.createElement('article');
    const borderClass = s.category === 'intrusion' ? 'is-conflict'
      : s.category === 'edge_touch' ? 'is-edge' : 'is-point';
    card.className = 'sample-card ' + borderClass;

    let badge = '<span class="match-bad">待对账</span>';
    if (rec) {
      const ok = rec.fastMatchesExpected && rec.enginesAgree;
      badge = `<span class="${ok ? 'match-ok' : 'match-bad'}">内核 ${VERDICT_CN[rec.fast.verdict]}${rec.fast.conflict ? '·冲突' : ''}
        ${rec.fastMatchesExpected ? '·符合预期' : '·不符合'}</span>`;
    }

    card.innerHTML = `
      <div class="sc-head">
        <span class="sc-id">${esc(s.id)}</span>
        <span class="pair-tag ${s.category === 'intrusion' ? 'tag-conflict' : s.category === 'edge_touch' ? 'tag-edge' : 'tag-point'}">${CATEGORY_CN[s.category] || esc(s.category)}</span>
        ${badge}
      </div>
      ${sampleSvg(s, rec)}
      <div class="sc-desc">${esc(s.description)}</div>
      <div class="sc-desc">预期：<code>${esc(s.expectedVerdict)}</code>${s.designedDepthUm ? ` · 设计侵入 ${s.designedDepthUm} µm` : ''}
        ${rec ? ` · 参考版 <code>${esc(rec.reference.verdict)}</code>${rec.enginesAgree ? ' · 双引擎一致' : ' · 引擎分歧!'}` : ''}
      </div>`;
    grid.appendChild(card);
  }
}

function renderVerifySummary() {
  const r = state.verifyReport;
  const el = $('samplesSummary');
  if (!r) return;
  const okCls = r.ok ? 'ok' : 'bad';
  el.innerHTML = `双引擎对账${r.ok ? ' <span class="ok">PASS</span>' : ' <span class="bad">FAIL</span>'}：
    样片 ${r.sampleCount} 对（贴边 ${r.categoryCounts[0]} / 碰点 ${r.categoryCounts[1]} / 侵入 ${r.categoryCounts[2]}）；
    快路不符合预期 <b class="${r.fastExpectedFailures ? 'bad' : 'ok'}">${r.fastExpectedFailures}</b>，
    参考版不符合 <b class="${r.referenceExpectedFailures ? 'bad' : 'ok'}">${r.referenceExpectedFailures}</b>；
    双引擎判定分歧 <b class="${r.engineCrossMismatches ? 'bad' : 'ok'}">${r.engineCrossMismatches}</b>；
    0.1mm 深度不符 <b class="${r.depthFailures ? 'bad' : 'ok'}">${r.depthFailures}</b>；
    随机近接触模糊 ${r.fuzzPairs} 对，分歧 <b class="${r.fuzzMismatches ? 'bad' : 'ok'}">${r.fuzzMismatches}</b>。
    卡片描边与角标即本次原生内核 + 逐边参考版结果。`;
}

async function ensureSamples() {
  if (state.samples) return;
  const { data } = await fetchJson('/api/samples');
  if (!data || !Array.isArray(data.samples)) {
    showToast('样片数据加载失败', 'bad');
    return;
  }
  state.samples = data.samples;
  renderSamples();
  runVerify();
}

async function runVerify() {
  if (state.verifyRunning) return;
  state.verifyRunning = true;
  const btn = $('btnVerify');
  btn.disabled = true;
  btn.textContent = '双引擎对账中…（60 对 + 2 万模糊）';
  try {
    const { data } = await fetchJson('/api/verify');
    if (!data) throw new Error('无响应');
    state.verifyReport = data;
    for (const rec of data.records || []) state.records.set(rec.id, rec);
    renderVerifySummary();
    renderSamples();
    showToast(data.ok ? '双引擎对账全部通过：三类样片零误报、零分歧' : '对账发现不一致，请看摘要', data.ok ? 'good' : 'bad');
  } catch (e) {
    showToast('对账请求失败：' + e.message, 'bad');
  } finally {
    state.verifyRunning = false;
    btn.disabled = false;
    btn.textContent = '运行双引擎对账';
  }
}

/* ---------------- 性能基准视图 ---------------- */

function renderBench(b) {
  const fmt = (x, n = 2) => Number(x).toFixed(n);
  const fastPct = (b.fastMedianMs / b.refMedianMs) * 100;
  const chips = [
    { pass: b.gate900ms, text: `900ms 硬账：fast 中位 ${fmt(b.fastMedianMs)}ms` },
    { pass: b.gateQuarterOfReference, text: `≤ 参考版 1/4：比值 ${fmt(b.ratioMedian, 3)}（${fmt(b.ratioMedian * 100, 1)}%）` },
    { pass: b.conflictSetEqual && b.reconcileVerdictMismatches === 0, text: `结果对账：冲突集合${b.conflictSetEqual ? '一致' : '不一致'}，逐判定分歧 ${b.reconcileVerdictMismatches}` },
    { pass: b.ok, text: b.ok ? '总判定 PASS' : '总判定 FAIL' },
  ].map((c) => `<span class="gate-chip ${c.pass ? 'pass' : 'fail'}">${c.pass ? '✓' : '✗'} ${esc(c.text)}</span>`).join('');

  $('benchResult').innerHTML = `
    <div class="bench-cards">
      <div class="bench-card"><label>候选裁片对</label><div class="value">${b.candidatePairs.toLocaleString()}</div><div class="sub">片池 ${b.piecePool} · ${b.threads} 线程 × ${b.reps} 轮 · 生成 ${fmt(b.genMs, 1)}ms</div></div>
      <div class="bench-card ${b.gate900ms ? 'good' : 'bad'}"><label>生产快路中位</label><div class="value">${fmt(b.fastMedianMs)}<span style="font-size:14px"> ms</span></div><div class="sub">best ${fmt(b.fastBestMs)}ms · 门槛 900ms</div></div>
      <div class="bench-card"><label>逐边参考版中位</label><div class="value">${fmt(b.refMedianMs)}<span style="font-size:14px"> ms</span></div><div class="sub">单线程穷尽边对 · best ${fmt(b.refBestMs)}ms</div></div>
      <div class="bench-card ${b.gateQuarterOfReference ? 'good' : 'bad'}"><label>耗时比 fast / ref</label><div class="value">${fmt(b.ratioMedian * 100, 1)}<span style="font-size:14px">%</span></div><div class="sub">best 比值 ${fmt(b.ratioBest, 3)} · 门槛 ≤ 25%</div></div>
      <div class="bench-card ${b.conflictSetEqual ? 'good' : 'bad'}"><label>冲突对 / 逐判定对账</label><div class="value">${b.conflictCount}</div><div class="sub">80 万对双引擎复核 ${fmt(b.reconcileMs, 0)}ms · 分歧 ${b.reconcileVerdictMismatches}</div></div>
    </div>
    <div class="bench-bars">
      <div style="font-size:13px;color:var(--text-dim);margin-bottom:6px">同一批 80 万对数据，端到端 pipeline 中位耗时对比（参考版 = 100%）</div>
      <div class="bench-bar-row">
        <span>原生快路（4 线程）</span>
        <div class="bench-track"><div class="bench-fill fast" style="width:${Math.max(2, fastPct)}%">${fmt(b.fastMedianMs)} ms</div></div>
        <span>${fmt(fastPct, 1)}%</span>
      </div>
      <div class="bench-bar-row">
        <span>逐边参考版（单线程）</span>
        <div class="bench-track"><div class="bench-fill ref" style="width:100%">${fmt(b.refMedianMs)} ms</div></div>
        <span>100%</span>
      </div>
      <div style="font-size:11.5px;color:var(--text-faint);margin-top:8px">各轮快路 pipeline：${(b.fastPipelineMsRuns || []).map((x) => fmt(x)).join(' / ')} ms；参考版：${(b.referenceMsRuns || []).map((x) => fmt(x)).join(' / ')} ms</div>
    </div>
    <div class="gate-line">${chips}</div>`;
}

async function runBench() {
  if (state.benchRunning) return;
  state.benchRunning = true;
  const btn = $('btnBench');
  btn.disabled = true;
  btn.textContent = '基准运行中…';
  $('benchResult').innerHTML = '<div class="muted-box">正在生成 80 万对确定性候选并跑 3 轮快路 / 参考版，随后做全量双引擎对账，约 1 秒…</div>';
  try {
    const { data } = await fetchJson('/api/bench', {
      method: 'POST',
      headers: { 'content-type': 'application/json' },
      body: JSON.stringify({ pairs: 800000, threads: 4, reps: 3 }),
    });
    if (!data) throw new Error('无响应');
    renderBench(data);
    showToast(data.ok ? '80 万对基准全部门槛通过' : '基准存在未达门槛项，请看卡片', data.ok ? 'good' : 'bad');
  } catch (e) {
    $('benchResult').innerHTML = `<div class="muted-box">基准请求失败：${esc(e.message)}<br>也可运行 <code>make bench</code> 或 <code>bash scripts/acceptance.sh</code>。</div>`;
    showToast('基准请求失败：' + e.message, 'bad');
  } finally {
    state.benchRunning = false;
    btn.disabled = false;
    btn.textContent = '运行基准';
  }
}

/* ---------------- 浏览器内 300 帧拖测（与 scripts/drag_p95.mjs 同路径） ---------------- */

function interpolatePath(total) {
  const waypoints = [
    { dx: 0, dy: 0, frames: Math.round(total * 0.4) },
    { dx: 0, dy: 600, frames: Math.round(total * 0.2) },
    { dx: -0.1, dy: 599.9, frames: Math.round(total * 0.2) },
    { dx: -0.1, dy: 0, frames: total - Math.round(total * 0.4) - Math.round(total * 0.2) - Math.round(total * 0.2) },
  ];
  const frames = [];
  let prev = { dx: 0, dy: 0 };
  for (const wp of waypoints) {
    const n = Math.max(1, wp.frames);
    for (let i = 1; i <= n; ++i) {
      const t = i / n;
      frames.push({ dx: prev.dx + (wp.dx - prev.dx) * t, dy: prev.dy + (wp.dy - prev.dy) * t });
    }
    prev = { dx: wp.dx, dy: wp.dy };
  }
  return frames;
}

async function runAutoDrag() {
  if (state.autoRunning) return;
  if (!state.baseP3) { showToast('场景尚未载入完成', 'bad'); return; }
  state.autoRunning = true;
  const btn = $('autoDrag');
  btn.disabled = true;
  const total = 300;
  const frames = interpolatePath(total);
  const latencies = [];
  const checkpoint = {};
  let finalData = null;
  try {
    for (let fi = 0; fi < frames.length; ++fi) {
      const f = frames[fi];
      const pose = state.baseP3.map(([x, y]) => [x + f.dx, y + f.dy]);
      const { data, ms } = await postMove('P3', pose, { track: false });
      latencies.push(ms);
      btn.textContent = `自动拖测 ${fi + 1}/${frames.length}`;

      const p23 = data.warning.pairs.find((p) =>
        (p.a === 'P2' && p.b === 'P3') || (p.a === 'P3' && p.b === 'P2'));
      if (fi === 0) checkpoint.W0 = { verdict: p23 && p23.verdict, conflict: p23 && p23.conflict };
      if (Math.abs(f.dx) < 1e-9 && Math.abs(f.dy - 600) < 1e-6 && checkpoint.W1 === undefined) {
        checkpoint.W1 = { verdict: p23 && p23.verdict, conflict: p23 && p23.conflict };
      }
      if (fi === frames.length - 1) finalData = data;
    }

    const st = statsOf(latencies);
    state.latencies = latencies.slice();
    updatePerfPanel(st);

    const critWarn = finalData.warning.conflicts.find((c) =>
      (c.a === 'P2' && c.b === 'P3') || (c.a === 'P3' && c.b === 'P2'));
    const critExport = finalData.export.conflicts.find((c) => c.resultId === (critWarn && critWarn.resultId));
    const identityOk = finalData.warning.evalId === finalData.export.evalId &&
      !!critWarn && !!critExport && critWarn.digest === critExport.digest &&
      critWarn.verdict === 'overlap' && critWarn.depthUm === 100 &&
      finalData.warning.conflicts.length === 1 && finalData.export.summary.conflicts === 1;
    const pathOk = checkpoint.W0.verdict === 'edge_touch' && checkpoint.W0.conflict === false &&
      checkpoint.W1.verdict === 'vertex_touch' && checkpoint.W1.conflict === false;
    const p95Ok = st.p95 < 35;
    const ok = p95Ok && pathOk && identityOk;

    console.info('[auto-drag] stats', st, 'checkpoint', checkpoint, 'identity', {
      resultId: critWarn && critWarn.resultId,
      digestEqual: !!(critWarn && critExport) && critWarn.digest === critExport.digest,
      depthUm: critWarn && critWarn.depthUm,
    });
    showToast(`300 帧拖测：P95=${st.p95.toFixed(2)}ms（闸 35ms）${p95Ok ? '✓' : '✗'}；`
      + `W0 共边/W1 碰点零误报 ${pathOk ? '✓' : '✗'}；W3 侵入 0.1mm 警示=出口同结果 ${identityOk ? '✓' : '✗'}`,
      ok ? 'good' : 'bad');
  } catch (e) {
    showToast('自动拖测失败：' + e.message, 'bad');
  } finally {
    state.autoRunning = false;
    btn.disabled = false;
    btn.textContent = '自动拖测 300 帧';
  }
}

/* ---------------- 一次性裁线单 ---------------- */

function renderCutSummary() {
  const t = state.cutTicket;
  const status = $('cutStatus');
  if (!t) {
    status.textContent = '未生成';
    $('cutSummary').textContent = '共边只领一刀，仅端点相接各自留边；撤回的片不参与领刀，邻片对应边保留。';
    $('cutList').replaceChildren();
    const li = document.createElement('li');
    li.className = 'empty';
    li.textContent = '点击“出裁线单”生成刀路';
    $('cutList').appendChild(li);
    $('btnCutWithdraw').disabled = true;
    $('btnCutRestoreAll').disabled = true;
    $('btnCutExport').disabled = true;
    return;
  }
  const s = t.summary;
  status.textContent = `刀路 ${s.cutCount} 条`;
  $('cutSummary').innerHTML =
    `共边单刀 <b style="color:var(--cyan)">${s.sharedCuts}</b> 条 · 覆盖原边 ${s.edgesCovered} 条`
    + ` · 实际刀路总长 <b>${Number(s.totalKnifeLengthMm).toFixed(3)} mm</b>`
    + (state.cutWithdrawn.length ? `<br>已撤回：<b>${state.cutWithdrawn.map(esc).join('、')}</b>（邻片对应边保留）` : '');
  $('btnCutWithdraw').disabled =
    !state.selectedId || state.cutWithdrawn.includes(state.selectedId);
  $('btnCutRestoreAll').disabled = state.cutWithdrawn.length === 0;
  $('btnCutExport').disabled = false;

  const list = $('cutList');
  list.replaceChildren();
  const shared = t.cuts.filter((c) => c.shared);
  const li0 = document.createElement('li');
  li0.className = 'empty';
  li0.textContent = shared.length
    ? `共边归并 ${shared.length} 条（每条只切一刀）：`
    : '当前无共边归并（含仅端点相接，边各自保留）';
  list.appendChild(li0);
  for (const c of shared) {
    const li = document.createElement('li');
    li.className = 'pair-item edge';
    li.innerHTML = `<div class="pair-line"><span>刀 #${c.cutId} · ${c.pieces.map(esc).join(' ↔ ')}</span>`
      + `<span class="pair-tag tag-edge">共边单刀</span></div>`
      + `<div class="pair-meta">${Number(c.lengthMm).toFixed(3)} mm · 原边 ${c.sourceEdges.join(' / ')}</div>`;
    list.appendChild(li);
  }
}

async function fetchCutTicket(action, id) {
  const body = action ? JSON.stringify({ action, id }) : null;
  const { res, data } = await fetchJson('/api/cut-ticket', body ? {
    method: 'POST',
    headers: { 'content-type': 'application/json' },
    body,
  } : { method: 'GET' });
  if (!res.ok || !data || !data.ticket) throw new Error((data && data.error) || ('HTTP ' + res.status));
  state.cutTicket = data.ticket;
  state.cutWithdrawn = data.withdrawn || [];
  renderCutSummary();
  return data;
}

async function runCutTicket() {
  const btn = $('btnCutTicket');
  btn.disabled = true;
  const old = btn.textContent;
  btn.textContent = '归并中…';
  try {
    await fetchCutTicket(null);
    showToast(`裁线单已生成：${state.cutTicket.summary.cutCount} 条刀路，共边 ${state.cutTicket.summary.sharedCuts} 条只领一刀`, 'good');
  } catch (e) {
    showToast('裁线单生成失败：' + e.message, 'bad');
  } finally {
    btn.disabled = false;
    btn.textContent = old;
  }
}

async function withdrawSelected() {
  const id = state.selectedId;
  if (!id) { showToast('先在台面点选要撤回的裁片', 'bad'); return; }
  try {
    await fetchCutTicket('withdraw', id);
    showToast(`已撤回 ${id}：邻片对应边保留，未被一并删除`, 'good');
  } catch (e) {
    showToast('撤回失败：' + e.message, 'bad');
  }
}

async function restoreAllCuts() {
  try {
    await fetchCutTicket('restore-all');
    showToast('全部裁片已恢复，裁线单重新归并', 'good');
  } catch (e) {
    showToast('恢复失败：' + e.message, 'bad');
  }
}

function exportCutTicket() {
  if (!state.cutTicket) return;
  downloadFile(`nest-cut-ticket-E${state.cutTicket.evalId}.json`,
    JSON.stringify(state.cutTicket, null, 2), 'application/json;charset=utf-8');
  showToast('裁线单 JSON 已导出', 'good');
}

function drawCutTicket() {
  const t = state.cutTicket;
  if (!t) return;
  for (const c of t.cuts) {
    const a = toScreen(c.fromMm[0], c.fromMm[1]);
    const b = toScreen(c.toMm[0], c.toMm[1]);
    ctx.save();
    if (c.shared) {
      ctx.strokeStyle = '#35d0c6';
      ctx.lineWidth = 4.2;
      ctx.setLineDash([10, 5]);
    } else {
      ctx.strokeStyle = 'rgba(255,209,102,0.9)';
      ctx.lineWidth = 2.2;
    }
    ctx.lineCap = 'round';
    ctx.beginPath();
    ctx.moveTo(a.sx, a.sy);
    ctx.lineTo(b.sx, b.sy);
    ctx.stroke();
    ctx.restore();
  }
}

/* ---------------- 导出 ---------------- */

function exportJson() {
  if (!state.scene) return;
  fetch('/api/export/last').then((r) => r.blob()).then((blob) => {
    const url = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = url;
    a.download = `nest-cut-plan-E${state.scene.evalId}.json`;
    document.body.appendChild(a);
    a.click();
    a.remove();
    setTimeout(() => URL.revokeObjectURL(url), 5000);
    showToast('裁位 JSON 已导出（与警示同一批原生结果）', 'good');
  }).catch((e) => showToast('导出失败：' + e.message, 'bad'));
}

function buildSvgExport() {
  const sc = state.scene;
  const zones = sc.zones || [];
  let x0 = Math.min(...zones.map((z) => z.x0Mm)), x1 = Math.max(...zones.map((z) => z.x1Mm));
  let y0 = Math.min(...zones.map((z) => z.y0Mm)), y1 = Math.max(...zones.map((z) => z.y1Mm));
  const m = 120;
  x0 -= m; x1 += m; y0 -= m; y1 += m;
  const bw = x1 - x0, bh = y1 - y0;
  const W = 1600, top = 90, side = 50;
  const sc2 = Math.min((W - side * 2) / bw, (W - side * 2) / bh);
  const H = Math.round(top + bh * sc2 + 70);
  const ox = (W - bw * sc2) / 2 - x0 * sc2;
  const oy = top + (bh * sc2) / 2 + y1 * sc2;
  const mp = (x, y) => [ox + x * sc2, oy - y * sc2];
  const pathOf = (pts) => pts.map(([x, y], i) => {
    const [sx, sy] = mp(x, y);
    return `${i === 0 ? 'M' : 'L'}${sx.toFixed(1)},${sy.toFixed(1)}`;
  }).join(' ') + ' Z';

  const conflictIds = new Set();
  for (const p of state.pairMap.values()) if (p.conflict) { conflictIds.add(p.a); conflictIds.add(p.b); }

  let body = `<rect width="${W}" height="${H}" fill="#0d1117"/>`;
  body += `<text x="${W / 2}" y="38" text-anchor="middle" font-family="sans-serif" font-size="26" font-weight="700" fill="#e6edf3">二维排样裁位 SVG · evalId ${sc.evalId}</text>`;
  body += `<text x="${W / 2}" y="64" text-anchor="middle" font-family="sans-serif" font-size="14" fill="#9aa7b8">核心 ${esc(sc.core)} · 单位 mm · 红色=真实侵入，青色=共边，琥珀=顶点相触（后两者不报冲突）</text>`;

  for (const z of zones) {
    const color = ZONE_COLORS[z.id] || '#4c8dff';
    body += `<path d="${pathOf([[z.x0Mm, z.y0Mm], [z.x1Mm, z.y0Mm], [z.x1Mm, z.y1Mm], [z.x0Mm, z.y1Mm]])}" fill="${color}14" stroke="${color}" stroke-width="2" stroke-dasharray="10 7"/>`;
    const [lx, ly] = mp(z.x0Mm + 20, z.y1Mm - 24);
    body += `<text x="${lx}" y="${ly}" font-family="sans-serif" font-size="16" font-weight="700" fill="${color}">${esc(z.name || z.id)}</text>`;
  }
  for (const p of sc.pieces) {
    const conf = conflictIds.has(p.id);
    body += `<path d="${pathOf(p.contourMm)}" fill="${conf ? 'rgba(255,82,82,0.22)' : 'rgba(76,141,255,0.26)'}" stroke="${conf ? '#ff5252' : '#4c8dff'}" stroke-width="${conf ? 3.2 : 2} " stroke-linejoin="round"/>`;
    let cx = 0, cy = 0;
    for (const [x, y] of p.contourMm) { cx += x; cy += y; }
    cx /= p.contourMm.length; cy /= p.contourMm.length;
    const [lx, ly] = mp(cx, cy);
    body += `<text x="${lx}" y="${ly}" text-anchor="middle" font-family="monospace" font-size="18" font-weight="700" fill="${conf ? '#ffd7d7' : '#eaf1fb'}">${esc(p.id)}</text>`;
  }
  for (const p of state.pairMap.values()) {
    const color = MARKER_COLOR[p.verdict];
    if (!color || !p.contacts) continue;
    for (const c of p.contacts) {
      const [sx, sy] = mp(c.xMm, c.yMm);
      body += `<circle cx="${sx.toFixed(1)}" cy="${sy.toFixed(1)}" r="${p.conflict ? 7 : 5}" fill="${color}" stroke="#0d1117" stroke-width="1.5"/>`;
    }
  }
  const ly0 = H - 26;
  body += `<rect x="60" y="${ly0 - 12}" width="16" height="16" rx="3" fill="rgba(255,82,82,0.3)" stroke="#ff5252"/>`;
  body += `<text x="84" y="${ly0 + 2}" font-family="sans-serif" font-size="14" fill="#9aa7b8">真实侵入 ${sc.summary && sc.summary.conflicts != null ? sc.summary.conflicts : 0} 对</text>`;
  body += `<rect x="260" y="${ly0 - 12}" width="16" height="16" rx="3" fill="rgba(53,208,198,0.3)" stroke="#35d0c6"/>`;
  body += `<text x="284" y="${ly0 + 2}" font-family="sans-serif" font-size="14" fill="#9aa7b8">共边贴合（非冲突）</text>`;
  body += `<circle cx="470" cy="${ly0 - 4}" r="8" fill="rgba(255,176,32,0.3)" stroke="#ffb020"/>`;
  body += `<text x="486" y="${ly0 + 2}" font-family="sans-serif" font-size="14" fill="#9aa7b8">顶点相触（非冲突）</text>`;

  return `<?xml version="1.0" encoding="UTF-8"?>\n<svg xmlns="http://www.w3.org/2000/svg" width="${W}" height="${H}" viewBox="0 0 ${W} ${H}">\n${body}\n</svg>\n`;
}

function exportSvg() {
  if (!state.scene) { showToast('场景尚未载入', 'bad'); return; }
  downloadFile(`nest-cut-plan-E${state.scene.evalId}.svg`, buildSvgExport(), 'image/svg+xml;charset=utf-8');
  showToast('SVG 裁位已导出', 'good');
}

/* ---------------- 事件绑定与启动 ---------------- */

function bindEvents() {
  $('modeTable').addEventListener('click', () => setMode('table'));
  $('modeSamples').addEventListener('click', () => setMode('samples'));
  $('modeBench').addEventListener('click', () => setMode('bench'));

  $('btnVerify').addEventListener('click', runVerify);
  $('btnBench').addEventListener('click', runBench);
  $('btnBatch').addEventListener('click', runEvaluateAll);
  $('btnReloadScene').addEventListener('click', reloadScene);
  $('autoDrag').addEventListener('click', runAutoDrag);
  $('btnExport').addEventListener('click', exportJson);
  $('btnExportSvg').addEventListener('click', exportSvg);

  $('btnCutTicket').addEventListener('click', runCutTicket);
  $('btnCutWithdraw').addEventListener('click', withdrawSelected);
  $('btnCutRestoreAll').addEventListener('click', restoreAllCuts);
  $('btnCutExport').addEventListener('click', exportCutTicket);

  $('conflictList').addEventListener('click', (e) => {
    const li = e.target.closest('.pair-item');
    if (li && li.dataset.key) { setMode('table'); focusPair(li.dataset.key); }
  });
  $('contactList').addEventListener('click', (e) => {
    const li = e.target.closest('.pair-item');
    if (li && li.dataset.key) { setMode('table'); focusPair(li.dataset.key); }
  });

  bindCanvasEvents();
  window.addEventListener('resize', resizeCanvas);
  new ResizeObserver(resizeCanvas).observe($('tableView'));
}

async function init() {
  resizeCanvas();
  bindEvents();
  requestAnimationFrame(drawLoop);

  try {
    const { res } = await fetchJson('/api/health');
    setEngineOnline(res.ok);
  } catch (_) {
    setEngineOnline(false);
  }

  try {
    const { data } = await fetchJson('/api/scene/accept');
    if (data) {
      applyExport(data);
      state.baseP3 = (data.pieces.find((p) => p.id === 'P3') || {}).contourMm
        ? data.pieces.find((p) => p.id === 'P3').contourMm.map((p) => [...p])
        : null;
      fitView();
      $('btnExport').disabled = false;
      renderHud();
    } else {
      showToast('验收场景载入失败', 'bad');
    }
  } catch (e) {
    showToast('无法连接原生服务：' + e.message + '（请先运行 make serve）', 'bad');
    setEngineOnline(false);
  }
}

init();
