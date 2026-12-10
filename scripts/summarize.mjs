#!/usr/bin/env node
// 汇总四份验收报告，打印硬性指标矩阵；任一闸门失败则退出码 1。
import { readFileSync } from 'node:fs';

const dir = process.argv[2] || 'reports';
const read = (name) => JSON.parse(readFileSync(`${dir}/${name}`, 'utf8'));

const verify = read('verify.json');
const accept = read('accept.json');
const bench = read('bench.json');
const drag = read('drag-p95.json');

const rows = [];
const add = (item, value, gate, pass) => rows.push({ item, value, gate, pass: !!pass });

add('60 对样片分类/对账',
  `edge ${verify.categoryCounts[0]} / vertex ${verify.categoryCounts[1]} / intrusion ${verify.categoryCounts[2]}；双引擎不一致 ${verify.engineCrossMismatches}；模糊不一致 ${verify.fuzzMismatches}/${verify.fuzzPairs}`,
  '三类各 20，零误报', verify.ok);

add('三片共享边界 + 跨双布区',
  Object.entries(accept.checks).filter(([, v]) => typeof v === 'boolean')
    .map(([k, v]) => `${k}=${v}`).join('，'),
  '全部检查 true', accept.ok);

add('局部更新成本',
  `p50=${accept.localUpdate.p50Us}µs p95=${accept.localUpdate.p95Us}µs max=${accept.localUpdate.maxUs}µs；每步候选 ${accept.localUpdate.maxCandidatesPerMove}，原生调用 ${accept.localUpdate.nativeCallsPerMove}`,
  '核心 p95 < 35000µs', accept.checks.localUpdateP95Under35ms);

add('80 万对判定耗时（4 核）',
  `fast median ${bench.fastMedianMs}ms / best ${bench.fastBestMs}ms`,
  '≤ 900ms', bench.gate900ms);

add('快路 vs 逐边参考版',
  `ref median ${bench.refMedianMs}ms；ratio median ${bench.ratioMedian} / best ${bench.ratioBest}；冲突集合 ${bench.conflictSetEqual ? '一致' : '不一致'}（${bench.conflictCount} 对）；逐判定分歧 ${bench.reconcileVerdictMismatches}`,
  'fast ≤ ref/4 且结果一致', bench.gateQuarterOfReference && bench.conflictSetEqual && bench.reconcileVerdictMismatches === 0);

add('拖拽端到端 P95（HTTP+渲染管线测量口径见页面）',
  `p50=${drag.p50Ms}ms p95=${drag.p95Ms}ms p99=${drag.p99Ms}ms max=${drag.maxMs}ms（${drag.frames} 帧）`,
  'P95 < 35ms', drag.gateP95Under35Ms);

add('拖拽关键姿势警示/出口同结果',
  `resultId=${drag.checkpoints.W3_microIntrusion0_1.resultId} digest 一致=${drag.checkpoints.W3_microIntrusion0_1.digestEqual} depth=${drag.checkpoints.W3_microIntrusion0_1.depthUm}µm`,
  '同一 resultId/digest', drag.ok);

let failures = 0;
console.log('\n================ 验收指标矩阵 ================');
for (const r of rows) {
  if (!r.pass) ++failures;
  console.log(`[${r.pass ? 'PASS' : 'FAIL'}] ${r.item}`);
  console.log(`       实测: ${r.value}`);
  console.log(`       门槛: ${r.gate}`);
}
console.log('==============================================');
if (failures) {
  console.error(`\n${failures} 项验收未通过`);
  process.exit(1);
}
console.log('\n全部硬性指标达标。');
