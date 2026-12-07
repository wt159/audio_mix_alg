/*
 * stereo_algos.h — 立体声链路：pan law 三律与 M-S 宽度（第五批，票 #57）
 *
 * 三条 pan law 是**同一族的三个取值**（单变量 = law），构造与出处见
 * docs/spec/algo-registry.md §2.9.1；M-S 矩阵见 §2.9.3。
 *
 * 两条链都声明 nin=2 / nch_out=2。旧算术在 mix_algos.c / comp_variants.c，
 * 本模块不动它们。
 */
#ifndef STEREO_ALGOS_H
#define STEREO_ALGOS_H

#include <stdint.h>

#include "mix_api.h"

/* pan law 族（§2.9.1）：t=0 逐项退化为线性律，t=1 逐项退化为等功率律。 */
typedef enum {
    PAN_LAW_LINEAR   = 0,   /* [18a] 中点 −6 dB（Hodgson 2010 p. 162–163） */
    PAN_LAW_EQUAL    = 1,   /* [18b] 中点 −3 dB（W3C Web Audio API §6.3.1） */
    PAN_LAW_COMPRO   = 2    /* [18c] 中点 −4.5 dB（本仓库构造，§2.9.1） */
} pan_law_t;

typedef struct {
    pan_law_t law;
    double    position;   /* −1 = 硬左，0 = 中，+1 = 硬右；默认 ±0.5（口径 12） */
    /* 输出：该律在 position 处的增益，供门槛核对用 */
    double    gain_l;
    double    gain_r;
} pan_cfg_t;

/*
 * [18a]/[18b]/[18c] pan law：把两路输入**先平均成单声道**再按律分配到 L/R。
 *
 * 为何先平均而不是直接和：`(a+b)/2 ≤ 1` 保证乘 pan 增益后仍 `≤ 1`，**不需要
 * 钳位**，于是残差能保持 `-inf`（§2.9.2 的判据）。若用和，|out| 可到 1.9，
 * 必须钳位，钳位一进来残差就不再是 `-inf`，pan 位置会被误报成失真。
 *
 * 输出是 `ref = (a+b)/32768` 的标量倍（每声道一个增益），所以逐声道拟合
 * 之后残差恒 `-inf`。
 */
long mix_pan_law(const int16_t *const *in, int nin,
                 float *const *out, int nch, int n, void *ctx);

typedef struct {
    double width;   /* k；默认 1.5（口径 12），0 = 折叠成单声道 */
} ms_cfg_t;

/*
 * [19] M-S 宽度：M = (L+R)/2、S = (L−R)/2，S 乘 k 再解码。
 *
 * 解码式带 `1/(1+k)` 归一化：`out = (M ± k·S) / (1+k)`。两个理由：
 *   ① `|M|,|S| ≤ 1` 时 `|out| ≤ (|M| + k|S|)/(1+k) ≤ 1`，**不需要钳位**；
 *   ② M 与 S 同比例缩放，**S/M 比不变**，所以宽度读数仍是
 *      `宽度 + 20·log10(k)`（§2.9.3 的解析判据不受归一化影响）。
 *
 * `k=0` 时必须与 `[2]` 平均法**逐位相同**（§2.9.3 的回归锚）：所以 M 走
 * 与 `[2]` 完全一样的整数截断路径 `((int32)a + (int32)b) / 2`。浮点算
 * `(a/32768 + b/32768)/2` 在 `a+b` 为奇数时会大半个 LSB，逐位对齐做不到。
 */
long mix_ms_width(const int16_t *const *in, int nin,
                  float *const *out, int nch, int n, void *ctx);

#endif
