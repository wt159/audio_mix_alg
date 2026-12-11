/*
 * mband.c — 2 段 LR4 分频与段内 tanh（第五批 [20]，票 #57）
 *
 * 依据见 mband.h 与 docs/spec/algo-registry.md §2.9.4。
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "mband.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* RBJ 双二阶的单级状态（Direct Form I） */
typedef struct {
    double x1, x2, y1, y2;
} biquad_t;

static double biquad_step(biquad_t *s, double b0, double b1, double b2,
                          double a1, double a2, double x)
{
    double y = b0 * x + b1 * s->x1 + b2 * s->x2 - a1 * s->y1 - a2 * s->y2;

    s->x2 = s->x1;
    s->x1 = x;
    s->y2 = s->y1;
    s->y1 = y;
    return y;
}

/*
 * LR4 系数：**两阶 Butterworth 串接**（Linkwitz 1976 p. 6）。
 * 每级 Q = 1/√2（Butterworth 二阶的极点 Q），级联两次得到 4 阶、
 * 交叉点每路 −6 dB、同相相加为 unity。
 */
void mband_lr4_coef(mband_coef_t *c, double fc, int fs)
{
    const double q = 0.7071067811865476;      /* 1/√2 */
    double w0 = 2.0 * M_PI * fc / (double)fs;
    double cw = cos(w0), sw = sin(w0);
    double alpha = sw / (2.0 * q);
    double a0 = 1.0 + alpha;

    /* LPF */
    c->b0l = (1.0 - cw) / 2.0 / a0;
    c->b1l = (1.0 - cw) / a0;
    c->b2l = (1.0 - cw) / 2.0 / a0;
    c->a1l = -2.0 * cw / a0;
    c->a2l = (1.0 - alpha) / a0;

    /* HPF */
    c->b0h = (1.0 + cw) / 2.0 / a0;
    c->b1h = -(1.0 + cw) / a0;
    c->b2h = (1.0 + cw) / 2.0 / a0;
    c->a1h = -2.0 * cw / a0;
    c->a2h = (1.0 - alpha) / a0;
}

/* 单路 LR4：两级同系数串联 */
static void lr4_apply(const mband_coef_t *c, const float *x, float *lo, float *hi, int n)
{
    biquad_t lp1, lp2, hp1, hp2;
    int i;

    memset(&lp1, 0, sizeof(lp1));
    memset(&lp2, 0, sizeof(lp2));
    memset(&hp1, 0, sizeof(hp1));
    memset(&hp2, 0, sizeof(hp2));

    for (i = 0; i < n; i++) {
        double v = (double)x[i];
        double a = biquad_step(&lp1, c->b0l, c->b1l, c->b2l, c->a1l, c->a2l, v);
        double b = biquad_step(&lp2, c->b0l, c->b1l, c->b2l, c->a1l, c->a2l, a);
        double p = biquad_step(&hp1, c->b0h, c->b1h, c->b2h, c->a1h, c->a2h, v);
        double q2 = biquad_step(&hp2, c->b0h, c->b1h, c->b2h, c->a1h, c->a2h, p);

        lo[i] = (float)b;
        hi[i] = (float)q2;
    }
}

void mband_lr4_split(const mband_coef_t *c, const float *x, float *lo, float *hi, int n)
{
    lr4_apply(c, x, lo, hi, n);
}

/* [6] 的 tanh 公式与参数（k=2、接点 ±0.5），段内逐样本复用 */
static double tanh_soft(double x, int *hit)
{
    const double k = 2.0;
    double v;

    if (x > 0.5) {
        v = 0.5 + tanh(k * (x - 0.5)) / k;
    } else if (x < -0.5) {
        v = -0.5 + tanh(k * (x + 0.5)) / k;
    } else {
        v = x;
    }
    if (v > 1.0)       { v = 1.0;  (*hit)++; }
    else if (v < -1.0) { v = -1.0; (*hit)++; }
    return v;
}

long mix_band_lr4(const int16_t *const *in, int nin,
                  float *const *out, int nch, int n, void *ctx)
{
    mband_cfg_t *cfg = (mband_cfg_t *)ctx;
    mband_coef_t coef;
    long clamped = 0;
    int hit = 0;
    float *mono = NULL, *lo = NULL, *hi = NULL;
    int i;

    (void)nin;
    (void)nch;

    if (n <= 0) return 0;

    mband_lr4_coef(&coef, cfg->fc, cfg->fs);

    mono = (float *)malloc((size_t)n * sizeof(float));
    lo   = (float *)malloc((size_t)n * sizeof(float));
    hi   = (float *)malloc((size_t)n * sizeof(float));
    if (!mono || !lo || !hi) {
        free(mono); free(lo); free(hi);
        memset(out[0], 0, (size_t)n * sizeof(float));
        return 0;
    }

    /* s = (a+b)/32768：**吃和**，与 [6] 全带 tanh 同驱动口径（票 #61）。
     *
     * 原先是 /2（平均），理由是「保证入两段的幅度 ≤ 1」。但那让 [20] 的 RMS
     * 比 [6] 低 5.7 dB，段内 tanh 根本不动作（per-band 残差 −62.1 / −78.7 dB
     * 只是 float 噪声底）——§2.9.4 的门槛因此是**空过**：通过是因为什么都没
     * 发生，不是因为分段更好。改成和后驱动对齐（RMS −8.8 vs −8.9、波峰因数
     * 8.8 vs 8.8），tanh 真正动作（per-band 高频 −30.3 dB），门槛才有意义。
     *
     * 代价是钳位（合成 1646 / 真实 112）。但实测确认**钳位不是 tanh 造成的**：
     * 把段内 tanh 换成恒等（纯线性 LR4 求和）钳位反而更多（1755）——分频
     * 求和的全通相位色散本身就会抬高峰值，tanh 反而减少它。所以钳位是 LR4
     * 的固有性质，钳位列如实报告；[6] 无分频、无此效应。 */
    for (i = 0; i < n; i++)
        mono[i] = (float)(((double)in[0][i] + (double)in[1][i]) / 32768.0);

    lr4_apply(&coef, mono, lo, hi, n);

    for (i = 0; i < n; i++) {
        double vl = tanh_soft((double)lo[i], &hit);
        double vh = tanh_soft((double)hi[i], &hit);
        double y = vl + vh;

        if (y > 1.0)       { y = 1.0;  hit++; }
        else if (y < -1.0) { y = -1.0; hit++; }
        out[0][i] = (float)y;
    }
    clamped += hit;

    /* per-band tap（ADR-0009 惯例）：写出段内 tanh 之后的信号 */
    if (cfg->lo_tap) {
        for (i = 0; i < n; i++) cfg->lo_tap[i] = (float)tanh_soft((double)lo[i], &hit);
    }
    if (cfg->hi_tap) {
        for (i = 0; i < n; i++) cfg->hi_tap[i] = (float)tanh_soft((double)hi[i], &hit);
    }

    free(mono); free(lo); free(hi);
    return clamped;
}
