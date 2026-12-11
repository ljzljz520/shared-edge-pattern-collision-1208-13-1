#pragma once

#include "checks.hpp"
#include "json.hpp"

namespace nest {

// 裁线单四闸门：
//  1) 短共边 + 仅端点相接混合批：原生共边归并 vs 逐边两两有向边集反核
//  2) 40 份每条边带编号的纸样：逐段与总长偏差 < 0.2mm
//  3) 撤回场景：退回中间片后邻片对应边保留、共边计数下降
//  4) 双核 2000 片整张领线图：< 1.2s，且原生归并快于两两核对 5 倍以上
CommandResult runCutPlanChecks();

} // namespace nest
