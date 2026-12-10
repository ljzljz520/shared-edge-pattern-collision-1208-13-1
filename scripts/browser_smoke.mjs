#!/usr/bin/env node
// 真实 Chromium 端到端冒烟：启动原生服务 -> 打开页面 -> 真实指针拖拽 P3 到 0.1mm 侵入姿势
// -> 校验冲突高亮/面板 -> 页内 300 帧拖测 -> 60 样片对账视图 -> 基准视图 -> 批量过检 -> 导出下载。
// Playwright 装在隔离目录 /tmp/pwtest；系统库解压在 /tmp/pwlibs/root（无 root 兜底）。
import { spawn } from 'node:child_process';
import { existsSync, mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { createRequire } from 'node:module';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

const __dirname = dirname(fileURLToPath(import.meta.url));
const ROOT = join(__dirname, '..');
const PORT = process.env.BROWSER_PORT || '8139';
const BASE = `http://127.0.0.1:${PORT}`;
const LIBDIR = '/tmp/pwlibs/root/lib/aarch64-linux-gnu:/tmp/pwlibs/root/usr/lib/aarch64-linux-gnu';
const SHOT_DIR = join(ROOT, 'reports');
const DL_DIR = '/tmp/pwtest/downloads';
mkdirSync(SHOT_DIR, { recursive: true });
mkdirSync(DL_DIR, { recursive: true });

const require = createRequire(import.meta.url);
let chromium;
try {
  const pwPath = require.resolve('playwright', {
    paths: ['/tmp/pwtest/node_modules', join(ROOT, 'node_modules')],
  });
  ({ chromium } = require(pwPath));
} catch (e) {
  console.error('Playwright 不可用：', e.message);
  process.exit(2);
}

const checks = {};
const record = (name, ok, detail) => {
  checks[name] = { ok: !!ok, detail: detail ?? null };
  console.log(`[${ok ? 'PASS' : 'FAIL'}] browser: ${name}${detail ? ' — ' + detail : ''}`);
};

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

async function waitHealth(timeoutMs = 10000) {
  const t0 = Date.now();
  while (Date.now() - t0 < timeoutMs) {
    try {
      const r = await fetch(`${BASE}/api/health`);
      if (r.ok) return true;
    } catch { /* retry */ }
    await new Promise((r) => setTimeout(r, 100));
  }
  return false;
}

const serverLog = [];
const serverBin = join(ROOT, 'build/nestctl');
const hasTaskset = existsSync('/usr/bin/taskset');
const server = hasTaskset
  ? spawn('/usr/bin/taskset', ['-c', '0-3', serverBin, 'serve', '--port', PORT, '--web', join(ROOT, 'web')], {
      cwd: ROOT, stdio: ['ignore', 'pipe', 'pipe'], env: process.env,
    })
  : spawn(serverBin, ['serve', '--port', PORT, '--web', join(ROOT, 'web')], {
      cwd: ROOT, stdio: ['ignore', 'pipe', 'pipe'], env: process.env,
    });
console.log(hasTaskset ? 'server pinned to cores 0-3 via taskset' : 'taskset not found, server unpinned');
server.stdout.on('data', (d) => serverLog.push(d.toString()));
server.stderr.on('data', (d) => serverLog.push(d.toString()));

let browser;
const consoleErrors = [];
const pageErrors = [];
const failedRequests = [];
let exitCode = 0;
try {
  if (!(await waitHealth())) throw new Error('server health timeout; log: ' + serverLog.join(''));
  record('server_health', true, BASE);

  browser = await chromium.launch({
    headless: true,
    args: ['--no-sandbox', '--disable-setuid-sandbox', '--disable-dev-shm-usage', '--disable-gpu'],
    env: { ...process.env, LD_LIBRARY_PATH: LIBDIR },
  });
  const context = await browser.newContext({ viewport: { width: 1440, height: 920 }, deviceScaleFactor: 1 });
  const page = await context.newPage();
  page.on('console', (m) => {
    if (m.type() === 'error') consoleErrors.push(m.text());
  });
  page.on('pageerror', (e) => pageErrors.push(e.message));
  page.on('requestfailed', (r) => failedRequests.push(`${r.url()} ${r.failure()?.errorText || ''}`));

  await page.goto(`${BASE}/`, { waitUntil: 'networkidle', timeout: 30000 });
  await page.waitForFunction(
    () => !document.getElementById('btnExport').disabled &&
      document.getElementById('engineStatus').textContent.includes('在线'),
    { timeout: 15000 },
  );
  record('page_loads_and_engine_online', true, await page.textContent('#engineStatus'));

  await page.waitForTimeout(300);
  const initial = await page.evaluate(() => ({
    conflict: document.getElementById('conflictCount').textContent.trim(),
    contact: document.getElementById('contactCount').textContent.trim(),
    zoom: document.getElementById('zoomLabel').textContent,
    pixels: (() => {
      const c = document.getElementById('board');
      const g = c.getContext('2d');
      const d = g.getImageData(0, 0, c.width, c.height).data;
      let nonBg = 0;
      for (let i = 0; i < d.length; i += 4) {
        if (Math.abs(d[i] - 10) > 8 || Math.abs(d[i + 1] - 13) > 8 || Math.abs(d[i + 2] - 18) > 8) nonBg++;
      }
      return nonBg;
    })(),
  }));
  record('initial_baseline_no_conflict', initial.conflict === '0' && initial.contact === '2',
    `conflict=${initial.conflict} contact=${initial.contact} zoom=${initial.zoom} nonBgPixels=${initial.pixels}`);
  record('canvas_has_painted_content', initial.pixels > 5000, `nonBg=${initial.pixels}`);
  await page.screenshot({ path: join(SHOT_DIR, 'browser-1-table-initial.png'), fullPage: true });

  // 真实指针拖拽：在 P3 质心按下，沿与 drag_p95 同构的航点路径拖到 W3(-0.1,0)。
  const rect = await page.$eval('#board', (c) => {
    const r = c.getBoundingClientRect();
    return { x: r.x, y: r.y };
  });
  const anchor = await page.evaluate(() => window.toScreen(1950, 550));
  await page.mouse.move(rect.x + anchor.sx, rect.y + anchor.sy);
  await page.mouse.down();
  const frames = interpolatePath(120);
  const screens = await page.evaluate((fs) => fs.map((f) => {
    const p = window.toScreen(1950 + f.dx, 550 + f.dy);
    return [p.sx, p.sy];
  }), frames);
  for (const [sx, sy] of screens) {
    await page.mouse.move(rect.x + sx, rect.y + sy);
    await page.waitForTimeout(10);
  }
  await page.waitForTimeout(200); // 等最后一个 rAF 帧把最终姿势提交
  await page.mouse.up();

  await page.waitForFunction(() => document.getElementById('conflictCount').textContent.trim() === '1',
    { timeout: 15000 });
  const dragState = await page.evaluate(() => ({
    conflictBadge: document.getElementById('conflictCount').textContent.trim(),
    firstConflict: document.querySelector('#conflictList .pair-item')?.textContent.replace(/\s+/g, ' ').slice(0, 120),
    hudVisible: !document.getElementById('dragHud').classList.contains('hidden'),
    hudText: document.getElementById('dragHud').textContent.replace(/\s+/g, ' ').slice(0, 260),
    p95: document.getElementById('p95').textContent.trim(),
    redPixels: (() => {
      const c = document.getElementById('board');
      const g = c.getContext('2d');
      const d = g.getImageData(0, 0, c.width, c.height).data;
      let red = 0;
      for (let i = 0; i < d.length; i += 4) if (d[i] > 180 && d[i + 1] < 130 && d[i + 2] < 130) red++;
      return red;
    })(),
  }));
  record('pointer_drag_highlights_micro_intrusion',
    dragState.conflictBadge === '1' && /P2\s*↔\s*P3/.test(dragState.firstConflict || '') &&
    dragState.hudVisible && dragState.redPixels > 100,
    `badge=${dragState.conflictBadge} redPixels=${dragState.redPixels} hud=${dragState.hudVisible}`);
  record('hud_reports_overlap_depth', /侵入冲突/.test(dragState.hudText) && /0\.100\s*mm/.test(dragState.hudText),
    dragState.hudText.slice(0, 180));
  await page.screenshot({ path: join(SHOT_DIR, 'browser-2-drag-conflict.png'), fullPage: true });

  // 复位场景
  await page.click('#btnReloadScene');
  await page.waitForFunction(() =>
    document.getElementById('conflictCount').textContent.trim() === '0' &&
    document.getElementById('contactCount').textContent.trim() === '2', { timeout: 15000 });
  record('reload_restores_edge_touch_baseline', true, 'conflict=0 contact=2');

  // 页内 300 帧自动拖测（与 Node 脚本同路径），验证前端计量面板与检查点
  await page.click('#autoDrag');
  await page.waitForFunction(() => !document.getElementById('autoDrag').disabled, { timeout: 90000 });
  await page.waitForTimeout(300);
  const auto = await page.evaluate(() => ({
    p95: document.getElementById('p95').textContent.trim(),
    p50: document.getElementById('p50').textContent.trim(),
    conflict: document.getElementById('conflictCount').textContent.trim(),
    toast: document.getElementById('toast').textContent.replace(/\s+/g, ' ').slice(0, 300),
    toastClass: document.getElementById('toast').className,
  }));
  const p95Num = parseFloat(auto.p95);
  record('in_page_auto_drag_300_frames_p95', Number.isFinite(p95Num) && p95Num < 35,
    `p50=${auto.p50} p95=${auto.p95} conflict=${auto.conflict}`);
  record('auto_drag_checkpoint_toast', /W0 共边\/W1 碰点零误报 ✓/.test(auto.toast) &&
    /W3 侵入 0\.1mm 警示=出口同结果 ✓/.test(auto.toast) && /toast good|toast good/.test(auto.toastClass),
    auto.toast.slice(0, 220));
  await page.screenshot({ path: join(SHOT_DIR, 'browser-3-auto-drag.png'), fullPage: true });

  // 60 对样片视图（首次进入自动跑 /api/verify）
  await page.click('#modeSamples');
  await page.waitForSelector('.sample-card', { timeout: 10000 });
  await page.waitForFunction(() =>
    document.getElementById('samplesSummary').textContent.includes('PASS'), { timeout: 60000 });
  const samples = await page.evaluate(() => ({
    cards: document.querySelectorAll('.sample-card').length,
    okBadges: document.querySelectorAll('.sample-card .match-ok').length,
    badBadges: document.querySelectorAll('.sample-card .match-bad').length,
    summary: document.getElementById('samplesSummary').textContent.replace(/\s+/g, ' ').slice(0, 400),
    svgs: document.querySelectorAll('.sample-card svg').length,
  }));
  record('samples_view_60_cards_and_verify',
    samples.cards === 60 && samples.svgs === 60 && samples.okBadges === 60 && samples.badBadges === 0,
    `cards=${samples.cards} svg=${samples.svgs} ok=${samples.okBadges} bad=${samples.badBadges}`);
  await page.screenshot({ path: join(SHOT_DIR, 'browser-4-samples.png'), fullPage: true });

  // 性能基准视图
  await page.click('#modeBench');
  await page.click('#btnBench');
  await page.waitForFunction(() => document.querySelectorAll('#benchResult .gate-chip').length === 4,
    { timeout: 120000 });
  await page.waitForFunction(() => document.querySelectorAll('#benchResult .gate-chip.pass').length === 4,
    { timeout: 10000 });
  const bench = await page.evaluate(() => ({
    text: document.getElementById('benchResult').textContent.replace(/\s+/g, ' '),
    cards: document.querySelectorAll('#benchResult .bench-card').length,
    bars: document.querySelectorAll('#benchResult .bench-fill').length,
  }));
  record('bench_view_renders_gates', bench.cards === 5 && bench.bars === 2 &&
    bench.text.includes('800,000') && /PASS/.test(bench.text),
    bench.text.slice(0, 200));
  await page.screenshot({ path: join(SHOT_DIR, 'browser-5-bench.png'), fullPage: true });

  // 回到台面并批量过检（当前 P3 停在 W3 侵入位）
  await page.click('#modeTable');
  await page.waitForTimeout(200);
  await page.click('#btnBatch');
  await page.waitForFunction(() => !document.getElementById('btnBatch').disabled &&
    document.getElementById('conflictCount').textContent.trim() === '1', { timeout: 30000 });
  record('batch_evaluate_all_same_kernel', true, 'batch finished; conflict badge=1 at W3 pose');

  // 导出 JSON 下载并校验内容
  const jsonDlPromise = page.waitForEvent('download', { timeout: 15000 });
  await page.click('#btnExport');
  const jsonDl = await jsonDlPromise;
  const jsonPath = join(DL_DIR, 'browser-export-plan.json');
  await jsonDl.saveAs(jsonPath);
  const plan = JSON.parse(readFileSync(jsonPath, 'utf8'));
  record('export_json_download_identity',
    plan.format === 'nest-cut-plan/v1' && plan.units === 'mm' &&
    Array.isArray(plan.conflicts) && plan.conflicts.length === 1 &&
    plan.conflicts[0].verdict === 'overlap' && plan.conflicts[0].depthUm === 100 &&
    plan.summary.conflicts === 1,
    `file=${jsonDl.suggestedFilename()} resultId=${plan.conflicts[0]?.resultId} digest=${plan.conflicts[0]?.digest}`);

  // 导出 SVG 下载
  const svgDlPromise = page.waitForEvent('download', { timeout: 15000 });
  await page.click('#btnExportSvg');
  const svgDl = await svgDlPromise;
  const svgPath = join(DL_DIR, 'browser-export.svg');
  await svgDl.saveAs(svgPath);
  const svg = readFileSync(svgPath, 'utf8');
  record('export_svg_download', svg.startsWith('<?xml') && svg.includes('<svg') &&
    svg.includes('P3') && svg.includes('二维排样裁位'), `file=${svgDl.suggestedFilename()} bytes=${svg.length}`);

  // 控制台/页面错误（favicon 404 属无关网络噪音）
  const relevantErrors = consoleErrors.filter((t) => !/favicon/i.test(t));
  record('no_page_errors_or_console_errors', pageErrors.length === 0 && relevantErrors.length === 0,
    `pageErrors=${pageErrors.length} consoleErrors=${relevantErrors.length} failedReq=${failedRequests.length}`);
  if (pageErrors.length) console.log('PAGE ERRORS:', pageErrors);
  if (relevantErrors.length) console.log('CONSOLE ERRORS:', relevantErrors.slice(0, 10));
  if (failedRequests.length) console.log('FAILED REQUESTS:', failedRequests.slice(0, 10));
} catch (e) {
  exitCode = 1;
  console.error('browser smoke FATAL:', e && e.stack || e);
  try {
    const shots = SHOT_DIR;
    console.error('server log tail:\n' + serverLog.join('').split('\n').slice(-25).join('\n'));
  } catch { /* noop */ }
} finally {
  const ok = Object.values(checks).every((c) => c.ok) && exitCode === 0;
  try {
    writeFileSync(join(SHOT_DIR, 'browser-smoke.json'), JSON.stringify({
      command: 'browser-smoke',
      at: new Date().toISOString(),
      url: BASE,
      ok,
      checks,
      consoleErrors,
      pageErrors,
      failedRequests,
    }, null, 2));
  } catch (e) {
    console.error('write report failed:', e.message);
  }
  console.log(`\n浏览器冒烟${ok ? '全部通过' : '存在失败'}：${Object.values(checks).filter((c) => c.ok).length}/${Object.keys(checks).length} 项`);
  if (browser) await browser.close().catch(() => {});
  server.kill('SIGTERM');
  await new Promise((r) => setTimeout(r, 300));
  server.kill('SIGKILL');
  process.exit(ok ? 0 : 1);
}
