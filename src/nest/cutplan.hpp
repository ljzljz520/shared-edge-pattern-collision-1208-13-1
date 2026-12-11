#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "geom.hpp"

namespace nest::cut {

// 裁线段：两个端点（µm，精确整数坐标）、所属裁片与原边编号。
// 共边归并后 shared=true 且 owners 含两片；仅端点相接的边各自独立成段。
struct CutSegment {
    int id = 0;                 // 裁线单内从 1 起的刀路编号
    Pt a;
    Pt b;
    bool shared = false;
    std::vector<int> owners;    // 裁片在输入向量中的下标（共边时两片）
    std::vector<int> ownerEdges; // 与 owners 对齐：该片轮廓上的原边序号
    i64 lengthUm = 0;           // 精确整数刀路长度（µm）
};

struct CutTicket {
    std::vector<CutSegment> segments;
    int pieceCount = 0;
    std::vector<std::string> withdrawnIds;
    i64 totalLengthUm = 0;      // 实际刀路总长（共边只计一次）
    int sharedCount = 0;
    int edgeCoverCount = 0;     // 被裁线覆盖的原边条数
};

// 生产路径：原生共边归并。
// 直线键分组 + 组内事件扫描，平均 O(E log E)，可按线程并行处理独立分片。
CutTicket buildCutPlanNative(const std::vector<Polygon>& polys, int threads = 1);

// 对账路径：逐边两两比对生成有向边集基准（单线程 O(E^2)），
// 刻意穷尽枚举，作为原生归并的反核。
CutTicket buildCutPlanPairwise(const std::vector<Polygon>& polys);

// 裁线段是否在端点相接的意义下相同（忽略方向与归属）。
bool sameGeometry(const CutSegment& x, const CutSegment& y);

// 两份裁线单的几何刀路集合是否完全一致（逐段端点 + 长度）。
bool ticketGeometryEqual(const CutTicket& native, const CutTicket& reference,
                         double toleranceMm = 1e-9);

} // namespace nest::cut
