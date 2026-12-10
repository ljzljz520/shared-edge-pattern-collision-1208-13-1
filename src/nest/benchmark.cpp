#include "benchmark.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <thread>

#include "dataset.hpp"
#include "intersect.hpp"
#include "reference.hpp"

namespace nest {

namespace {

double nowMs() {
    return std::chrono::duration<double, std::milli>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

double median(std::vector<double> v) {
    std::sort(v.begin(), v.end());
    size_t n = v.size();
    if (n == 0) return 0.0;
    if (n % 2) return v[n / 2];
    return (v[n / 2 - 1] + v[n / 2]) / 2.0;
}

uint64_t keyOf(int i, int j) {
    if (i > j) std::swap(i, j);
    return (uint64_t)(uint32_t)i << 32 | (uint32_t)j;
}

struct FastRun {
    double judgeMs = 0.0;
    double pipelineMs = 0.0;
    std::vector<uint64_t> conflicts;
};

FastRun runFast(const std::vector<Polygon>& ps,
                const std::vector<std::pair<int, int>>& pairs, int threads) {
    FastRun run;
    int T = std::max(1, std::min(threads, (int)pairs.size()));
    std::vector<std::vector<uint64_t>> perThread((size_t)T);

    double t0 = nowMs();
    std::atomic<size_t> next{0};
    std::vector<std::thread> workers;
    workers.reserve((size_t)T);
    for (int w = 0; w < T; ++w) {
        workers.emplace_back([&, w]() {
            size_t idx;
            while ((idx = next.fetch_add(1, std::memory_order_relaxed)) < pairs.size()) {
                int i = pairs[idx].first;
                int j = pairs[idx].second;
                ContourResult r = intersectContours(ps[i], ps[j]);
                if (r.conflict) perThread[(size_t)w].push_back(keyOf(i, j));
            }
        });
    }
    for (std::thread& th : workers) th.join();
    double t1 = nowMs();
    run.judgeMs = t1 - t0;

    for (auto& vec : perThread)
        run.conflicts.insert(run.conflicts.end(), vec.begin(), vec.end());
    std::sort(run.conflicts.begin(), run.conflicts.end());
    run.conflicts.erase(std::unique(run.conflicts.begin(), run.conflicts.end()),
                        run.conflicts.end());
    double t2 = nowMs();
    run.pipelineMs = t2 - t0;
    return run;
}

struct RefRun {
    double pipelineMs = 0.0;
    std::vector<uint64_t> conflicts;
};

RefRun runReference(const std::vector<Polygon>& ps,
                    const std::vector<std::pair<int, int>>& pairs) {
    RefRun run;
    double t0 = nowMs();
    for (auto [i, j] : pairs) {
        ref::RefResult rr = ref::checkPair(ps[i], ps[j]);
        if (rr.conflict) run.conflicts.push_back(keyOf(i, j));
    }
    std::sort(run.conflicts.begin(), run.conflicts.end());
    run.conflicts.erase(std::unique(run.conflicts.begin(), run.conflicts.end()),
                        run.conflicts.end());
    run.pipelineMs = nowMs() - t0;
    return run;
}

} // namespace

BenchReport runBenchmark(size_t pairCount, int threads, int reps) {
    BenchReport rep;
    rep.candidatePairs = pairCount;
    rep.threads = threads;
    rep.reps = reps;
    rep.seed = 20261210ULL;

    double g0 = nowMs();
    BenchDataset ds = makeBenchDataset(pairCount, rep.seed);
    rep.genMs = nowMs() - g0;
    rep.piecePool = (int)ds.pieces.size();
    rep.candidatePairs = ds.pairs.size();

    FastRun firstFast;
    RefRun firstRef;
    for (int r = 0; r < reps; ++r) {
        FastRun f = runFast(ds.pieces, ds.pairs, threads);
        RefRun ref = runReference(ds.pieces, ds.pairs);
        rep.fastJudgeMs.push_back(f.judgeMs);
        rep.fastPipelineMs.push_back(f.pipelineMs);
        rep.refPipelineMs.push_back(ref.pipelineMs);
        if (r == 0) {
            firstFast = std::move(f);
            firstRef = std::move(ref);
        }
    }

    rep.fastConflictKeys = firstFast.conflicts;
    rep.refConflictKeys = firstRef.conflicts;
    rep.conflictCount = firstFast.conflicts.size();
    rep.setsEqual = firstFast.conflicts == firstRef.conflicts;

    // 逐判定对账：同一批数据上比较生产核心与逐边参考版的 verdict 标签。
    double rc0 = nowMs();
    int mismatches = 0;
    for (auto [i, j] : ds.pairs) {
        ContourResult fr = intersectContours(ds.pieces[i], ds.pieces[j]);
        ref::RefResult rr = ref::checkPair(ds.pieces[i], ds.pieces[j]);
        if (fr.conflict != rr.conflict ||
            std::string(verdictLabel(fr.verdict)) != rr.verdict) {
            ++mismatches;
        }
    }
    rep.reconcileMs = nowMs() - rc0;
    rep.reconcileVerdictMismatches = mismatches;

    rep.fastBestMs = *std::min_element(rep.fastPipelineMs.begin(), rep.fastPipelineMs.end());
    rep.fastMedianMs = median(rep.fastPipelineMs);
    rep.refBestMs = *std::min_element(rep.refPipelineMs.begin(), rep.refPipelineMs.end());
    rep.refMedianMs = median(rep.refPipelineMs);
    rep.ratioBest = rep.fastBestMs / rep.refBestMs;
    rep.ratioMedian = rep.fastMedianMs / rep.refMedianMs;

    rep.gate900ms = rep.fastBestMs <= 900.0 && rep.fastMedianMs <= 900.0;
    rep.gateQuarter = rep.ratioMedian <= 0.25 && rep.ratioBest <= 0.25;
    rep.ok = rep.setsEqual && mismatches == 0 && rep.gate900ms && rep.gateQuarter;

    return rep;
}

json::Value BenchReport::toJson() const {
    auto num = [](double x) { return json::Value::rawNumber(std::to_string(x), x); };
    json::Value fastRuns;
    fastRuns.type = json::Value::Arr;
    for (double x : fastPipelineMs) fastRuns.arr.push_back(num(x));
    json::Value judgeRuns;
    judgeRuns.type = json::Value::Arr;
    for (double x : fastJudgeMs) judgeRuns.arr.push_back(num(x));
    json::Value refRuns;
    refRuns.type = json::Value::Arr;
    for (double x : refPipelineMs) refRuns.arr.push_back(num(x));

    json::Value fastKeys;
    fastKeys.type = json::Value::Arr;
    for (uint64_t k : fastConflictKeys)
        fastKeys.arr.push_back(json::Value((uint64_t)k));
    json::Value refKeys;
    refKeys.type = json::Value::Arr;
    for (uint64_t k : refConflictKeys)
        refKeys.arr.push_back(json::Value((uint64_t)k));

    return json::Value::objectOf({
        {"command", json::Value("bench")},
        {"candidatePairs", json::Value((int64_t)candidatePairs)},
        {"piecePool", json::Value((int64_t)piecePool)},
        {"threads", json::Value((int64_t)threads)},
        {"reps", json::Value((int64_t)reps)},
        {"seed", json::Value((uint64_t)seed)},
        {"genMs", num(genMs)},
        {"fastJudgeMsRuns", std::move(judgeRuns)},
        {"fastPipelineMsRuns", std::move(fastRuns)},
        {"referenceMsRuns", std::move(refRuns)},
        {"fastBestMs", num(fastBestMs)},
        {"fastMedianMs", num(fastMedianMs)},
        {"refBestMs", num(refBestMs)},
        {"refMedianMs", num(refMedianMs)},
        {"ratioBest", num(ratioBest)},
        {"ratioMedian", num(ratioMedian)},
        {"conflictCount", json::Value((int64_t)conflictCount)},
        {"conflictSetEqual", json::Value(setsEqual)},
        {"fastConflictKeys", std::move(fastKeys)},
        {"referenceConflictKeys", std::move(refKeys)},
        {"reconcileMs", num(reconcileMs)},
        {"reconcileVerdictMismatches", json::Value((int64_t)reconcileVerdictMismatches)},
        {"gate900ms", json::Value(gate900ms)},
        {"gateQuarterOfReference", json::Value(gateQuarter)},
        {"ok", json::Value(ok)},
    });
}

} // namespace nest
