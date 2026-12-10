#pragma once

#include <cstdint>
#include <vector>

#include "geom.hpp"

namespace nest {

enum class Verdict : int {
    None = 0,       // 完全分离
    TouchPoint = 1, // 仅顶点/单点接触，不算冲突
    TouchEdge = 2,  // 共边贴合，不算冲突
    Overlap = 3     // 真实侵入（正面积相交），冲突
};

const char* verdictName(Verdict v);
const char* verdictLabel(Verdict v); // none / vertex_touch / edge_touch / overlap

struct Contact {
    double xMm = 0.0;
    double yMm = 0.0;
    i64 ux = 0; // 精确整数坐标（µm）； Crossing 为四舍五入
    i64 uy = 0;
    int kind = 0; // 0=边穿越 1=顶点/边上点接触 2=共边重叠段中点
    int edgeA = -1;
    int edgeB = -1;
};

struct ContourResult {
    Verdict verdict = Verdict::None;
    bool conflict = false;
    i64 penetrationUm = 0; // 估算最小侵入深度（µm），无法估算时为 0
    uint64_t digest = 0;   // 同一结果的稳定摘要，警示与出口共用
    int edgePairChecks = 0;
    std::vector<Contact> contacts;
};

// 生产路径唯一的原生轮廓相交计算。
// 精确整数谓词；贴边/碰点判为非冲突，只有正面积侵入判 conflict=true。
ContourResult intersectContours(const Polygon& a, const Polygon& b);

// 严格点在多边形内部（落在边界上返回 false），整数精确射线法。
bool strictPointInPolygon(Pt p, const Polygon& poly);

uint64_t digestContourResult(const ContourResult& r);

} // namespace nest
