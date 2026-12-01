/*
 * invariants.c — 第四批两链的不变量回归（票 #44 §2.8 / ADR-0008 / ADR-0009）
 *
 * 只走公开 API（mix_comp_sidechain_duck / mix_comp_upward）+ comp_soft_cfg_t，
 * 不依赖内部静态函数，也不改任何链路实现。用**直流输入**取解析解：检测器是分支
 * 峰值检测器，直流下 env 精确收敛到 |x|，增益逐样本恒等于增益计算机的解析值，
 * 因此可以把「实现」与「公式」直接对比，而不是比对两个实现。
 *
 * 断言（对应 §2.8 的样本级判据与 ADR-0008 的镜像形式）：
 *   A. [17] 阈值下的提升量 = (1 − 1/R)(T − xG)（−30 dBFS → +9.0 dB）
 *   B. [17] 阈值上单位增益（−4 dBFS → 0 dB）
 *   C. 镜像恒等式 cdB_up(x) = −cdB_down(2T − x)：up(−30) 与 down(−6) 互为反号
 *   D. [16] 增益只衰减不放大：逐样本 g = tap/a ≤ 1
 *   E. [17] 增益 ≥ 1（不衰减）：out/x ≥ 1（仅取未钳位样本）
 *
 * 退出码非零 = 有不变量被破坏；输出只报检查项与偏差，便于 ctest 定位。
 */

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "../src/comp_variants.h"

#define FS      48000
#define N       (FS)            /* 1 s：起控 10 ms / 释放 100 ms 早已稳态 */
#define SETTLE  (N - 1)         /* 取末样本读稳态值 */

static int failures;

static void report(const char *what, double got, double want, double tol, const char *unit)
{
    double d = fabs(got - want);
    int ok = d <= tol;

    if (!ok) failures++;
    printf("  %-4s %-46s got %+9.4f %s  want %+9.4f  (|Δ| %.5f > %.5f)\n",
           ok ? "ok" : "FAIL", what, got, unit, want, d, tol);
}

/* 直流输入下跑一条链路，返回末样本的输出与输入电平 */
static void run_dc(long (*fn)(const int16_t *, const int16_t *, float *, int, void *),
                   comp_soft_cfg_t *cfg, int16_t va, int16_t vb,
                   float *out, float *tap, double *out_x, double *in_x)
{
    static int16_t a[N], b[N];
    int i;

    for (i = 0; i < N; i++) { a[i] = va; b[i] = vb; }
    memset(out, 0, (size_t)N * sizeof(float));
    if (tap) memset(tap, 0, (size_t)N * sizeof(float));
    cfg->tap = tap;
    fn(a, b, out, N, cfg);
    cfg->tap = NULL;

    *out_x = (double)out[SETTLE];
    *in_x  = (double)((int32_t)va + (int32_t)vb) / 32768.0;
}

static void cfg_init(comp_soft_cfg_t *c)
{
    memset(c, 0, sizeof(*c));
    c->threshold_db = -18.0f;
    c->ratio        = 4.0f;
    c->knee_db      = 6.0f;
    c->atk_ms       = 10.0f;
    c->rel_ms       = 100.0f;
    c->pregain      = 1.0f;
    c->fs           = FS;
}

/* int16 幅度 → dBFS（直流，故峰值 = 幅度） */
static int16_t amp_of_db(double db)
{
    return (int16_t)(32768.0 * pow(10.0, db / 20.0) + 0.5);
}

