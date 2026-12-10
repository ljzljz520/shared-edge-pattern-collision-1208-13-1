#include "reference.hpp"

#include <algorithm>
#include <cmath>

namespace nest::ref {

namespace {

int windingNumber(Pt p, const Polygon& poly) {
    int wn = 0;
    const auto& q = poly.p;
    for (size_t i = 0; i < q.size(); ++i) {
        Pt a = q[i];
        Pt b = q[(i + 1) % q.size()];
        if (pointOnSegment(a, b, p)) return 0; // 边界由调用方另行处理
        i128 c = orient(a, b, p);
        if (a.y <= p.y) {
            if (b.y > p.y && c > 0) ++wn;
        } else {
            if (b.y <= p.y && c < 0) --wn;
        }
    }
    return wn;
}

bool strictlyInside(Pt p, const Polygon& poly) {
    return windingNumber(p, poly) != 0;
}

i64 collinearOverlapLengthUm(Pt a1, Pt a2, Pt b1, Pt b2, bool& sameDir) {
    i128 dx = (i128)a2.x - a1.x;
    i128 dy = (i128)a2.y - a1.y;
    i128 l2 = dx * dx + dy * dy;
    if (l2 == 0) return 0;
    i128 tb1 = (i128)(b1.x - a1.x) * dx + (i128)(b1.y - a1.y) * dy;
    i128 tb2 = (i128)(b2.x - a1.x) * dx + (i128)(b2.y - a1.y) * dy;
    i128 lo = std::max<i128>(0, std::min(tb1, tb2));
    i128 hi = std::min<i128>(l2, std::max(tb1, tb2));
    sameDir = ((i128)(a2.x - a1.x) * (b2.x - b1.x) +
               (i128)(a2.y - a1.y) * (b2.y - b1.y)) > 0;
    if (hi <= lo) return 0;
    long double len = (long double)(hi - lo) / std::sqrt((long double)l2);
    return (i64)llroundl(len);
}

} // namespace

RefResult checkPair(const Polygon& A, const Polygon& B) {
    RefResult out;
    const auto& ea = A.p;
    const auto& eb = B.p;

    for (size_t i = 0; i < ea.size(); ++i) {
        Pt a1 = ea[i];
        Pt a2 = ea[(i + 1) % ea.size()];
        for (size_t j = 0; j < eb.size(); ++j) {
            ++out.edgePairChecks;
            Pt b1 = eb[j];
            Pt b2 = eb[(j + 1) % eb.size()];

            i128 q1 = orient(a1, a2, b1);
            i128 q2 = orient(a1, a2, b2);
            i128 q3 = orient(b1, b2, a1);
            i128 q4 = orient(b1, b2, a2);

            bool crossAB = (q1 > 0 && q2 < 0) || (q1 < 0 && q2 > 0);
            bool crossCD = (q3 > 0 && q4 < 0) || (q3 < 0 && q4 > 0);
            if (crossAB && crossCD) {
                ++out.properCrossings;
                continue;
            }

            if (q1 == 0 && q2 == 0) {
                bool sameDir = false;
                i64 len = collinearOverlapLengthUm(a1, a2, b1, b2, sameDir);
                if (len > 0) {
                    ++out.collinearOverlaps;
                    out.maxCollinearOverlapUm =
                        std::max(out.maxCollinearOverlapUm, len);
                    if (sameDir) out.sameSideCollinear = true;
                    else out.oppositeSideCollinear = true;
                } else {
                    if (pointOnSegment(a1, a2, b1)) ++out.pointContacts;
                    if (pointOnSegment(a1, a2, b2)) ++out.pointContacts;
                }
                continue;
            }

            if (q1 == 0 && pointOnSegment(a1, a2, b1)) ++out.pointContacts;
            if (q2 == 0 && pointOnSegment(a1, a2, b2)) ++out.pointContacts;
            if (q3 == 0 && pointOnSegment(b1, b2, a1)) ++out.pointContacts;
            if (q4 == 0 && pointOnSegment(b1, b2, a2)) ++out.pointContacts;
        }
    }

    for (const Pt& p : ea)
        if (strictlyInside(p, B)) ++out.strictInsideVertices;
    for (const Pt& p : eb)
        if (strictlyInside(p, A)) ++out.strictInsideVertices;

    out.conflict = out.properCrossings > 0 ||
                   out.sameSideCollinear ||
                   out.strictInsideVertices > 0;

    if (out.conflict) {
        out.verdict = "overlap";
    } else if (out.oppositeSideCollinear && out.maxCollinearOverlapUm > 0) {
        out.verdict = "edge_touch";
    } else if (out.pointContacts > 0) {
        out.verdict = "vertex_touch";
    } else {
        out.verdict = "none";
    }
    return out;
}

} // namespace nest::ref
