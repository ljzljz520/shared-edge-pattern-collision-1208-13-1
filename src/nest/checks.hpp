#pragma once

#include "json.hpp"

namespace nest {

struct CommandResult {
    bool ok = false;
    json::Value report;
};

// 60 对标定样片 + 随机差分模糊：生产核心 vs 逐边参考版。
CommandResult runVerification();

// 三片共享边界、P3 跨两块布区的连续移动验收：
// 旧位贴边 -> 顶点相触 checkpoint -> 0.1mm 侵入；每步过逐边参照，
// 并校验警示与裁位出口引用同一次原生求交结果。
CommandResult runAcceptance();

} // namespace nest
