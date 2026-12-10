#pragma once

#include <cstdint>
#include <string>

#include "geom.hpp"

namespace nest::ref {

struct RefResult {
    bool conflict = false;
    std::string verdict; // none / vertex_touch / edge_touch / overlap
    int edgePairChecks = 0;
    int properCrossings = 0;
    int collinearOverlaps = 0;
    int pointContacts = 0;
    int strictInsideVertices = 0;
    i64 maxCollinearOverlapUm = 0;
    bool sameSideCollinear = false;
    bool oppositeSideCollinear = false;
};

// 逐对、逐边的参考核查：枚举全部轮廓边对，再做全部顶点严格包含测试。
// 刻意写成最直白的穷尽式实现（单线程、不早停），作为生产核心的对账基准。
RefResult checkPair(const Polygon& a, const Polygon& b);

} // namespace nest::ref
