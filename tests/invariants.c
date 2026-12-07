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

#include "../src/mix_algos.h"
#include "../src/mix_api.h"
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

/* 输出必须有限且 |out| ≤ 1（§2.1 通用门槛） */
static void check_bounded(const char *what, const float *out, int n)
{
    int i;

    for (i = 0; i < n; i++) {
        if (!isfinite(out[i]) || fabsf(out[i]) > 1.0f) {
            failures++;
            printf("  FAIL %-46s 非有限或 |out|>1 @%d（%g）\n", what, i, (double)out[i]);
            return;
        }
    }
    printf("  ok   %-46s n=%d\n", what, n);
}

/* 直流输入下跑一条链路，返回末样本的输出与输入电平 */
static void run_dc(mix_fn fn, comp_soft_cfg_t *cfg, int16_t va, int16_t vb,
                   float *out, float *tap, double *out_x, double *in_x)
{
    static int16_t a[N], b[N];
    const int16_t *inv[2];
    float *outv[1];
    int i;

    for (i = 0; i < N; i++) { a[i] = va; b[i] = vb; }
    memset(out, 0, (size_t)N * sizeof(float));
    if (tap) memset(tap, 0, (size_t)N * sizeof(float));
    cfg->tap = tap;
    /* 统一签名（口径 2）：2 路输入、单声道输出 */
    inv[0] = a; inv[1] = b;
    outv[0] = out;
    fn(inv, 2, outv, 1, N, cfg);
    cfg->tap = NULL;

    *out_x = (double)out[SETTLE];
    *in_x  = (double)((int32_t)va + (int32_t)vb) / 32768.0;
}

/* 单声道链路的一次调用（统一签名，口径 2）：2 路输入、单声道输出 */
static long run_mono(mix_fn fn, const int16_t *a, const int16_t *b,
                     float *out, int n, void *ctx)
{
    const int16_t *inv[2];
    float *outv[1];

    inv[0] = a; inv[1] = b;
    outv[0] = out;
    return fn(inv, 2, outv, 1, n, ctx);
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

    /* F. 鲁棒性（§2.1 通用门槛）：极端输入下输出必须有限且 |out| ≤ 1 */
    {
        static int16_t ea[N], eb[N];
        int i;

        /* n=1 */
        cfg_init(&cfg);
        ea[0] = 1000; eb[0] = -2000;
        run_mono(mix_comp_sidechain_duck, ea, eb, out, 1, &cfg);
        check_bounded("[16] n=1", out, 1);
        cfg_init(&cfg);
        run_mono(mix_comp_upward, ea, eb, out, 1, &cfg);
        check_bounded("[17] n=1", out, 1);

        /* 全零：静音下 log10 保护不得产生 NaN/inf */
        for (i = 0; i < N; i++) { ea[i] = 0; eb[i] = 0; }
        cfg_init(&cfg);
        run_mono(mix_comp_sidechain_duck, ea, eb, out, N, &cfg);
        check_bounded("[16] 全零输入", out, N);
        cfg_init(&cfg);
        run_mono(mix_comp_upward, ea, eb, out, N, &cfg);
        check_bounded("[17] 全零输入", out, N);

        /* 满幅交替 + pregain 4（过驱）：安全钳位必须兜住 */
        for (i = 0; i < N; i++) {
            ea[i] = (i & 1) ? -32768 : 32767;
            eb[i] = (i & 1) ? 32767 : -32768;
        }
        cfg_init(&cfg);
        cfg.pregain = 4.0f;
        run_mono(mix_comp_sidechain_duck, ea, eb, out, N, &cfg);
        check_bounded("[16] 满幅交替 pregain=4", out, N);
        cfg_init(&cfg);
        cfg.pregain = 4.0f;
        run_mono(mix_comp_upward, ea, eb, out, N, &cfg);
        check_bounded("[17] 满幅交替 pregain=4", out, N);

        /* 硬拐点 W=0（[17] 的 W=0 分支与软拐点不同一条路径） */
        for (i = 0; i < N; i++) {
            ea[i] = (int16_t)(8000.0 * sin((double)i * 0.01));
            eb[i] = (int16_t)(6000.0 * sin((double)i * 0.013));
        }
        cfg_init(&cfg);
        cfg.knee_db = 0.0f;
        run_mono(mix_comp_upward, ea, eb, out, N, &cfg);
        check_bounded("[17] 硬拐点 W=0", out, N);

        /* 最低采样率 8000：α 系数极端但不越界 */
        cfg_init(&cfg);
        cfg.fs = 8000;
        run_mono(mix_comp_sidechain_duck, ea, eb, out, N, &cfg);
        check_bounded("[16] fs=8000", out, N);
    }

    /* G. mono 适配层恒等性（票 #51 点 6）：nch=2 的两声道逐位相等，且逐位
     * 等于 nch=1 的输出；链路的返回值（钳位样本数）也必须原样传出。
     * 用无状态的 [2] 平均法与 [1] 硬饱和，排除 ctx 状态干扰。 */
    {
        static int16_t ga[N], gb[N];
        static float o1[N], o2l[N], o2r[N];
        const int16_t *gin[2];
        float *gout1[1], *gout2[2];
        long c1, c2;
        int i, bad = 0;

        for (i = 0; i < N; i++) {
            ga[i] = (int16_t)(20000.0 * sin((double)i * 0.0031));
            gb[i] = (int16_t)(17000.0 * sin((double)i * 0.0077 + 0.5));
        }
        gin[0] = ga; gin[1] = gb;
        gout1[0] = o1;
        gout2[0] = o2l; gout2[1] = o2r;

        mix_mono_adapt(mix_audio_average, gin, 2, gout1, 1, N, NULL);
        mix_mono_adapt(mix_audio_average, gin, 2, gout2, 2, N, NULL);

        for (i = 0; i < N; i++) {
            if (memcmp(&o2l[i], &o1[i], sizeof(float)) != 0) bad++;
            if (memcmp(&o2r[i], &o1[i], sizeof(float)) != 0) bad++;
        }
        if (bad) {
            failures++;
            printf("  FAIL %-46s %d 个样本不一致\n",
                   "mono 适配层 nch=2 逐位 == nch=1", bad);
        } else {
            printf("  ok   %-46s n=%d（两声道逐位相等）\n",
                   "mono 适配层 nch=2 逐位 == nch=1", N);
        }

        /* 返回值不能被扇出吞掉（ga+gb 峰值 37000 > 32767，必有钳位） */
        c1 = mix_audio_simple(gin, 2, gout1, 1, N, NULL);
        c2 = mix_mono_adapt(mix_audio_simple, gin, 2, gout2, 2, N, NULL);
        if (c1 != c2 || c1 == 0) {
            failures++;
            printf("  FAIL %-46s 适配层返回 %ld，直调返回 %ld\n",
                   "mono 适配层透传钳位计数", c2, c1);
        } else {
            printf("  ok   %-46s %ld（两路一致且非 0）\n",
                   "mono 适配层透传钳位计数", c2);
        }
    }

    printf("INVARIANTS: %s（%d 项失败）\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}