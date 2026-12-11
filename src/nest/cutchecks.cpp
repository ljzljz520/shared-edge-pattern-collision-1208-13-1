#include "cutchecks.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>
#include <vector>

#include "cutplan.hpp"
#include "dataset.hpp"

namespace nest {

namespace {

using i64 = nest::i64;
using namespace nest::cut;

double nowMs() {
    return std::chrono::duration<double, std::milli>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

double lenMm(Pt a, Pt b) {
    double dx = umToMm(b.x - a.x);
    double dy = umToMm(b.y - a.y);
    return std::sqrt(dx * dx + dy * dy);
}

Piece rectPiece(const std::string& id, i64 x0, i64 y0, i64 x1, i64 y1) {
    Piece pc;
    pc.id = id;
    pc.name = id;
    pc.poly = rectPolygon(id, id, x0, y0, x1, y1);
    return pc;
}

Piece polyPiece(const std::string& id, std::vector<Pt> pts) {
    Piece pc;
    pc.id = id;
    pc.name = id;
    pc.poly.id = id;
    ensureCCW(pts);
    pc.poly.p = std::move(pts);
    pc.poly.box = makeBox(pc.poly.p);
    return pc;
}

double perimeterMm(const Piece& pc) {
    double s = 0.0;
    size_t n = pc.poly.p.size();
    for (size_t i = 0; i < n; ++i)
        s += lenMm(pc.poly.p[i], pc.poly.p[(i + 1) % n]);
    return s;
}

std::vector<Polygon> polysOf(const std::vector<Piece>& pieces) {
    std::vector<Polygon> out;
    out.reserve(pieces.size());
    for (const Piece& pc : pieces) out.push_back(pc.poly);
    return out;
}

// 短共边（含局部段）与仅端点相接混在同一批，坐标全部为精确 µm 整数。
std::vector<Piece> makeMixedBatch() {
    std::vector<Piece> ps;

    // S1 全段竖直共边（长 120mm）
    ps.push_back(rectPiece("S1-A", 0, 0, 80000, 120000));
    ps.push_back(rectPiece("S1-B", 80000, 0, 150000, 120000));

    // S2 短局部共边（共边仅 30mm，两端错位）
    ps.push_back(rectPiece("S2-A", 300000, 10000, 370000, 100000));
    ps.push_back(rectPiece("S2-B", 370000, 40000, 450000, 70000));

    // S3 角-角顶点相触：仅端点挨在一起，必须各自单独留着
    ps.push_back(rectPiece("S3-A", 600000, 0, 680000, 90000));
    ps.push_back(rectPiece("S3-B", 680000, 90000, 760000, 170000));

    // S4 三角尖点落在对边内部：同样只是端点接触
    ps.push_back(rectPiece("S4-A", 900000, 0, 1000000, 120000));
    ps.push_back(polyPiece("S4-B", {{1000000, 40000}, {1090000, 10000}, {1090000, 70000}}));

    // S5 斜向共边：两个三角形共用对角线
    ps.push_back(polyPiece("S5-A", {{0, 300000}, {100000, 300000}, {100000, 400000}}));
    ps.push_back(polyPiece("S5-B", {{0, 300000}, {0, 400000}, {100000, 400000}}));

    // S6 两段短共边串在同一直线方向上，验证扫描合并不串段、不并点
    ps.push_back(rectPiece("S6-A", 1300000, 0, 1380000, 100000));
    ps.push_back(rectPiece("S6-B", 1380000, 30000, 1450000, 70000));
    ps.push_back(rectPiece("S6-C", 1450000, 50000, 1520000, 120000));

    return ps;
}

// 40 份每条边都带编号的矩形纸样：5 列 × 8 行紧贴平铺，
// 列宽按列固定、行高按行固定（确定性 µm 整数），内部边全部全段共边。
std::vector<Piece> makeNumberedPatterns(int count) {
    const int cols = 5;
    const int rows = count / cols;
    std::vector<i64> colW((size_t)cols), rowH((size_t)rows);
    for (int c = 0; c < cols; ++c) colW[(size_t)c] = 70000 + (i64)c * 9000;
    for (int r = 0; r < rows; ++r) rowH[(size_t)r] = 60000 + (i64)r * 7000;

    std::vector<Piece> ps;
    i64 oy = 0;
    for (int r = 0; r < rows; ++r) {
        i64 ox = 0;
        for (int c = 0; c < cols; ++c) {
            int k = r * cols + c;
            std::string id = std::string("N") + (k < 10 ? "0" : "") +
                             std::to_string(k);
            ps.push_back(rectPiece(id, ox, oy, ox + colW[(size_t)c],
                                   oy + rowH[(size_t)r]));
            ox += colW[(size_t)c];
        }
        oy += rowH[(size_t)r];
    }
    return ps;
}

// 2000 片致密排样：40 列 × 50 行，行内/行间全段共边。
std::vector<Piece> makeDenseLayout(int count) {
    Rng rng(0xDE7C1A11ULL);
    const int cols = 40;
    const int rows = count / cols;
    std::vector<i64> colW((size_t)cols), rowH((size_t)rows);
    for (int c = 0; c < cols; ++c) colW[(size_t)c] = (i64)rng.nextInt(70000, 95000);
    for (int r = 0; r < rows; ++r) rowH[(size_t)r] = (i64)rng.nextInt(60000, 85000);

    std::vector<Piece> ps;
    i64 oy = 0;
    for (int r = 0; r < rows; ++r) {
        i64 ox = 0;
        for (int c = 0; c < cols; ++c) {
            std::string id = "D" + std::to_string(r * cols + c);
            ps.push_back(rectPiece(id, ox, oy, ox + colW[(size_t)c],
                                   oy + rowH[(size_t)r]));
            ox += colW[(size_t)c];
        }
        oy += rowH[(size_t)r];
    }
    return ps;
}

int sharedForPrefix(const CutTicket& t, const std::vector<Piece>& pool,
                    const std::string& pfx) {
    int n = 0;
    for (const CutSegment& s : t.segments) {
        if (!s.shared) continue;
        for (int pi : s.owners)
            if (pool[(size_t)pi].id.rfind(pfx, 0) == 0) {
                ++n;
                break;
            }
    }
    return n;
}

} // namespace

CommandResult runCutPlanChecks() {
    CommandResult cr;
    bool g1 = false, g2 = false, g3 = false, g4 = false;
    json::Value d1, d2, d3, d4;

    /* ---------- 闸门 1：混合批，原生归并 vs 逐边两两有向边集反核 ---------- */
    {
        std::vector<Piece> mixed = makeMixedBatch();
        CutTicket nat = buildCutPlanNative(polysOf(mixed), 1);
        CutTicket ref = buildCutPlanPairwise(polysOf(mixed));
        bool geomEqual = ticketGeometryEqual(nat, ref, 1e-9);
        bool totalEqual = nat.totalLengthUm == ref.totalLengthUm;

        bool s1 = sharedForPrefix(nat, mixed, "S1") == 1;
        bool s2 = sharedForPrefix(nat, mixed, "S2") == 1;
        bool s3 = sharedForPrefix(nat, mixed, "S3") == 0;
        bool s4 = sharedForPrefix(nat, mixed, "S4") == 0;
        bool s5 = sharedForPrefix(nat, mixed, "S5") == 1;
        bool s6 = sharedForPrefix(nat, mixed, "S6") == 2;

        // 端点相接的两片各自留边：S3 两片合计 8 条边都在刀路里
        int s3Segs = 0;
        for (const CutSegment& s : nat.segments)
            for (int pi : s.owners)
                if (mixed[(size_t)pi].id.rfind("S3", 0) == 0) {
                    ++s3Segs;
                    break;
                }
        bool s3Kept = s3Segs == 8;

        g1 = geomEqual && totalEqual && s1 && s2 && s3 && s4 && s5 && s6 && s3Kept;
        d1 = json::Value::objectOf({
            {"mixedPieces", json::Value((int64_t)mixed.size())},
            {"nativeCuts", json::Value((int64_t)nat.segments.size())},
            {"referenceCuts", json::Value((int64_t)ref.segments.size())},
            {"geometryEqual", json::Value(geomEqual)},
            {"totalLengthEqualUm", json::Value(totalEqual)},
            {"sharedS1fullEdge", json::Value(s1)},
            {"sharedS2shortEdge", json::Value(s2)},
            {"vertexTouchS3noMerge", json::Value(s3)},
            {"vertexOnEdgeS4noMerge", json::Value(s4)},
            {"sharedS5diagonal", json::Value(s5)},
            {"sharedS6twoShortRanges", json::Value(s6)},
            {"endpointTouchEdgesKept", json::Value(s3Kept)},
        });
    }

    /* ---------- 闸门 2：40 份编号纸样，刀路长度偏差 < 0.2mm ---------- */
    {
        const int N = 40;
        std::vector<Piece> patterns = makeNumberedPatterns(N);
        CutTicket nat = buildCutPlanNative(polysOf(patterns), 1);
        CutTicket ref = buildCutPlanPairwise(polysOf(patterns));

        double maxSegDev = 0.0;
        std::vector<char> used(ref.segments.size(), 0);
        for (const CutSegment& s : nat.segments) {
            for (size_t k = 0; k < ref.segments.size(); ++k) {
                if (!used[k] && sameGeometry(s, ref.segments[k])) {
                    used[k] = 1;
                    maxSegDev = std::max(
                        maxSegDev, std::abs(umToMm(s.lengthUm - ref.segments[k].lengthUm)));
                    break;
                }
            }
        }

        double perimSum = 0.0;
        int edgeTotal = 0;
        for (const Piece& pc : patterns) {
            perimSum += perimeterMm(pc);
            edgeTotal += (int)pc.poly.p.size();
        }
        double sharedLenMm = 0.0;
        for (const CutSegment& s : nat.segments)
            if (s.shared) sharedLenMm += umToMm(s.lengthUm);
        double expectedTotal = perimSum - sharedLenMm;
        double nativeTotal = umToMm(nat.totalLengthUm);
        double totalDev = std::abs(nativeTotal - expectedTotal);

        bool allEdgesCovered = nat.edgeCoverCount == edgeTotal;
        bool refAgree = ticketGeometryEqual(nat, ref, 1e-9);
        g2 = maxSegDev < 0.2 && totalDev < 0.2 && allEdgesCovered && refAgree;

        json::Value per;
        per.type = json::Value::Arr;
        for (const Piece& pc : patterns) {
            double pm = perimeterMm(pc);
            per.arr.push_back(json::Value::objectOf({
                {"id", json::Value(pc.id)},
                {"edges", json::Value((int64_t)pc.poly.p.size())},
                {"perimeterMm", json::Value::rawNumber(std::to_string(pm), pm)},
            }));
        }
        d2 = json::Value::objectOf({
            {"numberedPatterns", json::Value((int64_t)N)},
            {"maxSegmentDevMm", json::Value::rawNumber(std::to_string(maxSegDev), maxSegDev)},
            {"totalDevMm", json::Value::rawNumber(std::to_string(totalDev), totalDev)},
            {"nativeTotalMm", json::Value::rawNumber(std::to_string(nativeTotal), nativeTotal)},
            {"expectedTotalMm", json::Value::rawNumber(std::to_string(expectedTotal), expectedTotal)},
            {"sharedLengthMm", json::Value::rawNumber(std::to_string(sharedLenMm), sharedLenMm)},
            {"allNumberedEdgesCovered", json::Value(allEdgesCovered)},
            {"referenceAgrees", json::Value(refAgree)},
            {"perPiece", std::move(per)},
        });
    }

    /* ---------- 闸门 3：撤回中间片，邻片对应边必须保住 ---------- */
    {
        std::vector<Piece> base = {
            rectPiece("A", 0, 0, 100000, 120000),
            rectPiece("B", 100000, 0, 200000, 120000),
            rectPiece("C", 200000, 0, 300000, 120000),
        };
        CutTicket before = buildCutPlanNative(polysOf(base), 1);

        std::vector<Piece> afterVec = {base[0], base[2]}; // 撤回 B
        CutTicket after = buildCutPlanNative(polysOf(afterVec), 1);

        bool aRightKept = false, cLeftKept = false;
        for (const CutSegment& s : after.segments) {
            for (size_t k = 0; k < s.owners.size(); ++k) {
                int pi = s.owners[k];
                int ei = s.ownerEdges[k];
                if (afterVec[(size_t)pi].id == "A" && ei == 1) aRightKept = true;
                if (afterVec[(size_t)pi].id == "C" && ei == 0) cLeftKept = true;
            }
        }
        bool noSharedAfter = after.sharedCount == 0;
        bool allEightKept = after.edgeCoverCount == 8;
        // 撤回 B：B 的四条边不再下刀，原 A-B、B-C 两条共边转为 A、C 的单边。
        // 邻片 A、C 的八条边一条不丢（edgeCoverCount==8 即保边证据），
        // 总刀路净减 B 的周长 440000µm 减去两条共边转回单边的增量 240000µm。
        bool lengthRelationExact =
            after.totalLengthUm == before.totalLengthUm - 200000;

        CutTicket restored = buildCutPlanNative(polysOf(base), 1);
        bool restoreOk = ticketGeometryEqual(restored, before, 1e-9) &&
                         restored.sharedCount == 2;

        g3 = aRightKept && cLeftKept && noSharedAfter && allEightKept &&
             lengthRelationExact && restoreOk;
        d3 = json::Value::objectOf({
            {"beforeSharedCuts", json::Value((int64_t)before.sharedCount)},
            {"afterSharedCuts", json::Value((int64_t)after.sharedCount)},
            {"neighborARightEdgeKept", json::Value(aRightKept)},
            {"neighborCLeftEdgeKept", json::Value(cLeftKept)},
            {"afterEdgesCovered", json::Value((int64_t)after.edgeCoverCount)},
            {"beforeTotalUm", json::Value((int64_t)before.totalLengthUm)},
            {"afterTotalUm", json::Value((int64_t)after.totalLengthUm)},
            {"lengthRelationExact", json::Value(lengthRelationExact)},
            {"restoreMatchesOriginal", json::Value(restoreOk)},
        });
    }

    /* ---------- 闸门 4：双核 2000 片，1.2s 硬账 + 5 倍提速 ---------- */
    {
        std::vector<Piece> dense = makeDenseLayout(2000);
        const int threads = 2;

        double t0 = nowMs();
        CutTicket nat = buildCutPlanNative(polysOf(dense), threads);
        double nativeMs = nowMs() - t0;

        double t1 = nowMs();
        CutTicket ref = buildCutPlanPairwise(polysOf(dense));
        double pairMs = nowMs() - t1;
        double speedup = pairMs / std::max(nativeMs, 1e-6);

        bool agree = ticketGeometryEqual(nat, ref, 1e-9);
        g4 = nativeMs < 1200.0 && speedup >= 5.0 && agree;
        d4 = json::Value::objectOf({
            {"pieces", json::Value((int64_t)dense.size())},
            {"threads", json::Value((int64_t)threads)},
            {"nativeMs", json::Value::rawNumber(std::to_string(nativeMs), nativeMs)},
            {"pairwiseMs", json::Value::rawNumber(std::to_string(pairMs), pairMs)},
            {"speedup", json::Value::rawNumber(std::to_string(speedup), speedup)},
            {"gate1200ms", json::Value(nativeMs < 1200.0)},
            {"gate5x", json::Value(speedup >= 5.0)},
            {"geometryAgrees", json::Value(agree)},
            {"nativeCutCount", json::Value((int64_t)nat.segments.size())},
            {"nativeSharedCuts", json::Value((int64_t)nat.sharedCount)},
            {"totalKnifeLengthMm", mmJson(nat.totalLengthUm)},
        });
    }

    cr.ok = g1 && g2 && g3 && g4;
    cr.report = json::Value::objectOf({
        {"command", json::Value("cutplan")},
        {"ok", json::Value(cr.ok)},
        {"gates", json::Value::objectOf({
            {"g1MixedBatchCrossCheck", json::Value(g1)},
            {"g2NumberedPatternLength0_2mm", json::Value(g2)},
            {"g3WithdrawKeepsNeighborEdges", json::Value(g3)},
            {"g4Dense2000Perf", json::Value(g4)},
        })},
        {"g1MixedBatch", std::move(d1)},
        {"g2NumberedPatterns", std::move(d2)},
        {"g3Withdraw", std::move(d3)},
        {"g4Perf", std::move(d4)},
    });
    return cr;
}

} // namespace nest
