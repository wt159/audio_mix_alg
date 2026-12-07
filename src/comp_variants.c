/*
 * comp_variants.c — 软拐点压缩器五链路（[13] 双释放 / [14] RMS 侧链 /
 * [15] 反馈拓扑 / [16] 侧链 ducking / [17] Upward）
 *
 * 出处：D. Giannoulis, M. Massberg, J. D. Reiss, "Digital Dynamic Range
 * Compressor Design—A Tutorial and Analysis", J. Audio Eng. Soc. 60(6),
 * 2012 June, pp. 399–408。条款定稿见票 #23（#24 执行）与票 #43（#44 执行）。
 *
 * 共用骨架（学 comp_soft.c，状态藏 ctx 模式）：
 *   累加 float 域 -> pregain -> 检测器（各变体唯一差异点）-> dB 变换 ->
 *   增益计算机 -> 线性域增益 -> 乘回样本 -> 安全钳位兜底（hard_clips）。
 *
 *   增益计算机为 [8] 的软拐点三分支抛物线 Eq(4)（[13][14][16]）或其 W=0 退化
 *   （硬拐点，[15]）；[17] 用其镜像形式 cdB_up(xG) = −cdB_down(2T − xG)
 *   （本仓库构造，见 docs/research/ducking-upward-sources.md §3）。
 *   [13][14][15][16] 各分支均满足 yG <= xG，cdB = yG - xG <= 0，再叠加
 *   显式钳 0，增益只衰减不放大；[17] 钳位反向（增益 >= 0）：
 *   §2.3 的「增益只衰减不放大」只管 downward 链路（ADR-0008）。
 *
 *   α 系数（§2.3 Eq (5)(7)）：α = exp(-1/(tau·fs))，条款门槛的换算核对项。
 *
 * 无前瞻：与 [8] 同理，起控平滑本身是设计目标，瞬态残余由安全钳位兜底；
 * 无延迟线，输出与其它算法样本对齐。
 */

#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <math.h>

#include "comp_variants.h"

#define VAR_TAU_A_MS   500.0f   /* [13] 慢平均 τA（条款定值，票 #23） */
#define VAR_M_MS       10.0f    /* [14] RMS 窗宽 M（条款定值，票 #23） */

/* 内部状态：与 comp_soft_t 同构，检测器字段按变体增删 */
typedef struct {
    float threshold_db;
    float ratio;
    float knee_db;
    float alpha_a;      /* 起控/慢平均系数 exp(-1/(τ·fs)) */
    float alpha_r;      /* 释放/快释放系数 exp(-1/(τ·fs)) */
    float env;          /* 检测器状态 yL[n−1]（线性域） */
    float y1;           /* [13] decoupled 前级状态（快释放支路） */
    float sq_acc;       /* [14] 滑动平方和 Σx²（环形窗递推） */
    float *win;         /* [14] M 点环形窗（运行时分配） */
    int   m;            /* [14] 窗长（样本数） */
    int   wpos;         /* [14] 环形窗写指针 */
    long  active;
    long  hard_clip;
    double gain_sum;
    float gain_min;
    float gain_max;     /* [17] 最大提升量（线性，>= 1） */
} comp_var_t;

/* α = exp(-1/(τ·fs))，τ 单位 ms（§2.3 Eq (5)(7)） */
static float alpha_of(float tau_ms, int fs)
{
    return expf(-1.0f / (tau_ms * 0.001f * (float)fs));
}

