#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "engine.hpp"

namespace nest {

struct SamplePair {
    std::string id;
    std::string category;      // edge_touch | vertex_touch | intrusion
    int index = 0;
    Polygon a;
    Polygon b;
    std::string expectedVerdict;
    i64 designedDepthUm = 0;
    std::string description;
};

// 20 对共边贴合 + 20 对顶点接触 + 20 对 0.1mm 侵入，坐标全部为精确 µm 整数。
std::vector<SamplePair> makeSamples();

// 验收排样：P1|P2|P3 三片依次共边；P3 横跨 ZONE_A / ZONE_B 两块布区。
struct AcceptanceScene {
    std::vector<Zone> zones;
    std::vector<Piece> pieces;
    std::string spanningId = "P3";
    std::string neighborId = "P2";
};
AcceptanceScene makeAcceptanceScene();

struct BenchDataset {
    std::vector<Polygon> pieces;
    std::vector<std::pair<int, int>> pairs; // 恰好 pairCount 个候选对（去重）
};

// 确定性生成：空间邻近候选占多数，另有跨区域候选；冲突集合由双引擎对账。
BenchDataset makeBenchDataset(size_t pairCount, uint64_t seed);

// 简单确定性 PRNG（xorshift64）。
class Rng {
public:
    explicit Rng(uint64_t seed = 0x123456789abcdef0ULL) : state_(seed ? seed : 1) {}
    uint64_t nextU64() {
        uint64_t x = state_;
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
        state_ = x;
        return x;
    }
    int nextInt(int lo, int hi) { // [lo, hi]
        if (hi <= lo) return lo;
        return lo + (int)(nextU64() % (uint64_t)(hi - lo + 1));
    }
    double nextDouble() { return (nextU64() >> 11) * (1.0 / 9007199254740992.0); }

private:
    uint64_t state_;
};

} // namespace nest