int main(void)
{
    comp_soft_cfg_t cfg;
    static float out[N], tap[N];
    double out_x, in_x, g_db;
    double up_gain_db, down_gain_db;

    printf("第四批不变量回归（fs=%d, N=%d 样本, T=-18 dBFS, R=4:1, W=6 dB）\n", FS, N);

    /* A. [17] 阈值下的提升量：直流幅度 518 → x = 2·518/32768 = −30.00 dBFS，
     * 低于 T−W/2 = −21 dBFS，落在下支，解析值 (1−1/R)(T − xG) = 0.75×12 = +9.0 dB。
     * 期望值硬编码，不拿被测输出反推。 */
    cfg_init(&cfg);
    run_dc(mix_comp_upward, &cfg, 518, 518, out, NULL, &out_x, &in_x);
    g_db = 20.0 * log10(fabs(out_x / in_x));
    report("[17] 阈值下提升量（xG=−30 dBFS → +9.0）", g_db, 9.0, 0.02, "dB");

    /* B. [17] 阈值上单位增益（−4 dBFS 的 x，高于 T+W/2 = −15 dBFS） */
    cfg_init(&cfg);
    run_dc(mix_comp_upward, &cfg, amp_of_db(-10.0), amp_of_db(-10.0),
           out, NULL, &out_x, &in_x);
    g_db = 20.0 * log10(fabs(out_x / in_x));
    report("[17] 阈值上单位增益", g_db, 0.0, 1e-4, "dB");

    /* C. 镜像恒等式：up(xG) 与 down(2T − xG) 互为反号。
     * xG = −30 → 2T − xG = −6；两者均与硬编码 +9.0 dB 对比。 */
    cfg_init(&cfg);
    run_dc(mix_comp_upward, &cfg, 518, 518, out, NULL, &out_x, &in_x);
    up_gain_db = 20.0 * log10(fabs(out_x / in_x));

    cfg_init(&cfg);                       /* 侧链幅度 16423 → xG_b = −6.00 dBFS */
    run_dc(mix_comp_sidechain_duck, &cfg, amp_of_db(-40.0), 16423,
           out, tap, &out_x, &in_x);
    /* tap/a 取稳态增益（a 为 −40 dBFS 直流，非零） */
    down_gain_db = 20.0 * log10(fabs((double)tap[SETTLE] /
                                     ((double)amp_of_db(-40.0) / 32768.0)));
    report("镜像恒等式 up(−30) = −down(−6)", up_gain_db, -down_gain_db, 0.02, "dB");
    report("  └ down(−6) 的绝对值", -down_gain_db, 9.0, 0.02, "dB");

    /* D. [16] 增益只衰减不放大：扫侧链电平，逐样本查 g = tap/a */
    {
        double levels[] = { -60.0, -40.0, -30.0, -20.0, -10.0, 0.0 };
        double worst = -1.0e9;
        size_t k;

        for (k = 0; k < sizeof(levels) / sizeof(levels[0]); k++) {
            int i;
            double a_lin = (double)amp_of_db(-12.0) / 32768.0;

            cfg_init(&cfg);
            run_dc(mix_comp_sidechain_duck, &cfg, amp_of_db(-12.0), amp_of_db(levels[k]),
                   out, tap, &out_x, &in_x);
            for (i = 0; i < N; i++) {
                double g_db = 20.0 * log10(fabs((double)tap[i] / a_lin) + 1e-30);
                if (g_db > worst) worst = g_db;
            }
        }
        report("[16] 最大增益（放大样本 0）", worst, 0.0, 1e-4, "dB");
    }

    /* E. [17] 不衰减：扫输入电平，只取未钳位样本，查 out/x ≥ 1 */
    {
        double levels[] = { -60.0, -40.0, -30.0, -20.0, -10.0 };
        double worst = 1.0e9;
        size_t k;

        for (k = 0; k < sizeof(levels) / sizeof(levels[0]); k++) {
            int i;

            cfg_init(&cfg);
            run_dc(mix_comp_upward, &cfg, amp_of_db(levels[k] - 6.02),
                   amp_of_db(levels[k] - 6.02), out, NULL, &out_x, &in_x);
            for (i = 0; i < N; i++) {
                double x = (double)((int32_t)amp_of_db(levels[k] - 6.02) * 2) / 32768.0;
                double g_db;
                if (fabs((double)out[i]) >= 0.999) continue;   /* 钳位样本另计 */
                g_db = 20.0 * log10(fabs((double)out[i] / x) + 1e-30);
                if (g_db < worst) worst = g_db;
            }
        }
        report("[17] 最小增益（不衰减）", worst, 0.0, 1e-4, "dB");
    }

    printf("INVARIANTS: %s（%d 项失败）\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