static void comp_var_init(comp_var_t *C, const comp_soft_cfg_t *cfg, int variant)
{
    memset(C, 0, sizeof(*C));
    C->threshold_db = cfg->threshold_db;
    C->ratio        = cfg->ratio;
    C->knee_db      = cfg->knee_db;
    C->env      = 0.0f;
    C->y1       = 0.0f;
    C->sq_acc   = 0.0f;
    C->gain_min = 1.0f;
    C->gain_max = 1.0f;

    switch (variant) {
    case 13:                                /* Eq(14)：αR 快释放 + αA 慢平均 */
        C->alpha_r = alpha_of(cfg->rel_ms, cfg->fs);   /* τR = 100 ms 沿 [8] */
        C->alpha_a = alpha_of(VAR_TAU_A_MS, cfg->fs);  /* τA = 500 ms 条款定值 */
        break;
    case 14:                                /* Eq(9)：M 点滑动平方平均窗 */
        C->m = (int)(VAR_M_MS * 0.001f * (float)cfg->fs + 0.5f);
        if (C->m < 1) C->m = 1;
        C->win = (float *)calloc((size_t)C->m, sizeof(float));
        break;
    case 15:                                /* Eq(18)：释放 100 ms；attack 0 拓扑固有 */
        C->alpha_r = alpha_of(cfg->rel_ms, cfg->fs);
        C->alpha_a = 0.0f;
        break;
    case 16:                                /* [16] §3.1.1：Eq(15) 检测器沿 [8] */
    case 17:                                /* [17] 镜像 Eq(4)：检测器沿 [8] */
        C->alpha_a = alpha_of(cfg->atk_ms, cfg->fs);
        C->alpha_r = alpha_of(cfg->rel_ms, cfg->fs);
        break;
    default:
        break;
    }
}

/* 软拐点增益计算机 Eq(4)（[8] 同式；W=0 退化为硬拐点 Eq(3)）：
 * 输入电平 x（dB），返回目标电平 yG（dB，<= x） */
static float var_knee_gain_db(const comp_var_t *C, float xg)
{
    float over = 2.0f * (xg - C->threshold_db);   /* 2(xG - T) */
    float z;

    if (C->knee_db > 0.0f) {
        if (over < -C->knee_db) {
            return 0.0f;                          /* 低于拐点：单位增益 */
        }
        if (over <= C->knee_db) {
            z = xg - C->threshold_db + C->knee_db * 0.5f;
            return (1.0f / C->ratio - 1.0f) * z * z / (2.0f * C->knee_db);
        }
    } else if (xg <= C->threshold_db) {           /* W=0：硬拐点 */
        return 0.0f;
    }
    /* 过拐点区 / 硬拐点过阈值：cdB = (T - xG)(1 - 1/R) */
    return (C->threshold_db - xg) * (1.0f - 1.0f / C->ratio);
}

/* [17] 镜像增益计算机 −cdB_down(2T − xG)：输入电平 x（dB），
 * 返回增益量（dB，>= 0，阈值下提升、阈值上单位增益） */
static float var_upward_gain_db(const comp_var_t *C, float xg)
{
    float over = 2.0f * (xg - C->threshold_db);   /* 2(xG - T) */
    float z;

    if (C->knee_db > 0.0f) {
        if (over > C->knee_db) {
            return 0.0f;                          /* 阈值上：单位增益 */
        }
        if (over >= -C->knee_db) {
            z = C->threshold_db - xg + C->knee_db * 0.5f;
            return (1.0f - 1.0f / C->ratio) * z * z / (2.0f * C->knee_db);
        }
    } else if (xg >= C->threshold_db) {           /* W=0：硬拐点 */
        return 0.0f;
    }
    /* 阈值下：cdB = (1 - 1/R)(T - xG) */
    return (1.0f - 1.0f / C->ratio) * (C->threshold_db - xg);
}

/*
 * [13] 双释放压缩器：Eq(14) decoupled 检测器 + [8] 增益计算机。
 *
 * 与 [8] Eq(15) 的差别：释放不再只是状态放电——前级 y1 在输入回落时
 * 以 τR 放电、后级 yL 始终以 τA 平滑。短瞬态后 y1 快速归零带动 yL 快速
 * 回落，持续压缩后 y1 被 max 项托住、yL 只能按 τA 缓慢恢复，即 SSL 式
 * 「程序依赖释放」（有效持续释放 ≈ τR + τA = 600 ms，原文 §2.3.3）。
 * 起控沿 y1 = max 即时保留（decoupled 结构无独立起控系数；cfg->atk_ms
 * 为骨架保留值，[8] 的 10 ms 语义不适用于本拓扑）。
 */
