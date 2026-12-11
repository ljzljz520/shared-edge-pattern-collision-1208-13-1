#include "cutplan.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <map>
#include <thread>
#include <unordered_map>
#include <utility>

namespace nest::cut {

namespace {

using i64 = nest::i64;
using i128 = nest::i128;

// 一条登记边及其在原轮廓上的归属。
struct EdgeRec {
    int piece;
    int edge;
    Pt p;
    Pt q;
    int sign; // 相对直线键标准方向的朝向：+1 同向 / -1 反向
};

struct LineKey {
    i64 ux, uy, c;
    bool operator==(const LineKey& o) const {
        return ux == o.ux && uy == o.uy && c == o.c;
    }
};

struct LineKeyHash {
    size_t operator()(const LineKey& k) const noexcept {
        uint64_t h = std::hash<i64>{}(k.ux);
        h ^= std::hash<i64>{}(k.uy) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        h ^= std::hash<i64>{}(k.c) + 0x9e3779b97f4a7c15ULL + (h << 12) + (h >> 4);
        return static_cast<size_t>(h);
    }
};

struct LineGroup {
    LineKey key;
    std::vector<EdgeRec> edges;
};

struct Event {
    i64 t;
    int kind; // +1 加入 / -1 离开
    int edge; // EdgeRec 在组内的下标
};

i64 gcdAbs(i64 a, i64 b) {
    i64 x = a < 0 ? -a : a;
    i64 y = b < 0 ? -b : b;
    while (y) {
        i64 r = x % y;
        x = y;
        y = r;
    }
    return x;
}

// 直线键：标准方向 (ux,uy)（首个非零分量为正）+ 线常数 c=P·u_rot，
// u_rot=(-uy,ux) 为 u 的单位法线。共线且反向的边落到同一键；
// 方向相反的边 sign 相反。
LineKey lineKeyOf(Pt p, Pt q, int& sign) {
    i64 dx = q.x - p.x;
    i64 dy = q.y - p.y;
    i64 g = gcdAbs(dx, dy);
    i64 ux = dx / g;
    i64 uy = dy / g;
    sign = 1;
    if (ux < 0 || (ux == 0 && uy < 0)) {
        ux = -ux;
        uy = -uy;
        sign = -1;
    }
    i128 c128 = -(i128)uy * p.x + (i128)ux * p.y; // 法线偏移，标识哪条线
    return {ux, uy, (i64)c128};
}

// 线上位置标量 s=P·u（沿标准方向投影）。沿直线单调变化：
// 横边随 x、竖边随 y、斜边随两者线性变化，都不会退化成常数。
i64 projectT(Pt p, const LineKey& key) {
    return (i64)((i128)p.x * key.ux + (i128)p.y * key.uy);
}

i64 segLengthUm(Pt a, Pt b) {
    i128 dx = (i128)b.x - a.x;
    i128 dy = (i128)b.y - a.y;
    return (i64)std::llround(std::sqrt((double)(dx * dx + dy * dy)));
}

// 由线上位置 s=P·u 还原点。标准方向 u=(ux,uy) 已归一化（gcd=1），
// 取组内任一边端点 p0，沿 u 走 s-s0 个整数步。
Pt pointAtT(const LineGroup& grp, i64 s) {
    const EdgeRec& e0 = grp.edges.front();
    Pt p0 = e0.p;
    i64 s0 = p0.x * grp.key.ux + p0.y * grp.key.uy;
    i64 steps = s - s0;
    return {p0.x + steps * grp.key.ux, p0.y + steps * grp.key.uy};
}

std::vector<LineGroup> buildGroups(const std::vector<Polygon>& polys) {
    std::unordered_map<LineKey, size_t, LineKeyHash> index;
    std::vector<LineGroup> groups;
    for (int pi = 0; pi < (int)polys.size(); ++pi) {
        const std::vector<Pt>& pts = polys[pi].p;
        size_t n = pts.size();
        if (n < 3) continue;
        for (size_t e = 0; e < n; ++e) {
            Pt p = pts[e];
            Pt q = pts[(e + 1) % n];
            if (p == q) continue;
            int sign;
            LineKey key = lineKeyOf(p, q, sign);
            auto it = index.find(key);
            size_t gi;
            if (it == index.end()) {
                gi = groups.size();
                index.emplace(key, gi);
                groups.push_back({key, {}});
            } else {
                gi = it->second;
            }
            groups[gi].edges.push_back({pi, (int)e, p, q, sign});
        }
    }
    return groups;
}

void emitSweep(const LineGroup& grp, const std::vector<std::pair<i64, i64>>& sharedRanges,
               const std::vector<Event>& events, std::vector<CutSegment>& out) {
    // 区间 [prevT, ev.t] 是否被逐边两两比对确认为异向共边。
    auto isSharedRange = [&](i64 lo, i64 hi) {
        if (hi <= lo) return false;
        for (auto [s0, s1] : sharedRanges)
            if (lo >= s0 && hi <= s1) return true;
        return false;
    };
    std::vector<int> active;
    i64 prevT = 0;
    bool have = false;
    for (const Event& ev : events) {
        if (have && ev.t > prevT && !active.empty()) {
            bool sharedNow = isSharedRange(prevT, ev.t);
            Pt a = pointAtT(grp, prevT);
            Pt b = pointAtT(grp, ev.t);
            i64 len = segLengthUm(a, b);
            if (sharedNow) {
                // 异向贴合：整段只领一刀，归属保留全部在场片。
                CutSegment seg;
                seg.a = a;
                seg.b = b;
                seg.shared = true;
                seg.lengthUm = len;
                for (int idx : active) {
                    const EdgeRec& er = grp.edges[(size_t)idx];
                    seg.owners.push_back(er.piece);
                    seg.ownerEdges.push_back(er.edge);
                }
                out.push_back(std::move(seg));
            } else {
                // 无对向边：每条边各自单独留着（端点相接的区间也走这里）。
                for (int idx : active) {
                    const EdgeRec& er = grp.edges[(size_t)idx];
                    CutSegment seg;
                    seg.a = a;
                    seg.b = b;
                    seg.shared = false;
                    seg.lengthUm = len;
                    seg.owners.push_back(er.piece);
                    seg.ownerEdges.push_back(er.edge);
                    out.push_back(std::move(seg));
                }
            }
        }
        if (ev.kind == +1) active.push_back(ev.edge);
        else
            active.erase(std::find(active.begin(), active.end(), ev.edge));
        prevT = ev.t;
        have = true;
    }
}

std::vector<Event> groupEvents(const LineGroup& grp) {
    std::vector<Event> events;
    events.reserve(grp.edges.size() * 2);
    for (size_t e = 0; e < grp.edges.size(); ++e) {
        const EdgeRec& er = grp.edges[e];
        i64 t0 = projectT(er.p, grp.key);
        i64 t1 = projectT(er.q, grp.key);
        if (t0 == t1) continue;
        if (t0 > t1) std::swap(t0, t1);
        events.push_back({t0, +1, (int)e});
        events.push_back({t1, -1, (int)e});
    }
    std::sort(events.begin(), events.end(), [](const Event& a, const Event& b) {
        if (a.t != b.t) return a.t < b.t;
        return a.kind < b.kind; // 离开(-1)排在加入(+1)前，端点处不产生零长段
    });
    return events;
}

// 组内事件扫描：同号（同向）重叠按归属各自出段；异向重叠归并成单刀共边。
// 仅端点相接（t 区间首尾相等）不会进入同一开区间，因此两条边各自保留。
std::vector<CutSegment> sweepGroup(const LineGroup& grp) {
    std::vector<Event> events = groupEvents(grp);
    std::vector<CutSegment> out;
    std::vector<int> active;
    i64 prevT = 0;
    bool have = false;
    for (const Event& ev : events) {
        if (have && ev.t > prevT && !active.empty()) {
            int neg = 0, pos = 0;
            for (int idx : active) {
                if (grp.edges[(size_t)idx].sign > 0) ++pos;
                else ++neg;
            }
            Pt a = pointAtT(grp, prevT);
            Pt b = pointAtT(grp, ev.t);
            i64 len = segLengthUm(a, b);
            if (neg > 0 && pos > 0) {
                CutSegment seg;
                seg.a = a;
                seg.b = b;
                seg.shared = true;
                seg.lengthUm = len;
                for (int idx : active) {
                    const EdgeRec& er = grp.edges[(size_t)idx];
                    seg.owners.push_back(er.piece);
                    seg.ownerEdges.push_back(er.edge);
                }
                out.push_back(std::move(seg));
            } else {
                for (int idx : active) {
                    const EdgeRec& er = grp.edges[(size_t)idx];
                    CutSegment seg;
                    seg.a = a;
                    seg.b = b;
                    seg.shared = false;
                    seg.lengthUm = len;
                    seg.owners.push_back(er.piece);
                    seg.ownerEdges.push_back(er.edge);
                    out.push_back(std::move(seg));
                }
            }
        }
        if (ev.kind == +1) active.push_back(ev.edge);
        else
            active.erase(std::find(active.begin(), active.end(), ev.edge));
        prevT = ev.t;
        have = true;
    }
    return out;
}

// 刀路按 (片序, 原边序, 起点) 稳定排序，保证两条构建路径输出顺序一致。
void orderSegments(std::vector<CutSegment>& segs) {
    auto keyOf = [](const CutSegment& s) {
        return std::tuple<int, int, i64, i64, i64, i64>(
            s.owners.empty() ? INT32_MAX : s.owners.front(),
            s.ownerEdges.empty() ? INT32_MAX : s.ownerEdges.front(),
            s.a.x, s.a.y, s.b.x, s.b.y);
    };
    std::sort(segs.begin(), segs.end(),
              [&](const CutSegment& x, const CutSegment& y) { return keyOf(x) < keyOf(y); });
}

CutTicket finalize(std::vector<CutSegment> segs, const std::vector<Polygon>& polys,
                   const std::vector<std::string>& withdrawn) {
    orderSegments(segs);
    CutTicket ticket;
    ticket.pieceCount = (int)polys.size();
    ticket.withdrawnIds = withdrawn;
    ticket.totalLengthUm = 0;
    ticket.sharedCount = 0;
    ticket.edgeCoverCount = 0;
    std::map<std::pair<int, int>, int> covered;
    for (CutSegment& s : segs) {
        s.id = (int)ticket.segments.size() + 1;
        ticket.totalLengthUm += s.lengthUm;
        if (s.shared) ++ticket.sharedCount;
        for (size_t k = 0; k < s.owners.size(); ++k)
            covered[{s.owners[k], s.ownerEdges[k]}] = 1;
        ticket.segments.push_back(std::move(s));
    }
    ticket.edgeCoverCount = (int)covered.size();
    return ticket;
}

} // namespace

CutTicket buildCutPlanNative(const std::vector<Polygon>& polys, int threads) {
    std::vector<LineGroup> groups = buildGroups(polys);
    std::vector<CutSegment> all;

    int T = threads > 0 ? threads : 1;
    if (T <= 1 || groups.size() < 64) {
        for (const LineGroup& g : groups) {
            std::vector<CutSegment> part = sweepGroup(g);
            all.insert(all.end(), std::make_move_iterator(part.begin()),
                       std::make_move_iterator(part.end()));
        }
    } else {
        T = std::min(T, (int)groups.size());
        std::vector<std::vector<CutSegment>> perThread((size_t)T);
        std::atomic<size_t> next{0};
        std::vector<std::thread> workers;
        workers.reserve((size_t)T);
        for (int w = 0; w < T; ++w) {
            workers.emplace_back([&, w]() {
                size_t gi;
                while ((gi = next.fetch_add(1, std::memory_order_relaxed)) < groups.size()) {
                    std::vector<CutSegment> part = sweepGroup(groups[gi]);
                    perThread[(size_t)w].insert(perThread[(size_t)w].end(),
                                                std::make_move_iterator(part.begin()),
                                                std::make_move_iterator(part.end()));
                }
            });
        }
        for (std::thread& th : workers) th.join();
        for (auto& part : perThread)
            all.insert(all.end(), std::make_move_iterator(part.begin()),
                       std::make_move_iterator(part.end()));
    }
    return finalize(std::move(all), polys, {});
}

CutTicket buildCutPlanPairwise(const std::vector<Polygon>& polys) {
    std::vector<LineGroup> groups = buildGroups(polys);

    // 摊平全部边为全局有向边表，逐边两两枚举（O(E^2)，单线程、不借分组加速）。
    struct GlobalEdge {
        size_t group;
        EdgeRec er;
        LineKey key;
    };
    std::vector<GlobalEdge> all;
    for (size_t gi = 0; gi < groups.size(); ++gi)
        for (const EdgeRec& er : groups[gi].edges)
            all.push_back({gi, er, groups[gi].key});

    // 每条直线上由两两比对确认的异向正长度重叠 t 区间。
    std::vector<std::vector<std::pair<i64, i64>>> sharedByGroup(groups.size());
    for (size_t i = 0; i < all.size(); ++i) {
        for (size_t j = i + 1; j < all.size(); ++j) {
            const GlobalEdge& x = all[i];
            const GlobalEdge& y = all[j];
            if (x.er.piece == y.er.piece) continue;      // 同片边不并刀
            if (!(x.key == y.key)) continue;             // 直线键不同即不共线
            if (x.er.sign == y.er.sign) continue;        // 同向不并刀
            i64 at0 = projectT(x.er.p, x.key), at1 = projectT(x.er.q, x.key);
            i64 bt0 = projectT(y.er.p, y.key), bt1 = projectT(y.er.q, y.key);
            if (at0 > at1) std::swap(at0, at1);
            if (bt0 > bt1) std::swap(bt0, bt1);
            i64 lo = std::max(at0, bt0);
            i64 hi = std::min(at1, bt1);
            // hi<=lo：只在端点挨在一起，不记共边，两条边随后各自保留。
            if (hi > lo) sharedByGroup[x.group].push_back({lo, hi});
        }
    }

    // 与原生归并相同的事件切分口径出段，共边区间用上面的两两比对结果标记。
    std::vector<CutSegment> out;
    for (size_t gi = 0; gi < groups.size(); ++gi) {
        const LineGroup& g = groups[gi];
        std::vector<Event> events = groupEvents(g);
        emitSweep(g, sharedByGroup[gi], events, out);
    }
    return finalize(std::move(out), polys, {});
}

bool sameGeometry(const CutSegment& x, const CutSegment& y) {
    if (x.lengthUm != y.lengthUm) return false;
    bool sameDir = x.a == y.a && x.b == y.b;
    bool oppDir = x.a == y.b && x.b == y.a;
    return sameDir || oppDir;
}

bool ticketGeometryEqual(const CutTicket& native, const CutTicket& reference,
                         double toleranceMm) {
    if (native.segments.size() != reference.segments.size()) return false;
    if (std::abs(nest::umToMm(native.totalLengthUm - reference.totalLengthUm)) >
        toleranceMm)
        return false;
    std::vector<char> used(reference.segments.size(), 0);
    for (const CutSegment& s : native.segments) {
        bool found = false;
        for (size_t k = 0; k < reference.segments.size(); ++k) {
            if (!used[k] && sameGeometry(s, reference.segments[k])) {
                used[k] = 1;
                found = true;
                break;
            }
        }
        if (!found) return false;
    }
    return true;
}

} // namespace nest::cut
