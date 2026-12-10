#include "dataset.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_set>
#include <utility>

namespace nest {

namespace {

Polygon polyFromPoints(const std::string& id, const std::string& name,
                       std::vector<Pt> pts) {
    ensureCCW(pts);
    Polygon p;
    p.id = id;
    p.name = name;
    p.p = std::move(pts);
    p.box = makeBox(p.p);
    return p;
}

uint64_t pairKey64(int i, int j) {
    if (i > j) std::swap(i, j);
    return (uint64_t)(uint32_t)i << 32 | (uint32_t)j;
}

int zoneBitsForBox(const Box& b, const std::vector<Zone>& zones) {
    int bits = 0;
    for (size_t k = 0; k < zones.size(); ++k)
        if (boxesOverlap(b, zones[k].box)) bits |= (1 << (int)k);
    return bits;
}

} // namespace

std::vector<SamplePair> makeSamples() {
    std::vector<SamplePair> out;
    out.reserve(60);

    auto addPair = [&](const std::string& category, int k, SamplePair sp) {
        sp.category = category;
        const char* prefix = category == "edge_touch" ? "EDGE"
                           : category == "vertex_touch" ? "VERTEX"
                                                         : "INTRUSION";
        sp.id = "T-" + std::string(prefix) + "-" + (k < 10 ? "0" : "") +
                std::to_string(k);
        sp.index = k;
        out.push_back(std::move(sp));
    };

    // ---------- 20 对：贴着共边 ----------
    for (int k = 0; k < 20; ++k) {
        Rng rng(0xEDE00000ULL + (uint64_t)k * 0x9E3779B1ULL);
        SamplePair sp;
        sp.expectedVerdict = "edge_touch";
        sp.designedDepthUm = 0;
        const std::string tag = "共边样片#" + std::to_string(k + 1);
        sp.description = tag;

        if (k % 5 == 4) {
            i64 s = (i64)rng.nextInt(60000, 120000);
            sp.a = polyFromPoints("E" + std::to_string(k) + "-A", tag + "A(三角)",
                                  {{0, 0}, {s, 0}, {s, s}});
            sp.b = polyFromPoints("E" + std::to_string(k) + "-B", tag + "B(三角)",
                                  {{0, 0}, {s, s}, {0, s}});
            sp.description += "，对角共边";
        } else if (k % 2 == 0) {
            i64 H = (i64)rng.nextInt(60000, 200000);
            i64 X = (i64)rng.nextInt(80000, 180000);
            i64 Wb = (i64)rng.nextInt(60000, 160000);
            if (k % 4 == 0) {
                sp.a = rectPolygon("E" + std::to_string(k) + "-A", tag + "A",
                                   0, 0, X, H);
                sp.b = rectPolygon("E" + std::to_string(k) + "-B", tag + "B",
                                   X, 0, X + Wb, H);
                sp.description += "，竖直全段共边";
            } else {
                i64 a0 = (i64)rng.nextInt(0, 40000);
                i64 b0 = a0 + (i64)rng.nextInt(-40000, 40000);
                i64 Hb = (i64)rng.nextInt(60000, 140000);
                sp.a = rectPolygon("E" + std::to_string(k) + "-A", tag + "A",
                                    0, a0, X, a0 + H);
                sp.b = rectPolygon("E" + std::to_string(k) + "-B", tag + "B",
                                   X, b0, X + Wb, b0 + Hb);
                sp.description += "，竖直局部共边";
            }
        } else {
            i64 W = (i64)rng.nextInt(60000, 200000);
            i64 Y = (i64)rng.nextInt(80000, 180000);
            i64 Hb = (i64)rng.nextInt(60000, 160000);
            if (k % 4 == 1) {
                sp.a = rectPolygon("E" + std::to_string(k) + "-A", tag + "A",
                                   0, 0, W, Y);
                sp.b = rectPolygon("E" + std::to_string(k) + "-B", tag + "B",
                                   0, Y, W, Y + Hb);
                sp.description += "，水平全段共边";
            } else {
                i64 x0 = (i64)rng.nextInt(0, 40000);
                i64 b0 = x0 + (i64)rng.nextInt(-40000, 40000);
                i64 Wb = (i64)rng.nextInt(60000, 140000);
                sp.a = rectPolygon("E" + std::to_string(k) + "-A", tag + "A",
                                   x0, 0, x0 + W, Y);
                sp.b = rectPolygon("E" + std::to_string(k) + "-B", tag + "B",
                                   b0, Y, b0 + Wb, Y + Hb);
                sp.description += "，水平局部共边";
            }
        }
        addPair("edge_touch", k, std::move(sp));
    }

    // ---------- 20 对：只碰一个顶点 ----------
    for (int k = 0; k < 20; ++k) {
        Rng rng(0xA5A50000ULL + (uint64_t)k * 0x9E3779B1ULL);
        SamplePair sp;
        sp.expectedVerdict = "vertex_touch";
        sp.designedDepthUm = 0;
        const std::string tag = "碰点样片#" + std::to_string(k + 1);
        sp.description = tag;

        if (k % 2 == 0) {
            i64 ax0 = (i64)rng.nextInt(0, 50000);
            i64 ay0 = (i64)rng.nextInt(0, 50000);
            i64 Wa = (i64)rng.nextInt(60000, 180000);
            i64 Ha = (i64)rng.nextInt(60000, 180000);
            i64 Wb = (i64)rng.nextInt(50000, 150000);
            i64 Hb = (i64)rng.nextInt(50000, 150000);
            i64 ax1 = ax0 + Wa;
            i64 ay1 = ay0 + Ha;
            sp.a = rectPolygon("V" + std::to_string(k) + "-A", tag + "A",
                               ax0, ay0, ax1, ay1);
            int q = k % 4;
            if (q == 0) {
                sp.b = rectPolygon("V" + std::to_string(k) + "-B", tag + "B",
                                   ax1, ay1, ax1 + Wb, ay1 + Hb);
                sp.description += "，角-角(右上)";
            } else if (q == 1) {
                sp.b = rectPolygon("V" + std::to_string(k) + "-B", tag + "B",
                                   ax0 - Wb, ay1, ax0, ay1 + Hb);
                sp.description += "，角-角(左上)";
            } else if (q == 2) {
                sp.b = rectPolygon("V" + std::to_string(k) + "-B", tag + "B",
                                   ax1, ay0 - Hb, ax1 + Wb, ay0);
                sp.description += "，角-角(右下)";
            } else {
                sp.b = rectPolygon("V" + std::to_string(k) + "-B", tag + "B",
                                   ax0 - Wb, ay0 - Hb, ax0, ay0);
                sp.description += "，角-角(左下)";
            }
        } else {
            i64 X = (i64)rng.nextInt(80000, 160000);
            i64 H = (i64)rng.nextInt(120000, 220000);
            i64 py = (i64)rng.nextInt(25000, (int)(H - 25000));
            i64 W = (i64)rng.nextInt(60000, 140000);
            i64 h1 = (i64)rng.nextInt(20000, 60000);
            i64 h2 = (i64)rng.nextInt(20000, 60000);
            sp.a = rectPolygon("V" + std::to_string(k) + "-A", tag + "A",
                               0, 0, X, H);
            sp.b = polyFromPoints("V" + std::to_string(k) + "-B", tag + "B(三角尖点)",
                                  {{X, py}, {X + W, py - h1}, {X + W, py + h2}});
            sp.description += "，顶点落在对边内部";
        }
        addPair("vertex_touch", k, std::move(sp));
    }

    // ---------- 20 对：互相侵入恰好 0.1mm（100µm） ----------
    for (int k = 0; k < 20; ++k) {
        Rng rng(0x1D1E0000ULL + (uint64_t)k * 0x9E3779B1ULL);
        SamplePair sp;
        sp.expectedVerdict = "overlap";
        sp.designedDepthUm = 100;
        const std::string tag = "微侵入样片#" + std::to_string(k + 1);
        sp.description = tag + "，设计侵入量 0.100mm";
        int kind = k % 5;

        if (kind == 0) {
            i64 X = (i64)rng.nextInt(80000, 160000);
            i64 H = (i64)rng.nextInt(140000, 220000);
            i64 Hb = (i64)rng.nextInt(60000, (int)(H - 40000));
            i64 b0 = (i64)rng.nextInt(20000, (int)(H - Hb - 20000));
            i64 Wb = (i64)rng.nextInt(60000, 140000);
            sp.a = rectPolygon("I" + std::to_string(k) + "-A", tag + "A",
                               0, 0, X, H);
            sp.b = rectPolygon("I" + std::to_string(k) + "-B", tag + "B",
                               X - 100, b0, X - 100 + Wb, b0 + Hb);
            sp.description += "，水平侵入";
        } else if (kind == 1) {
            i64 W = (i64)rng.nextInt(140000, 220000);
            i64 Y = (i64)rng.nextInt(80000, 160000);
            i64 Wb = (i64)rng.nextInt(60000, (int)(W - 40000));
            i64 x0 = (i64)rng.nextInt(20000, (int)(W - Wb - 20000));
            i64 Hb = (i64)rng.nextInt(60000, 140000);
            sp.a = rectPolygon("I" + std::to_string(k) + "-A", tag + "A",
                               0, 0, W, Y);
            sp.b = rectPolygon("I" + std::to_string(k) + "-B", tag + "B",
                               x0, Y - 100, x0 + Wb, Y - 100 + Hb);
            sp.description += "，竖直侵入";
        } else if (kind == 2) {
            i64 ax0 = (i64)rng.nextInt(0, 40000);
            i64 ay0 = (i64)rng.nextInt(0, 40000);
            i64 Wa = (i64)rng.nextInt(90000, 180000);
            i64 Ha = (i64)rng.nextInt(90000, 180000);
            i64 Wb = (i64)rng.nextInt(80000, 160000);
            i64 Hb = (i64)rng.nextInt(80000, 160000);
            i64 ax1 = ax0 + Wa;
            i64 ay1 = ay0 + Ha;
            sp.a = rectPolygon("I" + std::to_string(k) + "-A", tag + "A",
                               ax0, ay0, ax1, ay1);
            sp.b = rectPolygon("I" + std::to_string(k) + "-B", tag + "B",
                               ax1 - 100, ay1 - 100,
                               ax1 - 100 + Wb, ay1 - 100 + Hb);
            sp.description += "，角点斜向侵入";
        } else if (kind == 3) {
            i64 X = (i64)rng.nextInt(80000, 160000);
            i64 H = (i64)rng.nextInt(140000, 220000);
            i64 py = (i64)rng.nextInt(30000, (int)(H - 30000));
            i64 W = (i64)rng.nextInt(60000, 140000);
            i64 h1 = (i64)rng.nextInt(25000, 60000);
            i64 h2 = (i64)rng.nextInt(25000, 60000);
            sp.a = rectPolygon("I" + std::to_string(k) + "-A", tag + "A",
                               0, 0, X, H);
            sp.b = polyFromPoints("I" + std::to_string(k) + "-B", tag + "B(尖点刺入)",
                                  {{X - 100, py}, {X + W, py - h1}, {X + W, py + h2}});
            sp.description += "，尖点刺入 0.1mm";
        } else {
            i64 ax0 = (i64)rng.nextInt(0, 40000);
            i64 ay0 = (i64)rng.nextInt(0, 40000);
            i64 Wa = (i64)rng.nextInt(90000, 180000);
            i64 Ha = (i64)rng.nextInt(90000, 180000);
            i64 Wb = (i64)rng.nextInt(80000, 160000);
            i64 Hb = (i64)rng.nextInt(80000, 160000);
            i64 ax1 = ax0 + Wa;
            i64 ay1 = ay0 + Ha;
            sp.a = rectPolygon("I" + std::to_string(k) + "-A", tag + "A",
                               ax0, ay0, ax1, ay1);
            sp.b = rectPolygon("I" + std::to_string(k) + "-B", tag + "B",
                               ax0 + 100 - Wb, ay1 + 100 - Hb,
                               ax0 + 100, ay1 + 100);
            sp.description += "，对角象限侵入";
        }
        addPair("intrusion", k, std::move(sp));
    }

    return out;
}

AcceptanceScene makeAcceptanceScene() {
    AcceptanceScene scene;
    scene.zones = {
        {"ZONE_A", "布区 A（左幅）", Box{0, 0, 1600000, 1200000, true}},
        {"ZONE_B", "布区 B（右幅）", Box{1600000, 0, 3200000, 1200000, true}},
    };

    Piece p1;
    p1.id = "P1";
    p1.name = "左片";
    p1.poly = rectPolygon("P1", "左片", 100000, 200000, 800000, 900000);
    p1.poly.zoneBits = zoneBitsForBox(p1.poly.box, scene.zones);

    Piece p2;
    p2.id = "P2";
    p2.name = "中片";
    p2.poly = rectPolygon("P2", "中片", 800000, 200000, 1500000, 900000);
    p2.poly.zoneBits = zoneBitsForBox(p2.poly.box, scene.zones);

    Piece p3;
    p3.id = "P3";
    p3.name = "跨区长片";
    p3.poly = rectPolygon("P3", "跨区长片", 1500000, 300000, 2400000, 800000);
    p3.poly.zoneBits = zoneBitsForBox(p3.poly.box, scene.zones);

    scene.pieces = {std::move(p1), std::move(p2), std::move(p3)};
    return scene;
}

BenchDataset makeBenchDataset(size_t pairCount, uint64_t seed) {
    Rng rng(seed);
    BenchDataset ds;

    const int cols = 38;
    const int rows = 34;
    const i64 pitch = 150000;
    const i64 originX = 120000;
    const i64 originY = 120000;

    auto addPolygon = [&](Polygon p) {
        p.id = "Q" + std::to_string(ds.pieces.size());
        p.box = makeBox(p.p);
        ensureCCW(p.p);
        p.box = makeBox(p.p);
        ds.pieces.push_back(std::move(p));
    };

    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            i64 cx = originX + (i64)c * pitch + rng.nextInt(-25000, 25000);
            i64 cy = originY + (i64)r * pitch + rng.nextInt(-25000, 25000);
            Polygon p;
            if (rng.nextDouble() < 0.72) {
                i64 w = (i64)rng.nextInt(60000, 130000);
                i64 h = (i64)rng.nextInt(60000, 130000);
                p.p = {{cx - w / 2, cy - h / 2},
                       {cx + w / 2, cy - h / 2},
                       {cx + w / 2, cy + h / 2},
                       {cx - w / 2, cy + h / 2}};
            } else {
                int nv = rng.nextInt(5, 8);
                i64 rx = (i64)rng.nextInt(30000, 70000);
                i64 ry = (i64)rng.nextInt(30000, 70000);
                for (int v = 0; v < nv; ++v) {
                    double ang = 2.0 * 3.14159265358979 * v / nv +
                                 rng.nextDouble() * 0.25;
                    i64 px = cx + (i64)(std::cos(ang) * rx * (0.8 + rng.nextDouble() * 0.4));
                    i64 py = cy + (i64)(std::sin(ang) * ry * (0.8 + rng.nextDouble() * 0.4));
                    p.p.push_back({px, py});
                }
            }
            addPolygon(std::move(p));
        }
    }

    // 致密簇：6x6、间距 60mm、片宽 70mm，制造一批确定性真实侵入与贴边。
    const int clusterW = 6;
    const i64 clusterPitch = 60000;
    const i64 clusterSize = 70000;
    const i64 clusterOx = 6400000;
    const i64 clusterOy = 200000;
    for (int r = 0; r < clusterW; ++r) {
        for (int c = 0; c < clusterW; ++c) {
            i64 x0 = clusterOx + (i64)c * clusterPitch;
            i64 y0 = clusterOy + (i64)r * clusterPitch;
            addPolygon(rectPolygon("", "", x0, y0, x0 + clusterSize, y0 + clusterSize));
        }
    }

    const int N = (int)ds.pieces.size();
    std::vector<std::pair<int, int>> all;
    all.reserve((size_t)N * (N - 1) / 2);
    for (int i = 0; i < N; ++i)
        for (int j = i + 1; j < N; ++j) all.emplace_back(i, j);

    std::unordered_set<uint64_t> chosen;
    chosen.reserve(pairCount * 2 + 1024);

    auto choose = [&](int i, int j) {
        if (i == j) return false;
        if (i > j) std::swap(i, j);
        uint64_t key = pairKey64(i, j);
        if (chosen.size() >= pairCount) return false;
        if (!chosen.insert(key).second) return false;
        ds.pairs.emplace_back(i, j);
        return true;
    };

    // 空间邻近候选：行内窗口 + 跨行窗口（覆盖网格与致密簇的相邻关系）。
    for (int i = 0; i < N; ++i) {
        for (int d = 1; d <= 46 && i + d < N; ++d) choose(i, i + d);
        for (int d : {cols, cols * 2, clusterW, clusterW * 2}) {
            if (i + d < N) choose(i, i + d);
        }
    }

    // 其余用确定性洗牌后的全量对填充，保证恰好 pairCount 且无重复。
    std::vector<std::pair<int, int>> shuffled = all;
    for (size_t i = shuffled.size(); i-- > 1;) {
        size_t j = rng.nextU64() % (i + 1);
        std::swap(shuffled[i], shuffled[j]);
    }
    for (auto [i, j] : shuffled) {
        if (ds.pairs.size() >= pairCount) break;
        choose(i, j);
    }

    return ds;
}

} // namespace nest