long mix_comp_dual_release(const int16_t *const *in, int nin,
                           float *const *outv, int nch, int n, void *ctx)
{
    /* 统一签名适配（口径 2）：旧链路恒 nin=2 / nch_out=1，算术不动。 */
    const int16_t *a = in[0];
    const int16_t *b = in[1];
    float *out = outv[0];
    (void)nin;
    (void)nch;

    comp_soft_cfg_t *cfg = (comp_soft_cfg_t *)ctx;
    comp_var_t C;
    int i;

    cfg->active_samples = 0;
    cfg->hard_clips = 0;
    cfg->gain_sum = 0.0;
    cfg->gain_min = 1.0f;
    cfg->gain_max = 1.0f;                /* 本链路增益只衰减，不提升 */

    comp_var_init(&C, cfg, 13);

    for (i = 0; i < n; i++) {
        float x, xl, xg, g_db, g, y;

        x = (float)((int32_t)a[i] + (int32_t)b[i]) / 32768.0f * cfg->pregain;

        /* 检测 Eq(14)：前级快释放 max 保留 + 后级一阶慢平均 */
        xl = fabsf(x);
        if (xl < 1e-9f) xl = 1e-9f;           /* 静音期 log10 的下限保护 */
        C.y1 = (xl > C.y1) ? xl : C.alpha_r * C.y1;
        C.env = C.alpha_a * C.env + (1.0f - C.alpha_a) * C.y1;

        xg = 20.0f * log10f(C.env);
        g_db = var_knee_gain_db(&C, xg);
        if (g_db > 0.0f) g_db = 0.0f;         /* 只衰减不放大（门槛条款） */
        g = powf(10.0f, g_db * 0.05f);

        y = x * g;
        if (y > 1.0f)  { y = 1.0f;  C.hard_clip++; }
        if (y < -1.0f) { y = -1.0f; C.hard_clip++; }
        out[i] = y;

        if (g < 0.999f) C.active++;
        C.gain_sum += (double)g;
        if (g < C.gain_min) C.gain_min = g;
    }

    cfg->active_samples = C.active;
    cfg->hard_clips = C.hard_clip;
    cfg->gain_sum = C.gain_sum / (double)n;
    cfg->gain_min = C.gain_min;
    return C.hard_clip;
}

/*
 * [14] RMS 侧链压缩器：Eq(9) M 点滑动平方平均递推 + [8] 增益计算机。
 *
 * 递推：sq_acc += x² − win[wpos]（滑出窗的旧平方先减掉）后写入新值，
 * yL = sqrt(sq_acc / M)。起控/释放沿 [8] 分支峰值检测的 αA/αR 语义，
 * 作用于 RMS 包络的升降（§2.3.1 检测器 + §2.3.3 平滑的标准组合）。
 * 与直接窗计算的一致性由门槛采样验证（≤0.5 dB，票 #23）。
 */
