/*
 * stereo_algos.c — pan law 三律与 M-S 宽度（第五批，票 #57）
 *
 * 构造与出处见 docs/spec/algo-registry.md §2.9.1 / §2.9.3。
 * 只读 in[0]/in[1]，写 out[0]/out[1]。
 */
#include <math.h>

#include "stereo_algos.h"

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/*
 * [18c] 折中律的混合系数：t = (g_c − 0.5) / (√0.5 − 0.5)，
 * g_c = 10^(−4.5/20) = 0.595662144 → t = 0.461897689。
 * t=0 退化为线性律、t=1 退化为等功率律（同族两端点，§2.9.1）。
 */
#define PAN_COMPRO_T  0.461897689

/* 位置 p ∈ [−1, 1] → x ∈ [0, 1]（0 = 硬左，0.5 = 中，1 = 硬右） */
static void pan_gains(pan_law_t law, double position, double *gl, double *gr)
{
    double x = 0.5 + 0.5 * position;
    double l, r;

    if (x < 0.0) x = 0.0;
    if (x > 1.0) x = 1.0;

    /* 两端点的律 */
    l = 1.0 - x;                                  /* 线性 */
    r = x;
    if (law == PAN_LAW_EQUAL || law == PAN_LAW_COMPRO) {
        double el = cos(x * M_PI / 2.0);          /* 等功率 */
        double er = sin(x * M_PI / 2.0);

        if (law == PAN_LAW_EQUAL) {
            l = el;
            r = er;
        } else {
            l = (1.0 - PAN_COMPRO_T) * l + PAN_COMPRO_T * el;
            r = (1.0 - PAN_COMPRO_T) * r + PAN_COMPRO_T * er;
        }
    }
    *gl = l;
    *gr = r;
}

long mix_pan_law(const int16_t *const *in, int nin,
                 float *const *out, int nch, int n, void *ctx)
{
    pan_cfg_t *cfg = (pan_cfg_t *)ctx;
    double gl, gr;
    int i;

    (void)nin;
    (void)nch;

    pan_gains(cfg->law, cfg->position, &gl, &gr);
    cfg->gain_l = gl;
    cfg->gain_r = gr;

    for (i = 0; i < n; i++) {
        /* 先平均成单声道：保证 |s| ≤ 1，乘增益后不越界、无需钳位（见 .h 注） */
        double s = ((double)in[0][i] + (double)in[1][i]) / 2.0 / 32768.0;

        out[0][i] = (float)(s * gl);
        out[1][i] = (float)(s * gr);
    }
    return 0;   /* 纯线性增益分配，无钳位可言 */
}

long mix_ms_width(const int16_t *const *in, int nin,
                  float *const *out, int nch, int n, void *ctx)
{
    ms_cfg_t *cfg = (ms_cfg_t *)ctx;
    const double k = cfg->width;
    const double norm = 1.0 / (1.0 + k);   /* 见 .h：保 |out| ≤ 1 且不改 S/M 比 */
    int i;

    (void)nin;
    (void)nch;

    for (i = 0; i < n; i++) {
        /* M 走 [2] 的整数截断路径：k=0 时输出与 [2] 逐位相同（§2.9.3 回归锚） */
        int32_t mv = ((int32_t)in[0][i] + (int32_t)in[1][i]) / 2;
        float m = (float)mv / 32768.0f;
        float s = ((float)in[0][i] - (float)in[1][i]) * 0.5f / 32768.0f;

        /* k=0 时 m + 0*s 与 m - 0*s 都精确等于 m → L'==R' 且等于 [2] 的输出 */
        out[0][i] = (float)(((double)m + k * (double)s) * norm);
        out[1][i] = (float)(((double)m - k * (double)s) * norm);
    }
    return 0;
}
