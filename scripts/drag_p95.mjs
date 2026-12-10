#!/usr/bin/env node
// 端到端拖拽局部更新 P95：驱动运行中的原生服务，沿验收路径连续移动跨区片 P3，
// 测量“提交姿势 -> 收到警示/出口结果”的完整 HTTP 往返延迟，并校验关键对账点。
import { writeFileSync } from 'node:fs';

function parseArgs(argv) {
  const opts = { url: 'http://127.0.0.1:8080', steps: 300, report: 'reports/drag-p95.json' };
  for (let i = 0; i < argv.length; ++i) {
    if (argv[i] === '--url') opts.url = argv[++i];
    else if (argv[i] === '--steps') opts.steps = Number(argv[++i]);
    else if (argv[i] === '--report') opts.report = argv[++i];
  }
  return opts;
}

function percentile(sorted, p) {
  if (!sorted.length) return 0;
  const pos = p * (sorted.length - 1);
  const lo = Math.floor(pos), hi = Math.ceil(pos);
  if (lo === hi) return sorted[lo];
  return sorted[lo] * (1 - (pos - lo)) + sorted[hi] * (pos - lo);
}

function interpolatePath(total) {
  // 四个关键航点（相对 P3 初始位的平移，单位 mm）：
  // W0 旧位置：与 P2 恰共边（余量 0）
  // W1 竖直滑动到角-角顶点相触
  // W2 从碰点斜向侵入 0.1mm
  // W3 回到法向，侵入新邻片 P2 恰好 0.1mm（验收关键姿势）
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
      frames.push({
        dx: prev.dx + (wp.dx - prev.dx) * t,
        dy: prev.dy + (wp.dy - prev.dy) * t,
        waypoint: wp === waypoints[0] && i === n ? 'W0' : null,
      });
    }
    prev = { dx: wp.dx, dy: wp.dy };
  }
  return frames;
}

const opts = parseArgs(process.argv.slice(2));
const health = await fetch(`${opts.url}/api/health`);
if (!health.ok) throw new Error(`health check failed: ${health.status}`);

const scene = await (await fetch(`${opts.url}/api/scene/accept`)).json();
const p3 = scene.pieces.find((p) => p.id === 'P3');
if (!p3) throw new Error('scene missing P3');
const base = p3.contourMm.map(([x, y]) => [x, y]);

const frames = interpolatePath(opts.steps);
const latencies = [];
const checkpoint = {};
let finalData = null;

for (let fi = 0; fi < frames.length; ++fi) {
  const f = frames[fi];
  const pointsMm = base.map(([x, y]) => [x + f.dx, y + f.dy]);
  const t0 = performance.now();
  const res = await fetch(`${opts.url}/api/move`, {
    method: 'POST',
    headers: { 'content-type': 'application/json' },
    body: JSON.stringify({ id: 'P3', pointsMm }),
  });
  const data = await res.json();
  const t1 = performance.now();
  if (!res.ok || !data.ok) throw new Error(`move failed at frame ${fi}: ${JSON.stringify(data).slice(0, 200)}`);
  latencies.push(t1 - t0);

  const p23 = data.warning.pairs.find((p) =>
    (p.a === 'P2' && p.b === 'P3') || (p.a === 'P3' && p.b === 'P2'));

  if (fi === 0) {
    checkpoint.W0_oldEdgeTouch = { verdict: p23?.verdict, conflict: p23?.conflict };
  }
  const atW1 = Math.abs(f.dx) < 1e-9 && Math.abs(f.dy - 600) < 1e-6;
  if (atW1 && checkpoint.W1_vertexTouch === undefined) {
    checkpoint.W1_vertexTouch = { verdict: p23?.verdict, conflict: p23?.conflict };
  }
  if (fi === frames.length - 1) finalData = data;
}

const sorted = [...latencies].sort((a, b) => a - b);
const stats = {
  frames: latencies.length,
  p50Ms: Number(percentile(sorted, 0.5).toFixed(4)),
  p95Ms: Number(percentile(sorted, 0.95).toFixed(4)),
  p99Ms: Number(percentile(sorted, 0.99).toFixed(4)),
  maxMs: Number(sorted[sorted.length - 1].toFixed(4)),
  gateP95Under35Ms: percentile(sorted, 0.95) < 35,
};

const critWarn = finalData.warning.conflicts.find((c) =>
  (c.a === 'P2' && c.b === 'P3') || (c.a === 'P3' && c.b === 'P2'));
const critExport = finalData.export.conflicts.find((c) => c.resultId === critWarn?.resultId);
const identity = {
  warningEvalId: finalData.warning.evalId,
  exportEvalId: finalData.export.evalId,
  evalIdsEqual: finalData.warning.evalId === finalData.export.evalId,
  resultId: critWarn?.resultId,
  warningDigest: critWarn?.digest,
  exportDigest: critExport?.digest,
  digestEqual: !!critWarn && !!critExport && critWarn.digest === critExport.digest,
  verdict: critWarn?.verdict,
  depthUm: critWarn?.depthUm,
  singleConflictInWarning: finalData.warning.conflicts.length === 1,
  singleConflictInExport: finalData.export.summary.conflicts === 1,
};
checkpoint.W3_microIntrusion0_1 = identity;

const ok = stats.gateP95Under35Ms &&
  checkpoint.W0_oldEdgeTouch.verdict === 'edge_touch' &&
  checkpoint.W0_oldEdgeTouch.conflict === false &&
  checkpoint.W1_vertexTouch.verdict === 'vertex_touch' &&
  checkpoint.W1_vertexTouch.conflict === false &&
  identity.evalIdsEqual && identity.digestEqual &&
  identity.verdict === 'overlap' && identity.depthUm === 100 &&
  identity.singleConflictInWarning && identity.singleConflictInExport;

const report = {
  command: 'drag-p95',
  url: opts.url,
  measuredAt: new Date().toISOString(),
  ...stats,
  checkpoints: checkpoint,
  ok,
  latenciesMs: latencies.map((x) => Number(x.toFixed(4))),
};
writeFileSync(opts.report, JSON.stringify(report, null, 2));
console.log(`drag P95: p50=${stats.p50Ms}ms p95=${stats.p95Ms}ms p99=${stats.p99Ms}ms max=${stats.maxMs}ms (gate <35ms) -> ${stats.gateP95Under35Ms ? 'PASS' : 'FAIL'}`);
console.log('checkpoints:', JSON.stringify(checkpoint, null, 2));
console.log(`report written: ${opts.report}`);
if (!ok) { console.error('DRAG P95/CHECKPOINT GATE FAILED'); process.exit(1); }
