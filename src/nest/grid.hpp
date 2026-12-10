#pragma once

#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "geom.hpp"

namespace nest {

struct CellKey {
    i64 cx = 0;
    i64 cy = 0;
    bool operator==(const CellKey& o) const { return cx == o.cx && cy == o.cy; }
};

struct CellKeyHash {
    size_t operator()(const CellKey& k) const noexcept {
        uint64_t h = std::hash<i64>{}(k.cx);
        h ^= std::hash<i64>{}(k.cy) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        return static_cast<size_t>(h);
    }
};

// 均匀网格宽相：每个片按包围盒覆盖的所有格子登记；
// 移动后只查询新包围盒覆盖的格子，得到局部候选邻居。
class SpatialGrid {
public:
    explicit SpatialGrid(i64 cellUm = 500000) : cell_(cellUm > 0 ? cellUm : 1) {}

    void clear() {
        cells_.clear();
        pieceCells_.clear();
    }

    std::vector<CellKey> coveredCells(const Box& box) const {
        std::vector<CellKey> keys;
        i64 cx0 = floorDiv(box.x0, cell_);
        i64 cx1 = floorDiv(box.x1, cell_);
        i64 cy0 = floorDiv(box.y0, cell_);
        i64 cy1 = floorDiv(box.y1, cell_);
        for (i64 cx = cx0; cx <= cx1; ++cx)
            for (i64 cy = cy0; cy <= cy1; ++cy)
                keys.push_back({cx, cy});
        return keys;
    }

    void insert(int idx, const Box& box) {
        std::vector<CellKey> keys = coveredCells(box);
        for (const CellKey& k : keys) cells_[k].push_back(idx);
        pieceCells_[idx] = std::move(keys);
    }

    void erase(int idx) {
        auto it = pieceCells_.find(idx);
        if (it == pieceCells_.end()) return;
        for (const CellKey& k : it->second) {
            auto cit = cells_.find(k);
            if (cit == cells_.end()) continue;
            auto& vec = cit->second;
            for (size_t i = 0; i < vec.size(); ++i) {
                if (vec[i] == idx) {
                    vec[i] = vec.back();
                    vec.pop_back();
                    break;
                }
            }
            if (vec.empty()) cells_.erase(cit);
        }
        pieceCells_.erase(it);
    }

    void update(int idx, const Box& newBox) {
        erase(idx);
        insert(idx, newBox);
    }

    std::vector<int> query(const Box& box) const {
        std::unordered_set<int> found;
        for (const CellKey& k : coveredCells(box)) {
            auto it = cells_.find(k);
            if (it == cells_.end()) continue;
            for (int idx : it->second) found.insert(idx);
        }
        std::vector<int> out(found.begin(), found.end());
        std::sort(out.begin(), out.end());
        return out;
    }

    size_t cellCount() const { return cells_.size(); }

private:
    static i64 floorDiv(i64 v, i64 d) {
        i64 q = v / d;
        i64 r = v % d;
        if (r != 0 && v < 0) --q;
        return q;
    }

    i64 cell_;
    std::unordered_map<CellKey, std::vector<int>, CellKeyHash> cells_;
    std::unordered_map<int, std::vector<CellKey>> pieceCells_;
};

} // namespace nest
