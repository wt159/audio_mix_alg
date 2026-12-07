/*
 * comp_variants.h — 软拐点压缩器三变体（双释放 / RMS 侧链 / 反馈拓扑）
 *
 * 三条链路均复用 [8] softknee（src/comp_soft.{c,h}）的软拐点增益计算机
 * （Giannoulis §2.2 Eq(4)）与 comp_soft_cfg_t 参数骨架（T/R/W/atk/rel/
 * pregain/fs + 统计字段），单变量原则：只换检测器或拓扑，增益计算机不动。
 * 条款定死、无参数自由度的值（τA=500 ms、M=10 ms、attack=0）在实现内
 * 硬编码并注明条款出处（同 μ=255/A=87.6 的入册惯例）。
 *
 * 配置与统计字段与 comp_soft_cfg_t 同构（见 comp_soft.h）；节目统计须在
 * 双音测试前由 main() 存走（双音复用会覆盖）。
 * 签名契约见 mix_api.h；五条变体均为旧单声道链路（恒 nin=2 / nch_out=1）。
 */
#ifndef COMP_VARIANTS_H
#define COMP_VARIANTS_H

#include <stdint.h>
#include "comp_soft.h"

/*
 * [13] 双释放压缩器（dual-release，SSL 式程序依赖释放）：
 * Giannoulis §2.3.3 Eq(14) decoupled 检测器两级串联——
 *   前级快释放：y1[n] = max(xL[n], αR·y1[n−1])
 *   后级慢平均：yL[n] = αA·yL[n−1] + (1−αA)·y1[n]
 * 条款默认：τR = 100 ms（快释放 = [8] release，走 cfg->rel_ms）、
 * τA = 500 ms（慢平均，条款定值硬编码）；有效持续释放 ≈ τR + τA = 600 ms
 * （原文 §2.3.3）。增益计算机、T/R/W 沿 [8]；attack 10 ms 为 cfg 骨架
 * 保留值（decoupled 拓扑无独立起控系数，前级 max 即时跟踪，见 .c 注）。
 */
long mix_comp_dual_release(const int16_t *const *in, int nin,
                           float *const *outv, int nch, int n, void *ctx);

/*
 * [14] RMS 侧链压缩器：检测器换 Giannoulis §2.3.1 Eq(9)——
 *   yL[n] = sqrt( (1/M)·Σ xL²[n−m] )   （M 点滑动平方平均递推 + 开方）
 * M = 10 ms @ fs（条款定值，按 fs 换算；与仓库 resid_shape 的 10 ms 慢变
 * 窗同宽）；增益计算机/软拐点/起释沿 [8]（attack 10 ms、release 100 ms）。
 * RMS 对正弦比峰值低 ~3 dB，压缩量预期略少，此即对照维度。
 */
long mix_comp_rms_detect(const int16_t *const *in, int nin,
                         float *const *outv, int nch, int n, void *ctx);

/*
 * [15] 反馈型压缩器：拓扑换 Giannoulis §3 Eq(18)——
 *   cdB[n] = (1−R)·(yG[n−1] − T)     （检测器看输出侧，反馈语义）
 * hard knee（cfg 传 W=0；原文形式优先于单变量纯度，对照含「拓扑+拐点」
 * 两维）、attack = 0（原文无起释时间，拓扑固有）、release 100 ms、
 * T = −18 dBFS、R = 4:1 沿基座。增益只衰减（cdB ≤ 0 含起始样本）；
 * 反馈过冲为收录语义的一部分，样本峰与钳位数不设硬门槛（ADR-0005）。
 */
long mix_comp_feedback(const int16_t *const *in, int nin,
                       float *const *outv, int nch, int n, void *ctx);

/*
 * [16] 侧链 ducking 压缩器：检测源由 a+b 换成 b（Giannoulis §3.1.1 侧链表述）。
 *   单变量差异：增益计算机/软拐点/起释/T·R·W 全部沿 [8]，只换检测源——
 *   检测器看 `b`，增益乘在 `a` 上，`b` 原样混入：out = a·g(b) + b。
 *   需求[8] 连人声一起压，本链只压音乐，输出内容不同（§6.16 / §3.2）。
 *   增益 ≤ 1（Eq(4) + 显式钳 0）；双音下 b 恒定→闪退化为常数增益。
 */
long mix_comp_sidechain_duck(const int16_t *const *in, int nin,
                             float *const *outv, int nch, int n, void *ctx);

/*
 * [17] Upward 压缩器：Eq(4) 的镜像形式 cdB_up(xG) = -cdB_down(2T - xG)
 *   （本仓库构造，ADR-0008）——阈值下提增益、阈值上单位增益。
 *   检测器与 [8] 相同（a+b），单变量差异只有增益方向：钳位反转为
 *   `if (g_db < 0) g_db = 0;`。T/R/W/起释沿 [8]；不设提升上限
 *   （代价以必报指标 `gain_max` 呈现，§2.8）。
 */
long mix_comp_upward(const int16_t *const *in, int nin,
                     float *const *outv, int nch, int n, void *ctx);

#endif
