#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

#include "json.hpp"

namespace nest {

using i64 = int64_t;
using i128 = __int128_t;

constexpr i64 UM_PER_MM = 1000;

struct Pt {
    i64 x = 0;
    i64 y = 0;
};

inline bool operator==(const Pt& a, const Pt& b) { return a.x == b.x && a.y == b.y; }
inline bool operator!=(const Pt& a, const Pt& b) { return !(a == b); }

struct Box {
    i64 x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    bool valid = false;
};

struct Zone {
    std::string id;
    std::string name;
    Box box;
};

struct Polygon {
    std::string id;
    std::string name;
    std::vector<Pt> p;
    Box box;
    int zoneBits = 0; // bit 0 -> zone A, bit 1 -> zone B

    bool empty() const { return p.size() < 3; }
};

inline i64 mmToUm(double mm) {
    return (i64)std::llround(mm * (double)UM_PER_MM);
}

inline double umToMm(i64 u) {
    return (double)u / (double)UM_PER_MM;
}

inline std::string formatMm(i64 u) {
    bool neg = u < 0;
    i64 a = neg ? -u : u;
    i64 whole = a / UM_PER_MM;
    i64 frac = a % UM_PER_MM;
    std::string s;
    if (neg) s.push_back('-');
    s += std::to_string(whole);
    s.push_back('.');
    char buf[4];
    buf[0] = char('0' + (frac / 100) % 10);
    buf[1] = char('0' + (frac / 10) % 10);
    buf[2] = char('0' + frac % 10);
    buf[3] = '\0';
    s += buf;
    return s;
}

inline json::Value mmJson(i64 u) {
    return json::Value::rawNumber(formatMm(u), umToMm(u));
}

inline i128 orient(Pt a, Pt b, Pt c) {
    return (i128)(b.x - a.x) * (c.y - a.y) - (i128)(b.y - a.y) * (c.x - a.x);
}

inline int sgn(i128 v) { return (v > 0) - (v < 0); }

inline bool pointOnSegment(Pt a, Pt b, Pt p) {
    if (orient(a, b, p) != 0) return false;
    return p.x >= std::min(a.x, b.x) && p.x <= std::max(a.x, b.x) &&
           p.y >= std::min(a.y, b.y) && p.y <= std::max(a.y, b.y);
}

inline Box makeBox(const std::vector<Pt>& pts) {
    Box b;
    if (pts.empty()) return b;
    b.x0 = b.x1 = pts[0].x;
    b.y0 = b.y1 = pts[0].y;
    for (const Pt& q : pts) {
        b.x0 = std::min(b.x0, q.x);
        b.x1 = std::max(b.x1, q.x);
        b.y0 = std::min(b.y0, q.y);
        b.y1 = std::max(b.y1, q.y);
    }
    b.valid = true;
    return b;
}

inline bool boxesOverlap(const Box& a, const Box& b) {
    if (!a.valid || !b.valid) return false;
    return !(a.x1 < b.x0 || b.x1 < a.x0 || a.y1 < b.y0 || b.y1 < a.y0);
}

inline i128 signedArea2(const std::vector<Pt>& pts) {
    i128 area = 0;
    size_t n = pts.size();
    for (size_t i = 0; i < n; ++i) {
        const Pt& a = pts[i];
        const Pt& b = pts[(i + 1) % n];
        area += (i128)a.x * b.y - (i128)a.y * b.x;
    }
    return area;
}

inline void ensureCCW(std::vector<Pt>& pts) {
    if (signedArea2(pts) < 0) std::reverse(pts.begin(), pts.end());
}

inline Polygon rectPolygon(const std::string& id, const std::string& name,
                           i64 x0, i64 y0, i64 x1, i64 y1) {
    Polygon poly;
    poly.id = id;
    poly.name = name;
    poly.p = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
    poly.box = makeBox(poly.p);
    return poly;
}

inline Polygon translated(const Polygon& src, i64 dx, i64 dy) {
    Polygon out = src;
    for (Pt& q : out.p) {
        q.x += dx;
        q.y += dy;
    }
    out.box = makeBox(out.p);
    return out;
}

inline double pointSegmentDistanceUm(Pt p, Pt a, Pt b) {
    i128 vx = (i128)b.x - a.x;
    i128 vy = (i128)b.y - a.y;
    i128 wx = (i128)p.x - a.x;
    i128 wy = (i128)p.y - a.y;
    i128 len2 = vx * vx + vy * vy;
    if (len2 == 0) {
        i128 dx = (i128)p.x - a.x;
        i128 dy = (i128)p.y - a.y;
        return std::sqrt((double)(dx * dx + dy * dy));
    }
    i128 tNum = wx * vx + wy * vy;
    i128 dist2;
    if (tNum <= 0) {
        dist2 = wx * wx + wy * wy;
    } else if (tNum >= len2) {
        i128 dx = (i128)p.x - b.x;
        i128 dy = (i128)p.y - b.y;
        dist2 = dx * dx + dy * dy;
    } else {
        i128 cross = wx * vy - wy * vx;
        dist2 = cross * cross / len2;
    }
    return std::sqrt((double)dist2);
}

} // namespace nest