long mix_comp_rms_detect(const int16_t *const *in, int nin,
                         float *const *outv, int nch, int n, void *ctx)
{
    /* 统一签名适配（口径 2）：旧链路恒 nin=2 / nch_out=1，算术不动。 */
    const int16_t *a = in[0];
    const int16_t *b = in[1];
    float *out = outv[0];
    (void)nin;
    (void)nch;

    comp_soft_cfg_t *cfg = (comp_soft_cfg_t *)ctx;
    comp_var_t C;
    float atk, rel;
    int i;

    cfg->active_samples = 0;
    cfg->hard_clips = 0;
    cfg->gain_sum = 0.0;
    cfg->gain_min = 1.0f;
    cfg->gain_max = 1.0f;                /* 本链路增益只衰减，不提升 */

    comp_var_init(&C, cfg, 14);
    if (!C.win) {                              /* 分配失败：安全退化 */
        for (i = 0; i < n; i++) out[i] = 0.0f;
        return 0;
    }
    atk = alpha_of(cfg->atk_ms, cfg->fs);      /* 起控 10 ms 沿 [8] */
    rel = alpha_of(cfg->rel_ms, cfg->fs);      /* 释放 100 ms 沿 [8] */

    for (i = 0; i < n; i++) {
        float x, x2, yl, xg, g_db, g, y;

        x = (float)((int32_t)a[i] + (int32_t)b[i]) / 32768.0f * cfg->pregain;
        x2 = x * x;

        /* Eq(9) 递推：滑出窗的旧平方先减掉，再写入新值 */
        C.sq_acc += x2 - C.win[C.wpos];
        C.win[C.wpos] = x2;
        C.wpos++;
        if (C.wpos >= C.m) C.wpos = 0;
        yl = sqrtf(C.sq_acc / (float)C.m);

        /* 包络平滑沿 [8]：升 αA / 降 αR（作用于 RMS 值） */
        if (yl > C.env) {
            C.env = atk * C.env + (1.0f - atk) * yl;
        } else {
            C.env = rel * C.env;
        }

        xg = 20.0f * log10f(C.env > 1e-9f ? C.env : 1e-9f);
        g_db = var_knee_gain_db(&C, xg);
        if (g_db > 0.0f) g_db = 0.0f;
        g = powf(10.0f, g_db * 0.05f);

        y = x * g;
        if (y > 1.0f)  { y = 1.0f;  C.hard_clip++; }
        if (y < -1.0f) { y = -1.0f; C.hard_clip++; }
        out[i] = y;

        if (g < 0.999f) C.active++;
        C.gain_sum += (double)g;
        if (g < C.gain_min) C.gain_min = g;
    }

    cfg->active_samples = C.active;
    cfg->hard_clips = C.hard_clip;
    cfg->gain_sum = C.gain_sum / (double)n;
    cfg->gain_min = C.gain_min;
    free(C.win);
    return C.hard_clip;
}

/*
 * [15] 反馈型压缩器：Eq(18) cdB[n] = (1−R)·(yG[n−1] − T) + 硬拐点。
 *
 * 拓扑差异：检测器看输出侧（反馈语义），增益计算机作用于反馈回来的
 * 上一样本电平；起始（n=0）无反馈可用，yG[−1] 取 −180 dB，cdB ≤ 0
 * 成立（条款「含起始样本」）。attack = 0：增益阶跃直达目标，瞬态过冲
 * 是拓扑固有收录语义（ADR-0005：样本峰不设门槛，落表观察）；稳态由
 * τR 平滑，条款替代门槛「稳态段输出峰 ≤ 0 dBFS」由跑数验证。
 */
long mix_comp_feedback(const int16_t *const *in, int nin,
                       float *const *outv, int nch, int n, void *ctx)
{
    /* 统一签名适配（口径 2）：旧链路恒 nin=2 / nch_out=1，算术不动。 */
    const int16_t *a = in[0];
    const int16_t *b = in[1];
    float *out = outv[0];
    (void)nin;
    (void)nch;

    comp_soft_cfg_t *cfg = (comp_soft_cfg_t *)ctx;
    comp_var_t C;
    float yg_prev;
    int i;

    cfg->active_samples = 0;
    cfg->hard_clips = 0;
    cfg->gain_sum = 0.0;
    cfg->gain_min = 1.0f;
    cfg->gain_max = 1.0f;                /* 本链路增益只衰减，不提升 */

    comp_var_init(&C, cfg, 15);
    yg_prev = -180.0f;                         /* yG[−1]：起始 cdB ≤ 0 */

    for (i = 0; i < n; i++) {
        float x, cdB, g, y;

        x = (float)((int32_t)a[i] + (int32_t)b[i]) / 32768.0f * cfg->pregain;

        /* Eq(18)：hard knee 增益计算机作用于反馈电平 yG[n−1]，
         * cdB[n] = (1−R)·(yG[n−1] − T)，检测器即增益计算机本身 */
        cdB = (1.0f - C.ratio) * (yg_prev - C.threshold_db);
        if (cdB > 0.0f) cdB = 0.0f;            /* 增益只衰减（含起始样本） */
        g = powf(10.0f, cdB * 0.05f);

        y = x * g;
        if (y > 1.0f)  { y = 1.0f;  C.hard_clip++; }
        if (y < -1.0f) { y = -1.0f; C.hard_clip++; }
        out[i] = y;

        /* 反馈路径：输出经释放平滑（τR）后作为下一样本的检测电平，
         * yG[n] = yL[n] + 检测电平过硬拐点的增益量 */
        {
            float xl = fabsf(y);
            float xg;
            if (xl < 1e-9f) xl = 1e-9f;
            C.env = (xl > C.env) ? xl : C.alpha_r * C.env;
            xg = 20.0f * log10f(C.env);
            yg_prev = xg + var_knee_gain_db(&C, xg);
        }

        if (g < 0.999f) C.active++;
        C.gain_sum += (double)g;
        if (g < C.gain_min) C.gain_min = g;
    }

    cfg->active_samples = C.active;
    cfg->hard_clips = C.hard_clip;
    cfg->gain_sum = C.gain_sum / (double)n;
    cfg->gain_min = C.gain_min;
    return C.hard_clip;
}

