#pragma once

#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "grid.hpp"
#include "intersect.hpp"
#include "json.hpp"
#include "cutplan.hpp"

namespace nest {

struct Piece {
    std::string id;
    std::string name;
    Polygon poly;
};

struct PairEval {
    std::string aId;
    std::string bId;
    std::string resultId;
    ContourResult result;
};

struct EvalSnapshot {
    uint64_t evalId = 0;
    std::string movedId;
    std::vector<PairEval> pairs;
    double wallUs = 0.0;
    int candidates = 0;
    int nativeCalls = 0;
};

class LayoutEngine {
public:
    LayoutEngine();

    void setZones(std::vector<Zone> zones);
    void setPieces(std::vector<Piece> pieces);

    const std::vector<Zone>& zones() const { return zones_; }
    const std::vector<Piece>& pieces() const { return pieces_; }
    const Piece* findPiece(const std::string& id) const;
    int indexOf(const std::string& id) const;

    // 拖拽路径：替换被拖片的当前轮廓（µm 坐标，调用方已量化），
    // 网格局部取候选，每对只调用一次 intersectContours。
    EvalSnapshot movePieceContour(const std::string& id, std::vector<Pt> posed);

    // 批量路径：对当前台面全部片两两过检，同一原生函数，可多线程。
    EvalSnapshot evaluateAll(int threads);

    // 任意候选对列表的并行判定（benchmark / 外部批量），结果按输入顺序返回。
    std::vector<PairEval> evaluatePairs(const std::vector<std::pair<int, int>>& pairs,
                                        int threads) const;

    const std::map<std::string, PairEval>& latestResults() const { return latest_; }
    uint64_t lastEvalId() const { return evalSeq_; }
    const EvalSnapshot& lastSnapshot() const { return lastSnap_; }

    json::Value buildPairJson(const PairEval& pe) const;
    json::Value buildWarningJson(const EvalSnapshot& snap) const;
    json::Value buildExportJson() const;
    std::string exportJsonString() const;

    // 一次性裁线单：原生共边归并；撤回的片不参与领刀，但其邻片对应边保留。
    cut::CutTicket buildCutTicket(int threads) const;
    json::Value buildCutTicketJson(const cut::CutTicket& ticket) const;
    bool withdrawPiece(const std::string& id);
    bool restorePiece(const std::string& id);
    const std::vector<std::string>& withdrawnIds() const { return withdrawn_; }
    std::vector<Piece> activePieces() const;

    static std::string pairKey(const std::string& a, const std::string& b);
    static std::string resultIdFor(uint64_t evalId, const std::string& a, const std::string& b);

private:
    void rebuildGrid();
    PairEval evalOne(int i, int j, uint64_t evalId, const std::string& resultIdPrefix) const;
    void upsertSnapshot(EvalSnapshot snap);

    std::vector<Zone> zones_;
    std::vector<Piece> pieces_;
    std::vector<std::string> withdrawn_;
    SpatialGrid grid_;
    std::map<std::string, PairEval> latest_;
    uint64_t evalSeq_ = 0;
    EvalSnapshot lastSnap_;
};

} // namespace nest
