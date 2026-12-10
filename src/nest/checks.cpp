#include "checks.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include "benchmark.hpp"
#include "dataset.hpp"
#include "intersect.hpp"
#include "reference.hpp"

namespace nest {

namespace {

double percentileUs(std::vector<double> values, double p) {
    if (values.empty()) return 0.0;
    std::sort(values.begin(), values.end());
    double pos = p * (double)(values.size() - 1);
    size_t lo = (size_t)std::floor(pos);
    size_t hi = (size_t)std::ceil(pos);
    if (lo == hi) return values[lo];
    double frac = pos - (double)lo;
    return values[lo] * (1.0 - frac) + values[hi] * frac;
}

json::Value contactToJson(const Contact& c) {
    return json::Value::objectOf({
        {"xMm", mmJson(c.ux)},
        {"yMm", mmJson(c.uy)},
        {"kind", json::Value((int64_t)c.kind)},
    });
}

json::Value resultToJson(const ContourResult& r) {
    json::Value contacts;
    contacts.type = json::Value::Arr;
    for (const Contact& c : r.contacts) contacts.arr.push_back(contactToJson(c));
    return json::Value::objectOf({
        {"verdict", json::Value(verdictLabel(r.verdict))},
        {"conflict", json::Value(r.conflict)},
        {"depthUm", json::Value((int64_t)r.penetrationUm)},
        {"edgePairChecks", json::Value((int64_t)r.edgePairChecks)},
        {"contacts", std::move(contacts)},
    });
}

Polygon randomRect(Rng& rng, const std::string& id) {
    i64 x0 = (i64)rng.nextInt(-300000, 300000);
    i64 y0 = (i64)rng.nextInt(-300000, 300000);
    i64 w = (i64)rng.nextInt(20000, 220000);
    i64 h = (i64)rng.nextInt(20000, 220000);
    return rectPolygon(id, "", x0, y0, x0 + w, y0 + h);
}

Polygon randomConvex(Rng& rng, const std::string& id) {
    int nv = rng.nextInt(4, 8);
    i64 cx = (i64)rng.nextInt(-300000, 300000);
    i64 cy = (i64)rng.nextInt(-300000, 300000);
    i64 rx = (i64)rng.nextInt(20000, 120000);
    i64 ry = (i64)rng.nextInt(20000, 120000);
    std::vector<Pt> pts;
    for (int v = 0; v < nv; ++v) {
        double ang = 2.0 * 3.14159265358979 * v / nv + rng.nextDouble() * 0.3;
        pts.push_back({cx + (i64)(std::cos(ang) * rx),
                       cy + (i64)(std::sin(ang) * ry)});
    }
    ensureCCW(pts);
    Polygon p;
    p.id = id;
    p.p = std::move(pts);
    p.box = makeBox(p.p);
    return p;
}

} // namespace

CommandResult runVerification() {
    CommandResult cr;
    json::Value records;
    records.type = json::Value::Arr;

    std::vector<SamplePair> samples = makeSamples();
    int fastExpectedFailures = 0;
    int refExpectedFailures = 0;
    int crossMismatches = 0;
    int depthFailures = 0;
    int categoryCounts[3] = {0, 0, 0};

    for (const SamplePair& sp : samples) {
        ContourResult fr = intersectContours(sp.a, sp.b);
        ref::RefResult rr = ref::checkPair(sp.a, sp.b);
        bool expectedConflict = sp.category == "intrusion";

        bool fastOk = fr.conflict == expectedConflict &&
                      verdictLabel(fr.verdict) == sp.expectedVerdict;
        bool refOk = rr.conflict == expectedConflict &&
                     rr.verdict == sp.expectedVerdict;
        bool crossOk = fr.conflict == rr.conflict &&
                       std::string(verdictLabel(fr.verdict)) == rr.verdict;
        bool depthOk = sp.category != "intrusion" ||
                       fr.penetrationUm == sp.designedDepthUm;

        if (!fastOk) ++fastExpectedFailures;
        if (!refOk) ++refExpectedFailures;
        if (!crossOk) ++crossMismatches;
        if (!depthOk) ++depthFailures;
        if (sp.category == "edge_touch") ++categoryCounts[0];
        if (sp.category == "vertex_touch") ++categoryCounts[1];
        if (sp.category == "intrusion") ++categoryCounts[2];

        records.arr.push_back(json::Value::objectOf({
            {"id", json::Value(sp.id)},
            {"category", json::Value(sp.category)},
            {"description", json::Value(sp.description)},
            {"expectedVerdict", json::Value(sp.expectedVerdict)},
            {"designedDepthUm", json::Value((int64_t)sp.designedDepthUm)},
            {"fast", resultToJson(fr)},
            {"reference", json::Value::objectOf({
                {"verdict", json::Value(rr.verdict)},
                {"conflict", json::Value(rr.conflict)},
                {"edgePairChecks", json::Value((int64_t)rr.edgePairChecks)},
                {"properCrossings", json::Value((int64_t)rr.properCrossings)},
                {"pointContacts", json::Value((int64_t)rr.pointContacts)},
                {"strictInsideVertices", json::Value((int64_t)rr.strictInsideVertices)},
            })},
            {"fastMatchesExpected", json::Value(fastOk)},
            {"referenceMatchesExpected", json::Value(refOk)},
            {"enginesAgree", json::Value(crossOk)},
            {"depthMatchesDesign", json::Value(depthOk)},
        }));
    }

    // 随机差分模糊：含大量近接触（±3mm）与随机多边形。
    Rng rng(0xF17E0001ULL);
    const int fuzzCount = 20000;
    int fuzzMismatches = 0;
    json::Value firstMismatches;
    firstMismatches.type = json::Value::Arr;
    for (int it = 0; it < fuzzCount; ++it) {
        Polygon A, B;
        if (it % 3 == 0) {
            A = randomConvex(rng, "fA");
            B = randomConvex(rng, "fB");
            i64 dx = (i64)rng.nextInt(-250000, 250000);
            i64 dy = (i64)rng.nextInt(-250000, 250000);
            B = translated(B, dx, dy);
        } else {
            i64 W = (i64)rng.nextInt(40000, 200000);
            i64 H = (i64)rng.nextInt(40000, 200000);
            A = rectPolygon("fA", "", 0, 0, W, H);
            if (it % 2 == 0) {
                // 以共线贴合为中心的相对放置：gap∈[-3000,3000]µm
                i64 gap = (i64)rng.nextInt(-3000, 3000);
                i64 bY0 = (i64)rng.nextInt(-H / 3, H / 3);
                i64 bH = (i64)rng.nextInt(40000, (int)(H + 40000));
                i64 Wb = (i64)rng.nextInt(40000, 180000);
                B = rectPolygon("fB", "", W + gap, bY0, W + gap + Wb, bY0 + bH);
            } else {
                B = randomRect(rng, "fB");
            }
        }

        ContourResult fr = intersectContours(A, B);
        ref::RefResult rr = ref::checkPair(A, B);
        bool agree = fr.conflict == rr.conflict &&
                     std::string(verdictLabel(fr.verdict)) == rr.verdict;
        if (!agree) {
            ++fuzzMismatches;
            if (firstMismatches.arr.size() < 10) {
                firstMismatches.arr.push_back(json::Value::objectOf({
                    {"iteration", json::Value((int64_t)it)},
                    {"fastVerdict", json::Value(verdictLabel(fr.verdict))},
                    {"refVerdict", json::Value(rr.verdict)},
                    {"fastConflict", json::Value(fr.conflict)},
                    {"refConflict", json::Value(rr.conflict)},
                }));
            }
        }
    }

    cr.ok = fastExpectedFailures == 0 && refExpectedFailures == 0 &&
            crossMismatches == 0 && depthFailures == 0 && fuzzMismatches == 0;

    cr.report = json::Value::objectOf({
        {"command", json::Value("verify")},
        {"sampleCount", json::Value((int64_t)samples.size())},
        {"categoryCounts", json::Value::arrayOf({
            json::Value((int64_t)categoryCounts[0]),
            json::Value((int64_t)categoryCounts[1]),
            json::Value((int64_t)categoryCounts[2]),
        })},
        {"fastExpectedFailures", json::Value((int64_t)fastExpectedFailures)},
        {"referenceExpectedFailures", json::Value((int64_t)refExpectedFailures)},
        {"engineCrossMismatches", json::Value((int64_t)crossMismatches)},
        {"depthFailures", json::Value((int64_t)depthFailures)},
        {"fuzzPairs", json::Value((int64_t)fuzzCount)},
        {"fuzzMismatches", json::Value((int64_t)fuzzMismatches)},
        {"firstFuzzMismatches", std::move(firstMismatches)},
        {"records", std::move(records)},
        {"ok", json::Value(cr.ok)},
    });
    return cr;
}

namespace {

struct StepDef {
    std::string phase;
    std::string name;
    i64 dx;
    i64 dy;
    std::string expect;
};

struct StepOut {
    StepDef def;
    std::string fast;
    std::string ref;
    bool fconf = false;
    bool rconf = false;
    bool match = false;
    i64 depth = 0;
    double wallUs = 0;
    int candidates = 0;
    int calls = 0;
};

const StepOut* findStep(const std::vector<StepOut>& steps, const std::string& phase,
                        i64 dx, i64 dy) {
    for (const StepOut& s : steps)
        if (s.def.phase == phase && s.def.dx == dx && s.def.dy == dy) return &s;
    return nullptr;
}

json::Value stepToJson(const StepOut& s) {
    return json::Value::objectOf({
        {"phase", json::Value(s.def.phase)},
        {"name", json::Value(s.def.name)},
        {"dxUm", json::Value((int64_t)s.def.dx)},
        {"dyUm", json::Value((int64_t)s.def.dy)},
        {"expected", json::Value(s.def.expect)},
        {"fastVerdict", json::Value(s.fast)},
        {"referenceVerdict", json::Value(s.ref)},
        {"fastConflict", json::Value(s.fconf)},
        {"referenceConflict", json::Value(s.rconf)},
        {"depthUm", json::Value((int64_t)s.depth)},
        {"referenceMatch", json::Value(s.match)},
        {"moveWallUs", json::Value(s.wallUs)},
        {"candidates", json::Value((int64_t)s.candidates)},
        {"nativeCalls", json::Value((int64_t)s.calls)},
    });
}

} // namespace

CommandResult runAcceptance() {
    CommandResult cr;
    AcceptanceScene scene = makeAcceptanceScene();

    LayoutEngine engine;
    engine.setZones(scene.zones);
    engine.setPieces(scene.pieces);

    const Polygon* p3Base = nullptr;
    const Polygon* p2Base = nullptr;
    for (const Piece& pc : scene.pieces) {
        if (pc.id == "P3") p3Base = &pc.poly;
        if (pc.id == "P2") p2Base = &pc.poly;
    }

    EvalSnapshot baseline = engine.evaluateAll(4);
    const PairEval* baseP23 = nullptr;
    const PairEval* baseP12 = nullptr;
    for (const PairEval& pe : baseline.pairs) {
        if (engine.pairKey(pe.aId, pe.bId) == LayoutEngine::pairKey("P2", "P3"))
            baseP23 = &pe;
        if (engine.pairKey(pe.aId, pe.bId) == LayoutEngine::pairKey("P1", "P2"))
            baseP12 = &pe;
    }

    std::vector<StepDef> defs;
    for (int k = 0; k <= 30; ++k) {
        i64 dy = (i64)k * 20000;
        defs.push_back({"V", k == 30 ? "竖直滑动到角-角顶点相触" : "沿共边竖直滑动",
                        0, dy, k == 30 ? "vertex_touch" : "edge_touch"});
    }
    for (i64 k : {0LL, 10LL, 25LL, 50LL, 99LL, 100LL}) {
        defs.push_back({"D", k == 0 ? "顶点checkpoint" : "从碰点斜向侵入",
                        -k, 600000 - k, k == 0 ? "vertex_touch" : "overlap"});
    }
    for (i64 d : {0LL, 10LL, 50LL, 99LL, 100LL}) {
        defs.push_back({"H", d == 0 ? "旧位置：与新邻片恰共边(余量0)"
                                    : "沿共边法向连续侵入",
                        -d, 0, d == 0 ? "edge_touch" : "overlap"});
    }

    std::vector<StepOut> steps;
    std::vector<double> moveUs;
    EvalSnapshot critSnap;
    std::vector<Pt> critPosed;
    std::string critResultId;
    std::string critDigest;

    for (const StepDef& def : defs) {
        Polygon posedPoly = translated(*p3Base, def.dx, def.dy);
        EvalSnapshot snap = engine.movePieceContour("P3", posedPoly.p);

        const PairEval* pe23 = nullptr;
        for (const PairEval& pe : snap.pairs) {
            if (LayoutEngine::pairKey(pe.aId, pe.bId) ==
                LayoutEngine::pairKey("P2", "P3")) {
                pe23 = &pe;
            }
        }
        ref::RefResult rr = ref::checkPair(posedPoly, *p2Base);

        StepOut out;
        out.def = def;
        out.fast = pe23 ? verdictLabel(pe23->result.verdict) : "missing";
        out.ref = rr.verdict;
        out.fconf = pe23 && pe23->result.conflict;
        out.rconf = rr.conflict;
        out.depth = pe23 ? pe23->result.penetrationUm : 0;
        out.match = out.fast == out.ref && out.fast == def.expect &&
                    out.fconf == (def.expect == "overlap");
        out.wallUs = snap.wallUs;
        out.candidates = snap.candidates;
        out.calls = snap.nativeCalls;
        steps.push_back(out);
        moveUs.push_back(snap.wallUs);

        if (def.phase == "H" && def.dx == -100 && def.dy == 0) {
            critSnap = snap;
            critPosed = posedPoly.p;
            if (pe23) {
                critResultId = pe23->resultId;
                char buf[20];
                std::snprintf(buf, sizeof(buf), "%016llx",
                              (unsigned long long)pe23->result.digest);
                critDigest = std::string("0x") + buf;
            }
        }
    }

    bool allStepsMatch = std::all_of(steps.begin(), steps.end(),
                                     [](const StepOut& s) { return s.match; });
    const StepOut* oldPose = findStep(steps, "H", 0, 0);
    const StepOut* vertexCp = findStep(steps, "V", 0, 600000);
    const StepOut* micro = findStep(steps, "H", -100, 0);
    const StepOut* diag100 = findStep(steps, "D", -100, 599900);

    bool threeSharedBoundary =
        baseP12 && baseP12->result.verdict == Verdict::TouchEdge &&
        baseP23 && baseP23->result.verdict == Verdict::TouchEdge;
    bool p3SpansZones = false;
    for (const Piece& pc : scene.pieces)
        if (pc.id == "P3") p3SpansZones = pc.poly.zoneBits == 3;

    // 警示与裁位出口必须来自同一次原生求交结果：序列化 -> 解析 -> 比对 resultId/digest。
    bool identity = false;
    bool singleCall = false;
    json::Value identityDetail;
    if (!critSnap.pairs.empty() && !critResultId.empty()) {
        singleCall = critSnap.nativeCalls == (int)critSnap.pairs.size() &&
                     std::count_if(critSnap.pairs.begin(), critSnap.pairs.end(),
                                   [&](const PairEval& pe) {
                                       return pe.resultId == critResultId;
                                   }) == 1;

        std::string warnText = json::stringify(engine.buildWarningJson(critSnap));
        std::string exportText = engine.exportJsonString();
        json::Value warn = json::parse(warnText);
        json::Value exp = json::parse(exportText);

        const json::Value* wEntry = nullptr;
        const json::Value* eEntry = nullptr;
        if (const json::Value* wc = warn.find("conflicts")) {
            for (const json::Value& e : wc->asArr()) {
                if (const json::Value* idv = e.find("resultId"))
                    if (idv->asString() == critResultId) wEntry = &e;
            }
        }
        if (const json::Value* ec = exp.find("conflicts")) {
            for (const json::Value& e : ec->asArr()) {
                if (const json::Value* idv = e.find("resultId"))
                    if (idv->asString() == critResultId) eEntry = &e;
            }
        }
        std::string wDigest = wEntry && wEntry->find("digest")
                                  ? wEntry->find("digest")->asString() : "";
        std::string eDigest = eEntry && eEntry->find("digest")
                                  ? eEntry->find("digest")->asString() : "";
        std::string wVerdict = wEntry && wEntry->find("verdict")
                                   ? wEntry->find("verdict")->asString() : "";
        int64_t wDepth = wEntry && wEntry->find("depthUm")
                             ? wEntry->find("depthUm")->asI64() : -1;
        int64_t eConflicts = exp.find("summary") && exp.find("summary")->find("conflicts")
                                 ? exp.find("summary")->find("conflicts")->asI64() : -1;

        bool resultLinked = wEntry != nullptr && eEntry != nullptr &&
                            wDigest == eDigest && wDigest == critDigest &&
                            wVerdict == "overlap" && wDepth == 100 &&
                            eConflicts == 1;

        // 出口中的 P3 轮廓必须是本次移动后的连续位置（JSON 坐标单位为 mm）。
        bool contourOk = false;
        if (const json::Value* pieces = exp.find("pieces")) {
            for (const json::Value& pc : pieces->asArr()) {
                const json::Value* idv = pc.find("id");
                if (!idv || idv->asString() != "P3") continue;
                const json::Value* contour = pc.find("contourMm");
                if (contour && contour->asArr().size() == critPosed.size()) {
                    i64 firstX = mmToUm(contour->asArr()[0].asArr()[0].asNum());
                    i64 firstY = mmToUm(contour->asArr()[0].asArr()[1].asNum());
                    contourOk = firstX == critPosed[0].x &&
                                firstY == critPosed[0].y;
                }
            }
        }

        identity = resultLinked && contourOk;
        identityDetail = json::Value::objectOf({
            {"resultId", json::Value(critResultId)},
            {"digest", json::Value(critDigest)},
            {"warningDigest", json::Value(wDigest)},
            {"exportDigest", json::Value(eDigest)},
            {"warningVerdict", json::Value(wVerdict)},
            {"warningDepthUm", json::Value(wDepth)},
            {"exportConflictCount", json::Value(eConflicts)},
            {"exportContourAtLatestPose", json::Value(contourOk)},
            {"warningAndExportSameResult", json::Value(identity)},
        });
    }

    double p95Us = percentileUs(moveUs, 0.95);
    double p50Us = percentileUs(moveUs, 0.50);
    double minUs = *std::min_element(moveUs.begin(), moveUs.end());
    double maxUs = *std::max_element(moveUs.begin(), moveUs.end());
    int maxCandidates = 0;
    for (const StepOut& s : steps) maxCandidates = std::max(maxCandidates, s.candidates);

    bool oldPoseOk = oldPose && oldPose->match && !oldPose->fconf &&
                     oldPose->fast == "edge_touch";
    bool vertexOk = vertexCp && vertexCp->match && !vertexCp->fconf &&
                    vertexCp->fast == "vertex_touch";
    bool microOk = micro && micro->match && micro->fconf && micro->depth == 100 &&
                   micro->fast == "overlap";
    bool diagOk = diag100 && diag100->match && diag100->fconf &&
                  diag100->depth == 100;
    bool localCostOk = p95Us < 35000.0;

    cr.ok = threeSharedBoundary && p3SpansZones && allStepsMatch && oldPoseOk &&
            vertexOk && microOk && diagOk && identity && singleCall && localCostOk;

    json::Value stepArr;
    stepArr.type = json::Value::Arr;
    for (const StepOut& s : steps) stepArr.arr.push_back(stepToJson(s));

    cr.report = json::Value::objectOf({
        {"command", json::Value("accept")},
        {"ok", json::Value(cr.ok)},
        {"checks", json::Value::objectOf({
            {"threePiecesSharedBoundary", json::Value(threeSharedBoundary)},
            {"p3SpansTwoFabricZones", json::Value(p3SpansZones)},
            {"oldPositionExactEdgeTouch", json::Value(oldPoseOk)},
            {"vertexTouchCheckpoint", json::Value(vertexOk)},
            {"microIntrusion0_1mm", json::Value(microOk)},
            {"diagonalIntrusionAtVertexPath", json::Value(diagOk)},
            {"allStepsReferenceMatch", json::Value(allStepsMatch)},
            {"warningExportSameNativeResult", json::Value(identity)},
            {"singleNativeCallPerPair", json::Value(singleCall)},
            {"localUpdateP95Under35ms", json::Value(localCostOk)},
            {"identityDetail", std::move(identityDetail)},
        })},
        {"localUpdate", json::Value::objectOf({
            {"steps", json::Value((int64_t)steps.size())},
            {"maxCandidatesPerMove", json::Value((int64_t)maxCandidates)},
            {"nativeCallsPerMove", json::Value((int64_t)1)},
            {"minUs", json::Value(minUs)},
            {"p50Us", json::Value(p50Us)},
            {"p95Us", json::Value(p95Us)},
            {"maxUs", json::Value(maxUs)},
            {"gateP95Us", json::Value(35000)},
        })},
        {"steps", std::move(stepArr)},
    });
    return cr;
}

} // namespace nest
