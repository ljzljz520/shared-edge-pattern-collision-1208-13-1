#include <cmath>
#include <fstream>
#include <iostream>
#include <mutex>
#include <string>
#include <vector>

#include "benchmark.hpp"
#include "checks.hpp"
#include "cutchecks.hpp"
#include "dataset.hpp"
#include "http.hpp"
#include "json.hpp"

using namespace nest;

namespace {

std::string flagStr(const std::vector<std::string>& args, const std::string& name,
                    const std::string& def) {
    for (size_t i = 0; i + 1 < args.size(); ++i)
        if (args[i] == name) return args[i + 1];
    return def;
}

int flagInt(const std::vector<std::string>& args, const std::string& name, int def) {
    std::string v = flagStr(args, name, "");
    if (v.empty()) return def;
    try { return std::stoi(v); } catch (...) { return def; }
}

size_t flagSize(const std::vector<std::string>& args, const std::string& name, size_t def) {
    std::string v = flagStr(args, name, "");
    if (v.empty()) return def;
    try { return (size_t)std::stoull(v); } catch (...) { return def; }
}

void writeReport(const std::string& path, const json::Value& report) {
    if (path.empty()) return;
    std::ofstream out(path);
    if (!out) {
        std::cerr << "cannot write report: " << path << "\n";
        return;
    }
    out << json::stringify(report, true) << "\n";
    std::cout << "report written: " << path << "\n";
}

json::Value polygonPointsJson(const Polygon& p) {
    json::Value arr;
    arr.type = json::Value::Arr;
    for (const Pt& q : p.p)
        arr.arr.push_back(json::Value::arrayOf({mmJson(q.x), mmJson(q.y)}));
    return arr;
}

json::Value samplesJson() {
    json::Value arr;
    arr.type = json::Value::Arr;
    for (const SamplePair& sp : makeSamples()) {
        arr.arr.push_back(json::Value::objectOf({
            {"id", json::Value(sp.id)},
            {"category", json::Value(sp.category)},
            {"index", json::Value((int64_t)sp.index)},
            {"description", json::Value(sp.description)},
            {"expectedVerdict", json::Value(sp.expectedVerdict)},
            {"designedDepthUm", json::Value((int64_t)sp.designedDepthUm)},
            {"a", json::Value::objectOf({
                {"id", json::Value(sp.a.id)},
                {"pointsMm", polygonPointsJson(sp.a)},
            })},
            {"b", json::Value::objectOf({
                {"id", json::Value(sp.b.id)},
                {"pointsMm", polygonPointsJson(sp.b)},
            })},
        }));
    }
    return json::Value::objectOf({{"samples", std::move(arr)}});
}

int cmdVerify(const std::vector<std::string>& args) {
    CommandResult cr = runVerification();
    const json::Value& r = cr.report;
    std::cout << "== 样片对账（60 对标定 + 20000 随机差分）==\n";
    std::cout << "样片总数: " << r.find("sampleCount")->asI64() << "\n";
    const json::Value* cc = r.find("categoryCounts");
    std::cout << "分类计数 edge/vertex/intrusion: "
              << cc->asArr()[0].asI64() << "/" << cc->asArr()[1].asI64()
              << "/" << cc->asArr()[2].asI64() << "\n";
    std::cout << "快路不符合预期: " << r.find("fastExpectedFailures")->asI64() << "\n";
    std::cout << "参考版不符合预期: " << r.find("referenceExpectedFailures")->asI64() << "\n";
    std::cout << "双引擎判定不一致: " << r.find("engineCrossMismatches")->asI64() << "\n";
    std::cout << "0.1mm 深度不符: " << r.find("depthFailures")->asI64() << "\n";
    std::cout << "随机模糊 " << r.find("fuzzPairs")->asI64()
              << " 对，不一致: " << r.find("fuzzMismatches")->asI64() << "\n";
    std::cout << "结果: " << (cr.ok ? "PASS" : "FAIL") << "\n";
    writeReport(flagStr(args, "--report", ""), r);
    return cr.ok ? 0 : 1;
}

int cmdAccept(const std::vector<std::string>& args) {
    CommandResult cr = runAcceptance();
    const json::Value& r = cr.report;
    std::cout << "== 三片跨布区移动验收 ==\n";
    const json::Value* checks = r.find("checks");
    for (const auto& kv : checks->obj) {
        if (kv.second.type == json::Value::Bool)
            std::cout << "  [" << (kv.second.b ? "PASS" : "FAIL") << "] "
                      << kv.first << "\n";
    }
    const json::Value* lu = r.find("localUpdate");
    std::cout << "局部更新 " << lu->find("steps")->asI64() << " 步；"
              << "每步候选=" << lu->find("maxCandidatesPerMove")->asI64()
              << "，原生调用=" << lu->find("nativeCallsPerMove")->asI64() << "\n";
    std::cout << "移动求交耗时 µs: p50=" << lu->find("p50Us")->asNum()
              << " p95=" << lu->find("p95Us")->asNum()
              << " max=" << lu->find("maxUs")->asNum()
              << "（门槛 35000µs）\n";
    std::cout << "结果: " << (cr.ok ? "PASS" : "FAIL") << "\n";
    writeReport(flagStr(args, "--report", ""), r);
    return cr.ok ? 0 : 1;
}

int cmdBench(const std::vector<std::string>& args) {
    size_t pairs = flagSize(args, "--pairs", 800000);
    int threads = flagInt(args, "--threads", 4);
    int reps = flagInt(args, "--reps", 3);
    BenchReport rep = runBenchmark(pairs, threads, reps);
    json::Value j = rep.toJson();

    std::cout << "== 80 万对候选裁片基准（" << threads << " 线程）==\n";
    std::cout << "候选对数: " << rep.candidatePairs
              << "，片池: " << rep.piecePool << "，生成耗时 ms: " << rep.genMs << "\n";
    std::cout << "生产快路 pipeline ms（各次）:";
    for (double x : rep.fastPipelineMs) std::cout << " " << x;
    std::cout << "\n其中纯求交 judge ms（各次）:";
    for (double x : rep.fastJudgeMs) std::cout << " " << x;
    std::cout << "\n参考逐边版 ms（各次）:";
    for (double x : rep.refPipelineMs) std::cout << " " << x;
    std::cout << "\n快路 best/median ms: " << rep.fastBestMs << " / " << rep.fastMedianMs
              << "（门槛 900）\n";
    std::cout << "参考 best/median ms: " << rep.refBestMs << " / " << rep.refMedianMs << "\n";
    std::cout << "耗时比 fast/ref best/median: " << rep.ratioBest << " / " << rep.ratioMedian
              << "（门槛 <=0.25）\n";
    std::cout << "冲突对: 快路=" << rep.fastConflictKeys.size()
              << " 参考=" << rep.refConflictKeys.size()
              << " 集合一致=" << (rep.setsEqual ? "yes" : "no") << "\n";
    std::cout << "全量逐判定对账 " << rep.reconcileMs << "ms，verdict 不一致: "
              << rep.reconcileVerdictMismatches << "\n";
    std::cout << "门槛900ms: " << (rep.gate900ms ? "PASS" : "FAIL")
              << "；四分之一: " << (rep.gateQuarter ? "PASS" : "FAIL")
              << "；总判定: " << (rep.ok ? "PASS" : "FAIL") << "\n";
    writeReport(flagStr(args, "--report", ""), j);
    return rep.ok ? 0 : 1;
}

int cmdCutPlan(const std::vector<std::string>& args) {
    CommandResult cr = runCutPlanChecks();
    const json::Value& r = cr.report;
    std::cout << "== 一次性裁线单四闸门 ==\n";
    const json::Value* gates = r.find("gates");
    for (const auto& kv : gates->obj)
        if (kv.second.type == json::Value::Bool)
            std::cout << "  [" << (kv.second.b ? "PASS" : "FAIL") << "] " << kv.first << "\n";
    const json::Value* g2 = r.find("g2NumberedPatterns");
    std::cout << "40 份编号纸样：逐段/总长最大偏差 "
              << g2->find("maxSegmentDevMm")->asNum() << " / "
              << g2->find("totalDevMm")->asNum() << " mm（门槛 0.2mm）\n";
    const json::Value* g4 = r.find("g4Perf");
    std::cout << "双核 2000 片：原生 " << g4->find("nativeMs")->asNum()
              << "ms vs 两两 " << g4->find("pairwiseMs")->asNum()
              << "ms，提速 " << g4->find("speedup")->asNum() << " 倍"
              << "（门槛 <1200ms、≥5 倍）\n";
    std::cout << "结果: " << (cr.ok ? "PASS" : "FAIL") << "\n";
    writeReport(flagStr(args, "--report", ""), r);
    return cr.ok ? 0 : 1;
}

int cmdServe(const std::vector<std::string>& args) {
    uint16_t port = (uint16_t)flagInt(args, "--port", 8080);
    std::string webRoot = flagStr(args, "--web", "web");

    AcceptanceScene scene = makeAcceptanceScene();
    LayoutEngine engine;
    engine.setZones(scene.zones);
    engine.setPieces(scene.pieces);
    engine.evaluateAll(4); // 建立基线结果，导出即带同一套 resultId/digest

    std::mutex mtx;
    http::Server server(
        [&](const http::Request& req) -> http::Response {
            if (req.path.rfind("/api/", 0) == 0) {
                if (req.path == "/api/health" && req.method == "GET") {
                    return http::Response::json(200,
                        json::stringify(json::Value::objectOf({
                            {"ok", json::Value(true)},
                            {"core", json::Value("nest.native.intersectContours")},
                            {"threads", json::Value((int64_t)4)},
                        })));
                }
                if (req.path == "/api/scene/accept" && req.method == "GET") {
                    std::lock_guard<std::mutex> lock(mtx);
                    return http::Response::json(200, engine.exportJsonString());
                }
                if (req.path == "/api/samples" && req.method == "GET") {
                    return http::Response::json(200, json::stringify(samplesJson()));
                }
                if (req.path == "/api/verify" &&
                    (req.method == "GET" || req.method == "POST")) {
                    CommandResult cr = runVerification();
                    return http::Response::json(cr.ok ? 200 : 422,
                                                json::stringify(cr.report));
                }
                if (req.path == "/api/bench" && req.method == "POST") {
                    size_t pairs = 800000;
                    int threads = 4, reps = 3;
                    if (!req.body.empty()) {
                        try {
                            json::Value body = json::parse(req.body);
                            if (const json::Value* v = body.find("pairs"))
                                pairs = (size_t)v->asI64(pairs);
                            if (const json::Value* v = body.find("threads"))
                                threads = (int)v->asI64(threads);
                            if (const json::Value* v = body.find("reps"))
                                reps = (int)v->asI64(reps);
                        } catch (...) {
                            return http::Response::json(400,
                                "{\"error\":\"bad json body\"}");
                        }
                    }
                    BenchReport rep = runBenchmark(pairs, threads, reps);
                    return http::Response::json(rep.ok ? 200 : 422,
                                                json::stringify(rep.toJson()));
                }
                if (req.path == "/api/move" && req.method == "POST") {
                    json::Value body;
                    try {
                        body = json::parse(req.body);
                    } catch (const std::exception& e) {
                        return http::Response::json(400,
                            std::string("{\"error\":\"bad json: ") + e.what() + "\"}");
                    }
                    const json::Value* idv = body.find("id");
                    const json::Value* ptsv = body.find("pointsMm");
                    if (!idv || !ptsv || ptsv->type != json::Value::Arr ||
                        ptsv->asArr().size() < 3)
                        return http::Response::json(400,
                            "{\"error\":\"expected {id,pointsMm:[[x,y],...]}\"}");
                    std::string id = idv->asString();
                    std::vector<Pt> pts;
                    pts.reserve(ptsv->arr.size());
                    for (const json::Value& xy : ptsv->asArr()) {
                        if (xy.asArr().size() < 2)
                            return http::Response::json(400,
                                "{\"error\":\"point must be [xMm,yMm]\"}");
                        pts.push_back({mmToUm(xy.asArr()[0].asNum()),
                                       mmToUm(xy.asArr()[1].asNum())});
                    }
                    std::lock_guard<std::mutex> lock(mtx);
                    EvalSnapshot snap = engine.movePieceContour(id, std::move(pts));
                    json::Value resp = json::Value::objectOf({
                        {"ok", json::Value(true)},
                        {"warning", engine.buildWarningJson(snap)},
                        {"export", engine.buildExportJson()},
                    });
                    return http::Response::json(200, json::stringify(resp));
                }
                if (req.path == "/api/evaluate-all" && req.method == "POST") {
                    std::lock_guard<std::mutex> lock(mtx);
                    EvalSnapshot snap = engine.evaluateAll(4);
                    json::Value resp = json::Value::objectOf({
                        {"ok", json::Value(true)},
                        {"warning", engine.buildWarningJson(snap)},
                        {"export", engine.buildExportJson()},
                    });
                    return http::Response::json(200, json::stringify(resp));
                }
                if (req.path == "/api/export/last" && req.method == "GET") {
                    std::lock_guard<std::mutex> lock(mtx);
                    return http::Response::json(200, engine.exportJsonString());
                }
                if (req.path == "/api/cut-ticket" && req.method == "GET") {
                    std::lock_guard<std::mutex> lock(mtx);
                    cut::CutTicket ticket = engine.buildCutTicket(4);
                    return http::Response::json(
                        200, json::stringify(engine.buildCutTicketJson(ticket)));
                }
                if (req.path == "/api/cut-ticket" && req.method == "POST") {
                    std::string action = "build";
                    std::string id;
                    if (!req.body.empty()) {
                        try {
                            json::Value body = json::parse(req.body);
                            if (const json::Value* v = body.find("action"))
                                action = v->asString("build");
                            if (const json::Value* v = body.find("id"))
                                id = v->asString();
                        } catch (...) {
                            return http::Response::json(400,
                                "{\"error\":\"bad json body\"}");
                        }
                    }
                    std::lock_guard<std::mutex> lock(mtx);
                    bool changed = true;
                    if (action == "withdraw" && !id.empty()) {
                        changed = engine.withdrawPiece(id);
                    } else if (action == "restore" && !id.empty()) {
                        changed = engine.restorePiece(id);
                    } else if (action == "restore-all") {
                        for (const std::string& wid : engine.withdrawnIds())
                            engine.restorePiece(wid);
                    }
                    cut::CutTicket ticket = engine.buildCutTicket(4);
                    json::Value resp = json::Value::objectOf({
                        {"ok", json::Value(changed)},
                        {"action", json::Value(action)},
                        {"withdrawn", [&] {
                            json::Value arr;
                            arr.type = json::Value::Arr;
                            for (const std::string& wid : engine.withdrawnIds())
                                arr.arr.push_back(json::Value(wid));
                            return arr;
                        }()},
                        {"ticket", engine.buildCutTicketJson(ticket)},
                    });
                    return http::Response::json(changed ? 200 : 409,
                                                json::stringify(resp));
                }
                return http::Response::json(404, "{\"error\":\"unknown api route\"}");
            }
            return http::serveStaticFile(webRoot, req.path);
        },
        webRoot);

    if (!server.start(port)) return 1;
    server.serve();
    return 0;
}

void printUsage() {
    std::cout
        << "nestctl — 二维排样台面原生轮廓求交引擎\n"
        << "用法:\n"
        << "  nestctl verify  [--report reports/verify.json]\n"
        << "  nestctl accept  [--report reports/accept.json]\n"
        << "  nestctl bench   [--pairs 800000] [--threads 4] [--reps 3]\n"
        << "                  [--report reports/bench.json]\n"
        << "  nestctl cutplan [--report reports/cutplan.json]\n"
        << "  nestctl serve   [--port 8080] [--web web]\n";
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        printUsage();
        return 2;
    }
    std::string cmd = argv[1];
    std::vector<std::string> args(argv + 2, argv + argc);
    try {
        if (cmd == "verify") return cmdVerify(args);
        if (cmd == "accept") return cmdAccept(args);
        if (cmd == "bench") return cmdBench(args);
        if (cmd == "cutplan") return cmdCutPlan(args);
        if (cmd == "serve") return cmdServe(args);
        printUsage();
        return 2;
    } catch (const std::exception& e) {
        std::cerr << "fatal: " << e.what() << "\n";
        return 1;
    }
}
