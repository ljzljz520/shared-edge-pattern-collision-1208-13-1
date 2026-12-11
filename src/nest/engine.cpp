#include "engine.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <thread>
#include <utility>

namespace nest {

namespace {

void runParallel(size_t n, int threads, const std::function<void(size_t)>& fn) {
    if (n == 0) return;
    int t = threads > 0 ? threads : 1;
    if (t == 1 || n < 256) {
        for (size_t i = 0; i < n; ++i) fn(i);
        return;
    }
    t = std::min(t, (int)n);
    std::atomic<size_t> next{0};
    std::vector<std::thread> workers;
    workers.reserve((size_t)t);
    for (int w = 0; w < t; ++w) {
        workers.emplace_back([&]() {
            size_t i;
            while ((i = next.fetch_add(1, std::memory_order_relaxed)) < n) fn(i);
        });
    }
    for (std::thread& th : workers) th.join();
}

std::string hexDigest(uint64_t h) {
    char buf[20];
    std::snprintf(buf, sizeof(buf), "%016llx", (unsigned long long)h);
    return std::string("0x") + buf;
}

double nowUs() {
    return std::chrono::duration<double, std::micro>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

} // namespace

LayoutEngine::LayoutEngine() : grid_(500000) {}

std::string LayoutEngine::pairKey(const std::string& a, const std::string& b) {
    return a < b ? (a + "|" + b) : (b + "|" + a);
}

std::string LayoutEngine::resultIdFor(uint64_t evalId, const std::string& a,
                                      const std::string& b) {
    std::string key = pairKey(a, b);
    std::replace(key.begin(), key.end(), '|', '~');
    return "E" + std::to_string(evalId) + ":" + key;
}

const Piece* LayoutEngine::findPiece(const std::string& id) const {
    for (const Piece& pc : pieces_)
        if (pc.id == id) return &pc;
    return nullptr;
}

int LayoutEngine::indexOf(const std::string& id) const {
    for (size_t i = 0; i < pieces_.size(); ++i)
        if (pieces_[i].id == id) return (int)i;
    return -1;
}

void LayoutEngine::setZones(std::vector<Zone> zones) {
    zones_ = std::move(zones);
}

void LayoutEngine::setPieces(std::vector<Piece> pieces) {
    pieces_ = std::move(pieces);
    grid_.clear();
    for (int i = 0; i < (int)pieces_.size(); ++i)
        grid_.insert(i, pieces_[i].poly.box);
    latest_.clear();
    withdrawn_.clear();
    evalSeq_ = 0;
    lastSnap_ = EvalSnapshot{};
}

PairEval LayoutEngine::evalOne(int i, int j, uint64_t evalId,
                               const std::string& resultIdPrefix) const {
    const Piece& pi = pieces_[i];
    const Piece& pj = pieces_[j];
    PairEval pe;
    pe.aId = pi.id;
    pe.bId = pj.id;
    pe.result = intersectContours(pi.poly, pj.poly);
    if (!resultIdPrefix.empty()) {
        pe.resultId = resultIdPrefix + pairKey(pi.id, pj.id);
    } else {
        pe.resultId = resultIdFor(evalId, pi.id, pj.id);
    }
    return pe;
}

EvalSnapshot LayoutEngine::movePieceContour(const std::string& id,
                                            std::vector<Pt> posed) {
    int idx = indexOf(id);
    EvalSnapshot snap;
    snap.evalId = ++evalSeq_;
    snap.movedId = id;
    if (idx < 0 || posed.size() < 3) {
        snap.wallUs = 0;
        lastSnap_ = snap;
        return snap;
    }

    ensureCCW(posed);
    Piece& pc = pieces_[idx];
    pc.poly.p = std::move(posed);
    pc.poly.box = makeBox(pc.poly.p);

    double t0 = nowUs();
    grid_.update(idx, pc.poly.box);
    std::vector<int> neighbors = grid_.query(pc.poly.box);
    for (int j : neighbors) {
        if (j == idx) continue;
        int lo = std::min(idx, j);
        int hi = std::max(idx, j);
        snap.pairs.push_back(evalOne(lo, hi, snap.evalId, ""));
    }
    double t1 = nowUs();

    snap.candidates = (int)snap.pairs.size();
    snap.nativeCalls = (int)snap.pairs.size();
    snap.wallUs = t1 - t0;
    upsertSnapshot(snap);
    return snap;
}

EvalSnapshot LayoutEngine::evaluateAll(int threads) {
    EvalSnapshot snap;
    snap.evalId = ++evalSeq_;
    size_t n = pieces_.size();
    std::vector<std::pair<int, int>> all;
    all.reserve(n * (n - 1) / 2);
    for (int i = 0; i < (int)n; ++i)
        for (int j = i + 1; j < (int)n; ++j) all.emplace_back(i, j);

    double t0 = nowUs();
    snap.pairs = evaluatePairs(all, threads);
    double t1 = nowUs();
    for (PairEval& pe : snap.pairs)
        pe.resultId = resultIdFor(snap.evalId, pe.aId, pe.bId);

    snap.candidates = (int)snap.pairs.size();
    snap.nativeCalls = (int)snap.pairs.size();
    snap.wallUs = t1 - t0;
    upsertSnapshot(snap);
    return snap;
}

std::vector<PairEval> LayoutEngine::evaluatePairs(
    const std::vector<std::pair<int, int>>& pairs, int threads) const {
    std::vector<PairEval> out(pairs.size());
    runParallel(pairs.size(), threads, [&](size_t k) {
        int i = pairs[k].first;
        int j = pairs[k].second;
        PairEval pe = evalOne(i, j, 0, "P" + std::to_string(i) + "~" +
                                            std::to_string(j) + ":");
        out[k] = std::move(pe);
    });
    return out;
}

void LayoutEngine::upsertSnapshot(EvalSnapshot snap) {
    for (const PairEval& pe : snap.pairs)
        latest_[pairKey(pe.aId, pe.bId)] = pe;
    lastSnap_ = std::move(snap);
}

json::Value LayoutEngine::buildPairJson(const PairEval& pe) const {
    const ContourResult& r = pe.result;
    json::Value contacts;
    contacts.type = json::Value::Arr;
    for (const Contact& c : r.contacts) {
        contacts.arr.push_back(json::Value::objectOf({
            {"xMm", mmJson(c.ux)},
            {"yMm", mmJson(c.uy)},
            {"kind", json::Value((int64_t)c.kind)},
        }));
    }
    return json::Value::objectOf({
        {"resultId", json::Value(pe.resultId)},
        {"a", json::Value(pe.aId)},
        {"b", json::Value(pe.bId)},
        {"verdict", json::Value(verdictLabel(r.verdict))},
        {"verdictCode", json::Value((int64_t)static_cast<int>(r.verdict))},
        {"conflict", json::Value(r.conflict)},
        {"depthUm", json::Value((int64_t)r.penetrationUm)},
        {"digest", json::Value(hexDigest(r.digest))},
        {"edgePairChecks", json::Value((int64_t)r.edgePairChecks)},
        {"contacts", std::move(contacts)},
    });
}

json::Value LayoutEngine::buildWarningJson(const EvalSnapshot& snap) const {
    json::Value pairsArr;
    pairsArr.type = json::Value::Arr;
    json::Value conflictsArr;
    conflictsArr.type = json::Value::Arr;
    json::Value contactsArr;
    contactsArr.type = json::Value::Arr;
    for (const PairEval& pe : snap.pairs) {
        json::Value pj = buildPairJson(pe);
        pairsArr.arr.push_back(pj);
        if (pe.result.conflict) {
            conflictsArr.arr.push_back(buildPairJson(pe));
        } else if (!pe.result.contacts.empty()) {
            contactsArr.arr.push_back(buildPairJson(pe));
        }
    }
    return json::Value::objectOf({
        {"type", json::Value("drag-warning")},
        {"evalId", json::Value((int64_t)snap.evalId)},
        {"movedId", json::Value(snap.movedId)},
        {"local", json::Value::objectOf({
            {"candidates", json::Value((int64_t)snap.candidates)},
            {"nativeCalls", json::Value((int64_t)snap.nativeCalls)},
            {"wallUs", json::Value(snap.wallUs)},
        })},
        {"pairs", std::move(pairsArr)},
        {"conflicts", std::move(conflictsArr)},
        {"contacts", std::move(contactsArr)},
    });
}

json::Value LayoutEngine::buildExportJson() const {
    json::Value zonesArr;
    zonesArr.type = json::Value::Arr;
    for (const Zone& z : zones_) {
        zonesArr.arr.push_back(json::Value::objectOf({
            {"id", json::Value(z.id)},
            {"name", json::Value(z.name)},
            {"x0Mm", mmJson(z.box.x0)},
            {"y0Mm", mmJson(z.box.y0)},
            {"x1Mm", mmJson(z.box.x1)},
            {"y1Mm", mmJson(z.box.y1)},
        }));
    }

    json::Value piecesArr;
    piecesArr.type = json::Value::Arr;
    for (const Piece& pc : pieces_) {
        json::Value contour;
        contour.type = json::Value::Arr;
        for (const Pt& q : pc.poly.p) {
            contour.arr.push_back(json::Value::arrayOf(
                {mmJson(q.x), mmJson(q.y)}));
        }
        std::vector<std::string> zoneIds;
        if (pc.poly.zoneBits & 1) zoneIds.push_back("ZONE_A");
        if (pc.poly.zoneBits & 2) zoneIds.push_back("ZONE_B");
        json::Value zids;
        zids.type = json::Value::Arr;
        for (const std::string& z : zoneIds) zids.arr.push_back(json::Value(z));
        piecesArr.arr.push_back(json::Value::objectOf({
            {"id", json::Value(pc.id)},
            {"name", json::Value(pc.name)},
            {"zoneBits", json::Value((int64_t)pc.poly.zoneBits)},
            {"zones", std::move(zids)},
            {"contourMm", std::move(contour)},
        }));
    }

    json::Value resultsArr;
    resultsArr.type = json::Value::Arr;
    json::Value conflictArr;
    conflictArr.type = json::Value::Arr;
    int conflictCount = 0;
    for (const auto& [key, pe] : latest_) {
        resultsArr.arr.push_back(buildPairJson(pe));
        if (pe.result.conflict) {
            conflictArr.arr.push_back(buildPairJson(pe));
            ++conflictCount;
        }
    }

    return json::Value::objectOf({
        {"format", json::Value("nest-cut-plan/v1")},
        {"units", json::Value("mm")},
        {"core", json::Value("nest.native.intersectContours")},
        {"evalId", json::Value((int64_t)evalSeq_)},
        {"zones", std::move(zonesArr)},
        {"pieces", std::move(piecesArr)},
        {"results", std::move(resultsArr)},
        {"conflicts", std::move(conflictArr)},
        {"summary", json::Value::objectOf({
            {"pieces", json::Value((int64_t)pieces_.size())},
            {"pairResults", json::Value((int64_t)latest_.size())},
            {"conflicts", json::Value((int64_t)conflictCount)},
        })},
    });
}

std::string LayoutEngine::exportJsonString() const {
    return json::stringify(buildExportJson(), true);
}

std::vector<Piece> LayoutEngine::activePieces() const {
    if (withdrawn_.empty()) return pieces_;
    std::vector<Piece> active;
    active.reserve(pieces_.size() - withdrawn_.size());
    for (const Piece& pc : pieces_) {
        if (std::find(withdrawn_.begin(), withdrawn_.end(), pc.id) == withdrawn_.end())
            active.push_back(pc);
    }
    return active;
}

bool LayoutEngine::withdrawPiece(const std::string& id) {
    if (findPiece(id) == nullptr) return false;
    if (std::find(withdrawn_.begin(), withdrawn_.end(), id) != withdrawn_.end())
        return false;
    withdrawn_.push_back(id);
    return true;
}

bool LayoutEngine::restorePiece(const std::string& id) {
    auto it = std::find(withdrawn_.begin(), withdrawn_.end(), id);
    if (it == withdrawn_.end()) return false;
    withdrawn_.erase(it);
    return true;
}

cut::CutTicket LayoutEngine::buildCutTicket(int threads) const {
    std::vector<Piece> active = activePieces();
    std::vector<Polygon> polys;
    polys.reserve(active.size());
    for (const Piece& pc : active) polys.push_back(pc.poly);
    cut::CutTicket ticket = cut::buildCutPlanNative(polys, threads);
    ticket.withdrawnIds = withdrawn_;
    return ticket;
}

json::Value LayoutEngine::buildCutTicketJson(const cut::CutTicket& ticket) const {
    std::vector<Piece> active = activePieces();
    json::Value segArr;
    segArr.type = json::Value::Arr;
    for (const cut::CutSegment& s : ticket.segments) {
        json::Value owners;
        owners.type = json::Value::Arr;
        json::Value ownerEdges;
        ownerEdges.type = json::Value::Arr;
        json::Value ownerNames;
        ownerNames.type = json::Value::Arr;
        for (size_t k = 0; k < s.owners.size(); ++k) {
            int pi = s.owners[k];
            const std::string& pid =
                (pi >= 0 && pi < (int)active.size()) ? active[pi].id : std::string("?");
            owners.arr.push_back(json::Value(pid));
            ownerEdges.arr.push_back(json::Value((int64_t)s.ownerEdges[k]));
            ownerNames.arr.push_back(
                json::Value((pi >= 0 && pi < (int)active.size()) ? active[pi].name : ""));
        }
        segArr.arr.push_back(json::Value::objectOf({
            {"cutId", json::Value((int64_t)s.id)},
            {"fromMm", json::Value::arrayOf({mmJson(s.a.x), mmJson(s.a.y)})},
            {"toMm", json::Value::arrayOf({mmJson(s.b.x), mmJson(s.b.y)})},
            {"lengthMm", mmJson(s.lengthUm)},
            {"shared", json::Value(s.shared)},
            {"pieces", std::move(owners)},
            {"pieceNames", std::move(ownerNames)},
            {"sourceEdges", std::move(ownerEdges)},
        }));
    }

    json::Value withdrawn;
    withdrawn.type = json::Value::Arr;
    for (const std::string& id : ticket.withdrawnIds)
        withdrawn.arr.push_back(json::Value(id));

    return json::Value::objectOf({
        {"format", json::Value("nest-cut-ticket/v1")},
        {"units", json::Value("mm")},
        {"core", json::Value("nest.cut.nativeEdgeMerge")},
        {"evalId", json::Value((int64_t)evalSeq_)},
        {"activePieces", json::Value((int64_t)active.size())},
        {"withdrawn", std::move(withdrawn)},
        {"cuts", std::move(segArr)},
        {"summary", json::Value::objectOf({
            {"cutCount", json::Value((int64_t)ticket.segments.size())},
            {"sharedCuts", json::Value((int64_t)ticket.sharedCount)},
            {"edgesCovered", json::Value((int64_t)ticket.edgeCoverCount)},
            {"totalKnifeLengthMm", mmJson(ticket.totalLengthUm)},
        })},
    });
}

} // namespace nest