/*
 * [16] 侧链 ducking 压缩器：检测源 a+b -> b（Giannoulis §3.1.1 侧链表述）。
 *
 * 单变量差异：检测器、增益计算机、软拐点、起释、T/R/W 全部沿 [8]，只把
 * 检测器输入换成 `b`（人声侧链），增益只乘在被闪避的 `a`（音乐）上，
 * `b` 原样混入（§6.16 登记式）：
 *
 *   out[i] = a[i]·pregain·g(xL(b[i]·pregain)) + b[i]·pregain
 *
 * 与 [8] 的输出内容不同（[8] 连人声一起压），这正是 §3.2 听感组要判的
 * 东西，不是纯增益对照——纯增益对照由固定系数探索组承担。
 *
 * 双音判读：双音下 `b` 恒定 -> 检测电平恒定 -> 闪避退化为常数增益，被
 * measure() 的单一 fit_gain 吸收，互调残差近 −inf。这不是「测不出它」，
 * 而是「它确实不引入波形失真」的正面证据（§2.8）；判别力在节目素材上。
 *
 * 增益只衰减（Eq(4) + 显式钳 0），gain_max 恒为 1.0。
 */
long mix_comp_sidechain_duck(const int16_t *const *in, int nin,
                             float *const *outv, int nch, int n, void *ctx)
{
    /* 统一签名适配（口径 2）：旧链路恒 nin=2 / nch_out=1，算术不动。 */
    const int16_t *a = in[0];
    const int16_t *b = in[1];
    float *out = outv[0];
    (void)nin;
    (void)nch;

    comp_soft_cfg_t *cfg = (comp_soft_cfg_t *)ctx;
    comp_var_t C;
    int i;

    cfg->active_samples = 0;
    cfg->hard_clips = 0;
    cfg->gain_sum = 0.0;
    cfg->gain_min = 1.0f;
    cfg->gain_max = 1.0f;                /* 本链路增益只衰减，不提升 */

    comp_var_init(&C, cfg, 16);

    for (i = 0; i < n; i++) {
        float xa, xb, xl, xg, g_db, g, y;

        xa = (float)a[i] / 32768.0f * cfg->pregain;   /* 被闪避的音乐 */
        xb = (float)b[i] / 32768.0f * cfg->pregain;   /* 侧链兼混入的人声 */

        /* 检测：侧链输入 xL = |b|，分支峰值检测器 Eq (15) 沿 [8] */
        xl = fabsf(xb);
        if (xl < 1e-9f) xl = 1e-9f;           /* 静音期 log10 的下限保护 */
        if (xl > C.env) {
            C.env = C.alpha_a * C.env + (1.0f - C.alpha_a) * xl;
        } else {
            C.env = C.alpha_r * C.env;
        }

        /* 增益计算机 Eq (4)：xG = 20·log10(yL)，cdB = yG - xG */
        xg = 20.0f * log10f(C.env);
        g_db = var_knee_gain_db(&C, xg);
        if (g_db > 0.0f) g_db = 0.0f;         /* 只衰减不放大（门槛条款） */
        g = powf(10.0f, g_db * 0.05f);

        y = xa * g + xb;                      /* 只压音乐，人声原样混入 */
        if (cfg->tap) cfg->tap[i] = xa * g;   /* §2.8 单路径口径（票 #47） */
        if (y > 1.0f)  { y = 1.0f;  C.hard_clip++; }
        if (y < -1.0f) { y = -1.0f; C.hard_clip++; }
        out[i] = y;

        if (g < 0.999f) C.active++;
        C.gain_sum += (double)g;
        if (g < C.gain_min) C.gain_min = g;
    }

    cfg->active_samples = C.active;
    cfg->hard_clips = C.hard_clip;
    cfg->gain_sum = C.gain_sum / (double)n;
    cfg->gain_min = C.gain_min;
    return C.hard_clip;
}

