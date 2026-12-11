#!/usr/bin/env bash
# 一键验收：60 对三分类对账、三片跨区移动、80 万对性能硬账、HTTP 拖拽 P95。
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
mkdir -p reports build

PORT="${PORT:-8123}"
SERVER_PID=""
cleanup() {
  if [[ -n "$SERVER_PID" ]] && kill -0 "$SERVER_PID" 2>/dev/null; then
    kill "$SERVER_PID" 2>/dev/null || true
    wait "$SERVER_PID" 2>/dev/null || true
  fi
}
trap cleanup EXIT

echo "== [1/6] 构建原生核心 =="
make -s

PIN=""
if command -v taskset >/dev/null 2>&1; then
  PIN="taskset -c 0-3"
  echo "（CPU 亲和性锁定 0-3，模拟四核环境）"
fi

echo "== [2/6] 60 对标定样片 + 20000 随机差分对账 =="
$PIN ./build/nestctl verify --report reports/verify.json

echo "== [3/6] 三片共享边界 / 跨双布区移动验收 =="
$PIN ./build/nestctl accept --report reports/accept.json

echo "== [4/6] 80 万对候选裁片基准（4 线程 vs 逐边参考版） =="
$PIN ./build/nestctl bench --pairs 800000 --threads 4 --reps 3 \
  --report reports/bench.json

echo "== [5/6] 一次性裁线单四闸门（共边归并反核 / 40 纸样长度 / 撤回保边 / 双核性能） =="
$PIN ./build/nestctl cutplan --report reports/cutplan.json

echo "== [6/6] 启动台面服务并测量拖拽端到端 P95 =="
./build/nestctl serve --port "$PORT" --web "$ROOT/web" > reports/server.log 2>&1 &
SERVER_PID=$!

for i in $(seq 1 80); do
  if curl -sf "http://127.0.0.1:${PORT}/api/health" >/dev/null 2>&1; then break; fi
  if ! kill -0 "$SERVER_PID" 2>/dev/null; then
    echo "server exited early; see reports/server.log" >&2
    tail -40 reports/server.log >&2 || true
    exit 1
  fi
  sleep 0.1
done
curl -sf "http://127.0.0.1:${PORT}/api/health" >/dev/null
CODE="$(curl -s -o /dev/null -w '%{http_code}' "http://127.0.0.1:${PORT}/")"
echo "static index HTTP $CODE"
[[ "$CODE" == "200" ]]

node scripts/drag_p95.mjs --url "http://127.0.0.1:${PORT}" --steps 300 \
  --report reports/drag-p95.json

node scripts/summarize.mjs reports

echo
echo "全部验收项通过。报告目录: $ROOT/reports/"
