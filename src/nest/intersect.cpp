#include "intersect.hpp"

#include <cmath>
#include <cstring>
#include <utility>

namespace nest {

const char* verdictName(Verdict v) {
    switch (v) {
        case Verdict::None: return "None";
        case Verdict::TouchPoint: return "TouchPoint";
        case Verdict::TouchEdge: return "TouchEdge";
        case Verdict::Overlap: return "Overlap";
    }
    return "?";
}

const char* verdictLabel(Verdict v) {
    switch (v) {
        case Verdict::None: return "none";
        case Verdict::TouchPoint: return "vertex_touch";
        case Verdict::TouchEdge: return "edge_touch";
        case Verdict::Overlap: return "overlap";
    }
    return "unknown";
}

bool strictPointInPolygon(Pt p, const Polygon& poly) {
    const std::vector<Pt>& q = poly.p;
    const size_t n = q.size();
    if (n < 3) return false;
    for (size_t i = 0; i < n; ++i) {
        if (pointOnSegment(q[i], q[(i + 1) % n], p)) return false;
    }
    bool inside = false;
    for (size_t i = 0; i < n; ++i) {
        Pt a = q[i];
        Pt b = q[(i + 1) % n];
        if ((a.y > p.y) != (b.y > p.y)) {
            i128 dy = (i128)b.y - a.y;
            i128 num = (i128)(p.y - a.y) * (b.x - a.x) -
                       (i128)(p.x - a.x) * dy;
            if (num * dy > 0) inside = !inside;
        }
    }
    return inside;
}

uint64_t digestContourResult(const ContourResult& r) {
    uint64_t h = 1469598103934665603ULL;
    auto mixBytes = [&](const void* data, size_t len) {
        const unsigned char* p = static_cast<const unsigned char*>(data);
        for (size_t i = 0; i < len; ++i) {
            h ^= (uint64_t)p[i];
            h *= 1099511628211ULL;
        }
    };
    int verdict = static_cast<int>(r.verdict);
    unsigned char conflict = r.conflict ? 1 : 0;
    mixBytes(&verdict, sizeof(verdict));
    mixBytes(&conflict, sizeof(conflict));
    mixBytes(&r.penetrationUm, sizeof(r.penetrationUm));
    uint32_t count = static_cast<uint32_t>(r.contacts.size());
    mixBytes(&count, sizeof(count));
    for (const Contact& c : r.contacts) {
        int kind = c.kind;
        mixBytes(&kind, sizeof(kind));
        mixBytes(&c.ux, sizeof(c.ux));
        mixBytes(&c.uy, sizeof(c.uy));
    }
    return h;
}

namespace {

i128 max128(i128 a, i128 b) { return a > b ? a : b; }
i128 min128(i128 a, i128 b) { return a < b ? a : b; }

Contact makeCrossingContact(Pt a, Pt b, Pt c, Pt d, int edgeA, int edgeB) {
    i128 rx = (i128)b.x - a.x;
    i128 ry = (i128)b.y - a.y;
    i128 sx = (i128)d.x - c.x;
    i128 sy = (i128)d.y - c.y;
    i128 den = rx * sy - ry * sx;
    i128 qx = (i128)c.x - a.x;
    i128 qy = (i128)c.y - a.y;
    i128 tNum = qx * sy - qy * sx;
    long double t = (long double)tNum / (long double)den;
    long double ux = (long double)a.x + t * (long double)rx;
    long double uy = (long double)a.y + t * (long double)ry;
    Contact ct;
    ct.kind = 0;
    ct.edgeA = edgeA;
    ct.edgeB = edgeB;
    ct.ux = (i64)llroundl(ux);
    ct.uy = (i64)llroundl(uy);
    ct.xMm = (double)(ux / 1000.0L);
    ct.yMm = (double)(uy / 1000.0L);
    return ct;
}

Contact makePointContact(Pt p, int kind, int edgeA, int edgeB) {
    Contact ct;
    ct.kind = kind;
    ct.edgeA = edgeA;
    ct.edgeB = edgeB;
    ct.ux = p.x;
    ct.uy = p.y;
    ct.xMm = umToMm(p.x);
    ct.yMm = umToMm(p.y);
    return ct;
}

void pushContact(ContourResult& r, Contact c) {
    for (const Contact& e : r.contacts) {
        if (e.ux == c.ux && e.uy == c.uy && e.kind == c.kind) return;
    }
    r.contacts.push_back(std::move(c));
}

double minDistanceToPolygon(Pt p, const std::vector<Pt>& edges) {
    double best = 1e100;
    size_t n = edges.size();
    for (size_t i = 0; i < n; ++i) {
        best = std::min(best, pointSegmentDistanceUm(p, edges[i], edges[(i + 1) % n]));
    }
    return best;
}

} // namespace

ContourResult intersectContours(const Polygon& A, const Polygon& B) {
    ContourResult r;
    if (A.empty() || B.empty() || !boxesOverlap(A.box, B.box)) {
        r.verdict = Verdict::None;
        r.digest = digestContourResult(r);
        return r;
    }

    const std::vector<Pt>& a = A.p;
    const std::vector<Pt>& b = B.p;
    const size_t n = a.size();
    const size_t m = b.size();

    bool sameSideCollinear = false;
    bool oppositeCollinear = false;
    i64 maxOverlapLenUm = 0;
    bool stopScan = false;

    for (size_t i = 0; i < n && !stopScan; ++i) {
        Pt a1 = a[i];
        Pt a2 = a[(i + 1) % n];
        for (size_t j = 0; j < m; ++j) {
            r.edgePairChecks++;
            Pt b1 = b[j];
            Pt b2 = b[(j + 1) % m];

            i128 o1 = orient(a1, a2, b1);
            i128 o2 = orient(a1, a2, b2);
            i128 o3 = orient(b1, b2, a1);
            i128 o4 = orient(b1, b2, a2);

            bool straddle12 = (o1 > 0 && o2 < 0) || (o1 < 0 && o2 > 0);
            bool straddle34 = (o3 > 0 && o4 < 0) || (o3 < 0 && o4 > 0);
            if (straddle12 && straddle34) {
                pushContact(r, makeCrossingContact(a1, a2, b1, b2, (int)i, (int)j));
                r.conflict = true;
                r.verdict = Verdict::Overlap;
                stopScan = true;
                break;
            }

            if (o1 == 0 && o2 == 0) {
                i128 ex = (i128)a2.x - a1.x;
                i128 ey = (i128)a2.y - a1.y;
                i128 len2 = ex * ex + ey * ey;
                if (len2 == 0) continue;

                i128 tC = (i128)(b1.x - a1.x) * ex + (i128)(b1.y - a1.y) * ey;
                i128 tD = (i128)(b2.x - a1.x) * ex + (i128)(b2.y - a1.y) * ey;
                i128 lo = max128(0, min128(tC, tD));
                i128 hi = min128(len2, max128(tC, tD));

                if (hi > lo) {
                    i128 dirDot = ex * ((i128)b2.x - b1.x) + ey * ((i128)b2.y - b1.y);
                    if (dirDot > 0) sameSideCollinear = true;
                    else oppositeCollinear = true;

                    long double span = (long double)(hi - lo) / sqrtl((long double)len2);
                    i64 spanUm = (i64)llroundl(span);
                    maxOverlapLenUm = std::max(maxOverlapLenUm, spanUm);

                    i128 mid = lo + (hi - lo) / 2;
                    long double ux = (long double)a1.x +
                                     (long double)mid * (long double)ex / (long double)len2;
                    long double uy = (long double)a1.y +
                                     (long double)mid * (long double)ey / (long double)len2;
                    Contact midc;
                    midc.kind = 2;
                    midc.edgeA = (int)i;
                    midc.edgeB = (int)j;
                    midc.ux = (i64)llroundl(ux);
                    midc.uy = (i64)llroundl(uy);
                    midc.xMm = (double)(ux / 1000.0L);
                    midc.yMm = (double)(uy / 1000.0L);
                    pushContact(r, std::move(midc));

                    if (sameSideCollinear) {
                        r.conflict = true;
                        r.verdict = Verdict::Overlap;
                        stopScan = true;
                        break;
                    }
                } else {
                    if (pointOnSegment(a1, a2, b1))
                        pushContact(r, makePointContact(b1, 1, (int)i, (int)j));
                    if (pointOnSegment(a1, a2, b2))
                        pushContact(r, makePointContact(b2, 1, (int)i, (int)j));
                }
            } else {
                if (o1 == 0 && pointOnSegment(a1, a2, b1))
                    pushContact(r, makePointContact(b1, 1, (int)i, (int)j));
                if (o2 == 0 && pointOnSegment(a1, a2, b2))
                    pushContact(r, makePointContact(b2, 1, (int)i, (int)j));
                if (o3 == 0 && pointOnSegment(b1, b2, a1))
                    pushContact(r, makePointContact(a1, 1, (int)i, (int)j));
                if (o4 == 0 && pointOnSegment(b1, b2, a2))
                    pushContact(r, makePointContact(a2, 1, (int)i, (int)j));
            }
        }
    }

    std::vector<Pt> aInsideB;
    std::vector<Pt> bInsideA;
    for (const Pt& p : a) {
        if (strictPointInPolygon(p, B)) aInsideB.push_back(p);
    }
    for (const Pt& p : b) {
        if (strictPointInPolygon(p, A)) bInsideA.push_back(p);
    }

    if (!r.conflict && (!aInsideB.empty() || !bInsideA.empty())) {
        r.conflict = true;
        r.verdict = Verdict::Overlap;
    }

    if (r.conflict) {
        if (r.verdict != Verdict::Overlap) r.verdict = Verdict::Overlap;
        double best = 1e100;
        for (const Pt& p : aInsideB)
            best = std::min(best, minDistanceToPolygon(p, b));
        for (const Pt& p : bInsideA)
            best = std::min(best, minDistanceToPolygon(p, a));
        if (best < 1e90) r.penetrationUm = (i64)llround(best);
    } else if (oppositeCollinear && maxOverlapLenUm > 0) {
        r.verdict = Verdict::TouchEdge;
    } else if (!r.contacts.empty()) {
        r.verdict = Verdict::TouchPoint;
    } else {
        r.verdict = Verdict::None;
    }

    r.digest = digestContourResult(r);
    return r;
}

} // namespace nest