/*
 * [17] Upward 压缩器：Eq(4) 的镜像形式（本仓库构造，ADR-0008）
 *
 *   cdB_up(xG) = -cdB_down(2T - xG)
 *     = 0                                      2(xG - T) >  W   （阈值上）
 *     = (1 - 1/R)(T - xG + W/2)^2 / (2W)      |2(xG - T)| <= W  （拐点区）
 *     = (1 - 1/R)(T - xG)                      2(xG - T) < -W   （阈值下）
 *
 * 推导与两个接点的连续性验证见 docs/research/ducking-upward-sources.md §3。
 * 检测器、起释、T/R/W 沿 [8]，单变量差异只有增益方向：钳位反转为
 * `if (g_db < 0) g_db = 0;`（§2.3「只衰减不放大」只管 downward，ADR-0008）。
 *
 * 不设提升上限（§2.8）：提升量由 T 与 R 数学上决定（R=4:1、T=−18 dBFS 时
 * −30/−40/−60 dBFS 处分别 +9.0/+16.5/+31.5 dB），加 max boost 参数会破坏
 * 单变量原则且无出处；噪声底一并抬高的代价以必报指标 gain_max 呈现。
 *
 * 统计：active 计 g > 1.001 的样本数（增益偏离方向与 downward 相反），
 * gain_min 通常为 1.0（阈值上单位增益），gain_max 为最大提升量。
 */
long mix_comp_upward(const int16_t *const *in, int nin,
                     float *const *outv, int nch, int n, void *ctx)
{
    /* 统一签名适配（口径 2）：旧链路恒 nin=2 / nch_out=1，算术不动。 */
    const int16_t *a = in[0];
    const int16_t *b = in[1];
    float *out = outv[0];
    (void)nin;
    (void)nch;

    comp_soft_cfg_t *cfg = (comp_soft_cfg_t *)ctx;
    comp_var_t C;
    int i;

    cfg->active_samples = 0;
    cfg->hard_clips = 0;
    cfg->gain_sum = 0.0;
    cfg->gain_min = 1.0f;
    cfg->gain_max = 1.0f;

    comp_var_init(&C, cfg, 17);

    for (i = 0; i < n; i++) {
        float x, xl, xg, g_db, g, y;

        x = (float)((int32_t)a[i] + (int32_t)b[i]) / 32768.0f * cfg->pregain;

        /* 检测：与 [8] 同一分支峰值检测器 Eq (15) */
        xl = fabsf(x);
        if (xl < 1e-9f) xl = 1e-9f;
        if (xl > C.env) {
            C.env = C.alpha_a * C.env + (1.0f - C.alpha_a) * xl;
        } else {
            C.env = C.alpha_r * C.env;
        }

        /* 镜像增益计算机：阈值下提升、阈值上单位增益 */
        xg = 20.0f * log10f(C.env);
        g_db = var_upward_gain_db(&C, xg);
        if (g_db < 0.0f) g_db = 0.0f;         /* 增益 >= 0：方向与 [8] 相反 */
        g = powf(10.0f, g_db * 0.05f);

        y = x * g;
        if (y > 1.0f)  { y = 1.0f;  C.hard_clip++; }
        if (y < -1.0f) { y = -1.0f; C.hard_clip++; }
        out[i] = y;

        if (g > 1.001f) C.active++;
        C.gain_sum += (double)g;
        if (g < C.gain_min) C.gain_min = g;
        if (g > C.gain_max) C.gain_max = g;
    }

    cfg->active_samples = C.active;
    cfg->hard_clips = C.hard_clip;
    cfg->gain_sum = C.gain_sum / (double)n;
    cfg->gain_min = C.gain_min;
    cfg->gain_max = C.gain_max;
    return C.hard_clip;
}
