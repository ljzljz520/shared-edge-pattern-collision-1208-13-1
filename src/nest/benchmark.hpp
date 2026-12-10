#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "json.hpp"

namespace nest {

struct BenchReport {
    size_t candidatePairs = 0;
    int piecePool = 0;
    int threads = 1;
    int reps = 1;
    uint64_t seed = 0;
    double genMs = 0.0;

    std::vector<double> fastJudgeMs;   // 纯并行求交
    std::vector<double> fastPipelineMs; // 求交 + 收集 + 排序输出
    std::vector<double> refPipelineMs;  // 参考版逐对穷尽核查（单线程）
    std::vector<uint64_t> fastConflictKeys;
    std::vector<uint64_t> refConflictKeys;
    size_t conflictCount = 0;
    bool setsEqual = false;

    double reconcileMs = 0.0;
    int reconcileVerdictMismatches = 0;

    double fastBestMs = 0.0;
    double fastMedianMs = 0.0;
    double refBestMs = 0.0;
    double refMedianMs = 0.0;
    double ratioBest = 0.0;
    double ratioMedian = 0.0;

    bool gate900ms = false;
    bool gateQuarter = false;
    bool ok = false;

    json::Value toJson() const;
};

BenchReport runBenchmark(size_t pairCount, int threads, int reps);

} // namespace nest
