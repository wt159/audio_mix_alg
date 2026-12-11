/*
 * mband.h — 2 段 LR4 分频与段内 tanh 软饱和（第五批 [20]，票 #57）
 *
 * LR4 = 两阶 Butterworth 串接（Linkwitz 1976 JAES 24(1) p. 6）：交叉点处
 * LPF/HPF 各 −6 dB 且同相，电压相加为 unity（0 dB）。p. 7 原文指出求和是
 * **全通**：幅度为 1，相位随频率变化——所以「分频再求和」不是透明的，
 * 残差必须在**段内**量（每段与自己那条线性信号比），不能拿求和跟输入比。
 *
 * 段内非线性沿用 [6] 的 tanh 公式与参数（k=2、接点 ±0.5），构成
 * 「同一条非线性，全带削波 vs 分段削波」的单变量对照。
 */
#ifndef MBAND_H
#define MBAND_H

#include <stdint.h>

#include "mix_api.h"

/* LR4 分频器状态（4 个 biquad：LPF 两级 + HPF 两级） */
typedef struct {
    double b0l, b1l, b2l, a1l, a2l;   /* LPF 系数（两级共用） */
    double b0h, b1h, b2h, a1h, a2h;   /* HPF 系数（两级共用） */
} mband_coef_t;

/* 按采样率与交叉频率算 LR4 系数；fc 必须 < fs/2 */
void mband_lr4_coef(mband_coef_t *c, double fc, int fs);

/*
 * 把单声道信号分成低/高两段（LR4）。lo/hi 可与 x 不同缓冲。
 * 指标侧用它算 per-band 参照（与链路内部走同一套滤波器）。
 */
void mband_lr4_split(const mband_coef_t *c, const float *x, float *lo, float *hi, int n);

typedef struct {
    double fc;            /* 交叉频率，默认 200 Hz（口径 12） */
    int    fs;
    /* 可选 tap：非 NULL 时写出段内 tanh 之后的信号（per-band 残差用，
     * 同 comp_soft_cfg_t.tap 的惯例 / ADR-0009）。 */
    float *lo_tap;
    float *hi_tap;
} mband_cfg_t;

/*
 * [20] 2 段 LR4 @ fc，段内各自 tanh（同 [6] 公式与参数）。
 *
 * 信号流：s = (a+b)/32768 → LR4 分成 lo/hi → 各过 tanh → 相加。
 * **吃和而不是平均**（票 #61）：与 [6] 全带 tanh 同驱动口径，否则 [20] 的
 * RMS 低 5.7 dB、段内 tanh 不动作，§2.9.4 的门槛会空过。代价是钳位，但那
 * 来自 LR4 全通求和的峰值抬高（纯线性时更多），不是 tanh 造成的。
 *
 * nch_out = 1（分频段是单声道维度的事，与立体声无关）。
 */
long mix_band_lr4(const int16_t *const *in, int nin,
                  float *const *out, int nch, int n, void *ctx);

#endif
