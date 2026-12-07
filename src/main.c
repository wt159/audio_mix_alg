/*
 * main.c — 音频混音算法对比 / A/B 试听工具
 * =============================================================================
 *
 * 本程序把一个常被混淆的问题拆开：
 *
 *   混音（mixing）  = 线性相加，数学上唯一正确，且可逆；
 *   防削波          = 独立的动态处理（限幅器），带时间常数，不是逐样本公式。
 *
 * 文件里保留六个「逐样本公式」作为被测对象，另加三条动态链路（[5] float
 * 前瞻限幅、[8] softknee 压缩器、[9] truepeak 真峰值限幅）：
 *
 *   [1] 线性相加 + 硬饱和         —— 基准，未过载时比特级无损
 *   [2] 平均 (a+b)/2              —— 完全线性，但每路固定 -6 dB
 *   [3] 防削波 a+b-ab/M           —— 同号压缩、异号线性，零点斜率跳变
 *   [4] (a^2+b^2)/(a+b)           —— 对 b 的增量增益恒为 -1，且在 a+b=0 处发散
 *   [5] float 前瞻限幅            —— 推荐做法（动态链路）：1/sqrt(N) 预增益
 *                                    + lookahead limiter，保护采样点峰值
 *   [6] tanh 软饱和               —— 奇对称光滑压缩：小信号线性、单调有界，永不硬削波
 *   [7] 三次软削波 x-x³/3         —— 代数多项式族：无超越函数，带宽扩展=3（JOS PASP）
 *   [8] 软拐点压缩器 softknee     —— 动态链路：标准压缩器语义——阈值/比率/拐点宽度
 *                                    三元组（JAES 2012），软拐点、慢起释、无前瞻
 *   [9] 真峰值前瞻限幅 truepeak   —— 动态链路：dBTP 驱动——窗口峰值看 4× 过采样后的
 *                                    样本间峰（BS.1770-4），sinc 重建后也不越 ceiling
 *
 * 每条链路都会输出一个 16-bit WAV（按需衰减到目标响度；两条链都低于目标时保留自然
 * 电平差——对齐只衰减不提升），并打印：
 *
 *   峰值 dBFS / RMS dBFS / 波峰因数 / 钳位样本数 / 匹配增益 / dBTP
 *   波形残差  = 节目素材上、剥离 10 ms 尺度慢变增益后的残差（能量比，dB）
 *   互调残差  = 1 kHz + 1.5 kHz（单音 0 dBFS）稳态双音下的同一指标
 *
 * dBTP 指标列：对全部算法的节目输出（响度对齐后）用 BS.1770-4 Annex 2 的
 * 4× FIR 检测链测量真峰值（src/truepeak.c 复用同一套系数与过采样器）。
 * 满幅正弦波样本峰恰在采样点上时读数 ≈ 0 dBTP；样本间峰（重建峰）
 * 高于采样峰的部分才体现为正读数。
 *
 * 残差指标说明：
 *   先求 g = argmin ||y - g*s||，再取 10*log10(||y-g*s||^2 / ||g*s||^2)，
 *   其中 s 是未做任何处理的线性叠加。这样把「整体音量差」和「波形形状差」
 *   分开：g 吸收了增益，残差只反映非线性。线性算法残差趋近 -inf。
 *
 *   为什么节目素材要多一步「剥离慢变增益」：限幅器与逐样本公式的偏差性质
 *   不同——限幅器改变的是电平（波形局部形状不变），削波改变的是波形。
 *   不剥离包络，限幅器会因为「骑乘了整个节目」而被判成高残差，比较不公平。
 *   单音双音测试是稳态信号，无需剥离，直接反映非线性。
 *
 * 用法：
 *   audio_mix                          合成素材，跑全部对比
 *   audio_mix a.wav b.wav              用两路 16-bit PCM WAV 作素材
 *   audio_mix --sec 12 --rate 44100    调整时长与采样率
 *   audio_mix --match -20              响度对齐目标（默认 -18 dBFS）
 *   audio_mix --no-match               关闭响度对齐（听真实电平差）
 *   audio_mix --stereo                 立体声主跑（合成素材变节目 L/R）
 *   audio_mix --stereo-width 0.5       立体声宽度系数（0 = 收回单声道）
 *   audio_mix --outdir out             指定输出目录
 *   audio_mix --snapshot               额外把 17 行指标写成 <outdir>/snapshot.tsv
 *
 * 编译：
 *   gcc -O2 -std=c99 -o audio_mix \
 *       src/main.c src/mix_algos.c src/limiter.c src/comp_soft.c \
 *       src/truepeak.c src/comp_variants.c -lm
 *
 * =============================================================================
 */

#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <math.h>

#include "mix_algos.h"
#include "mix_api.h"
#include "stereo_algos.h"
#include "nway.h"
#include "mband.h"
#include "limiter.h"
#include "comp_soft.h"
#include "truepeak.h"
#include "comp_variants.h"

#ifdef _WIN32
#include <windows.h>
#include <direct.h>
#define MAKE_DIR(p) _mkdir(p)
#else
#include <sys/stat.h>
#define MAKE_DIR(p) mkdir((p), 0755)
#endif

#define PI 3.14159265358979323846

/* ============================================================================
 * 0. 基础工具
 * ==========================================================================*/

/* 线性幅度 -> dBFS；下限保护，避免 log(0) */
static double to_db(double x)
{
    return (x > 1e-12) ? 20.0 * log10(x) : -999.0;
}

/* float -> 16-bit PCM，四舍五入并饱和 */
static int16_t to_pcm16(float v)
{
    float s;
    if (v >= 1.0f)  return 32767;
    if (v <= -1.0f) return -32768;
    s = v * 32767.0f;
    return (int16_t)(s >= 0.0f ? s + 0.5f : s - 0.5f);
}

static double buf_peak(const float *x, int n)
{
    double p = 0.0;
    int i;
    for (i = 0; i < n; i++) {
        double v = fabs((double)x[i]);
        if (v > p) p = v;
    }
    return p;
}

/* 两路叠加后的实际峰值（不是两路峰值之和，后者只是上界） */
static double buf_peak_sum(const float *a, const float *b, int n)
{
    double p = 0.0;
    int i;
    for (i = 0; i < n; i++) {
        double v = fabs((double)a[i] + (double)b[i]);
        if (v > p) p = v;
    }
    return p;
}

static double buf_rms(const float *x, int n)
{
    double s = 0.0;
    int i;
    for (i = 0; i < n; i++) s += (double)x[i] * x[i];
    return (n > 0) ? sqrt(s / n) : 0.0;
}

/* 把可写平面数组当作只读视图传给指标函数（它们只读 y[c][i]）。
 * C 不允许 float *[N] 隐式转成 const float *const *，所以显式转一下。 */
#define RO_PLANES(p) ((const float *const *)(p))

/* 多声道 RMS（§4.2）：sqrt(Σ_c Σ_i x² / (nch·n))。
 * nch=1 时与 buf_rms() 逐位相同（2S/(2n) ≡ S/n，两个商都是正确舍入除法）。 */
static double buf_rms_n(const float *const *y, int nch, int n)
{
    double s = 0.0;
    int c, i;

    if (nch < 1 || n <= 0) return 0.0;
    for (c = 0; c < nch; c++)
        for (i = 0; i < n; i++) s += (double)y[c][i] * y[c][i];
    return sqrt(s / ((double)nch * (double)n));
}

static void buf_scale(float *x, int n, float g)
{
    int i;
    for (i = 0; i < n; i++) x[i] *= g;
}

static double smoothstep(double e0, double e1, double x)
{
    double t = (x - e0) / (e1 - e0);
    if (t < 0.0) t = 0.0;
    if (t > 1.0) t = 1.0;
    return t * t * (3.0 - 2.0 * t);
}

/* ============================================================================
 * 3. 客观指标
 * ==========================================================================*/

typedef struct {
    double peak;
    double rms;
    double crest;
    double fit_gain;
    double resid_db;
    double shape_db;      /* 剥离慢变增益后的波形残差 */
    double dbtp;          /* 真峰值（BS.1770-4 Annex 2 检测链） */
    long   clamped;
} metrics_t;

/*
 * 泛型指标（§4.2）：nch 个输出平面 + **单声道参照** ref（各声道共用）。
 * ref 为理想线性混音（未做任何处理）。
 *
 * 峰值/RMS 按声道平均（能量和）；残差**逐声道**最小二乘拟合 g_c 后
 * 再把两声道误差能量相加。为何逐声道拟合：pan law 是线性增益分配律，
 * 逐声道拟合才把增益吸走、让残差恒 -inf；共享单一 g 会让位置 +0.5 的
 * 线性律读 −6.02 dB，把 pan 位置误报成失真（§4.2）。
 *
 * nch=1 时与旧的单声道 measure() 逐位相同（求和顺序一致）。
 */
static void measure_n(const float *const *y, int nch, const float *ref, int n,
                      metrics_t *m)
{
    double pk = 0.0, sum2 = 0.0;
    double e2 = 0.0, s2 = 0.0;
    double gsum = 0.0;
    int c, i;

    m->shape_db = -999.0;
    m->clamped = 0;
    if (nch < 1) nch = 1;

    for (c = 0; c < nch; c++) {
        for (i = 0; i < n; i++) {
            double v = fabs((double)y[c][i]);
            if (v > pk) pk = v;
            sum2 += (double)y[c][i] * y[c][i];
        }
    }
    m->peak = pk;
    m->rms  = (n > 0) ? sqrt(sum2 / ((double)nch * (double)n)) : 0.0;
    m->crest = (m->rms > 1e-12) ? 20.0 * log10(m->peak / m->rms) : 0.0;

    for (c = 0; c < nch; c++) {
        double num = 0.0, den = 0.0, g;

        for (i = 0; i < n; i++) {
            num += (double)y[c][i] * (double)ref[i];
            den += (double)ref[i] * (double)ref[i];
        }
        g = (den > 0.0) ? num / den : 0.0;
        gsum += g;

        for (i = 0; i < n; i++) {
            double e = (double)y[c][i] - g * (double)ref[i];
            double s = g * (double)ref[i];
            e2 += e * e;
            s2 += s * s;
        }
    }
    m->fit_gain = gsum / (double)nch;
    m->resid_db = (s2 > 0.0) ? 10.0 * log10((e2 + 1e-30) / (s2 + 1e-30)) : -999.0;
}

/*
 * 剥离慢变增益后的波形残差（泛型，逐声道拟合）。
 *
 * 动机：限幅器的输出相对线性混音有两个偏差来源 —— 整体音量（常数增益）
 * 和缓慢的增益骑乘（包络），这两者都不是"失真"；真正的失真只有波形形状
 * 的改变。逐样本公式没有包络，用 resid_db 即可；但要和限幅器公平比较，
 * 必须先把慢变增益除掉。
 *
 * 做法：以 win 个样本为一块做最小二乘增益拟合（**每声道各自一条增益轨**），
 * 块中心之间线性插值成连续包络 g[i]，再算 ||y - g*ref||^2 / ||g*ref||^2。
 * win 取 10 ms 量级：远慢于削波（逐样本），快于音乐动态。
 */
static double resid_shape_n(const float *const *y, int nch, const float *ref,
                            int n, int win)
{
    int nblk, c, b, i;
    double *g;
    double e2 = 0.0, s2 = 0.0;

    if (n <= 0 || win <= 0 || nch < 1) return -999.0;
    nblk = (n + win - 1) / win;

    g = (double *)malloc((size_t)nblk * (size_t)nch * sizeof(double));
    if (!g) return -999.0;

    for (c = 0; c < nch; c++) {
        for (b = 0; b < nblk; b++) {
            int i0 = b * win;
            int i1 = i0 + win;
            double num = 0.0, den = 0.0;

            if (i1 > n) i1 = n;
            for (i = i0; i < i1; i++) {
                num += (double)y[c][i] * (double)ref[i];
                den += (double)ref[i] * (double)ref[i];
            }
            g[c * nblk + b] = (den > 1e-20) ? num / den : 1.0;
        }
    }

    for (c = 0; c < nch; c++) {
        const double *gc = g + (size_t)c * (size_t)nblk;

        for (i = 0; i < n; i++) {
            double x = ((double)i - 0.5 * win) / (double)win;  /* 以块中心为整数点 */
            int b0 = (int)floor(x);
            double f = x - (double)b0;
            double gg, e, s;

            if (b0 < 0) { b0 = 0; f = 0.0; }
            if (b0 >= nblk - 1) { b0 = nblk - 1; f = 0.0; }
            gg = (b0 >= nblk - 1) ? gc[nblk - 1]
                                  : (1.0 - f) * gc[b0] + f * gc[b0 + 1];
            e = (double)y[c][i] - gg * (double)ref[i];
            s = gg * (double)ref[i];
            e2 += e * e;
            s2 += s * s;
        }
    }
    free(g);

    return (s2 > 0.0) ? 10.0 * log10((e2 + 1e-30) / (s2 + 1e-30)) : -999.0;
}


/* ============================================================================
 * 4. WAV 读写（仅 16-bit PCM）
 * ==========================================================================*/

static uint32_t rd_u32(const unsigned char *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t rd_u16(const unsigned char *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static void wr_u32(unsigned char *p, uint32_t v)
{
    p[0] = (unsigned char)(v & 0xFF);
    p[1] = (unsigned char)((v >> 8) & 0xFF);
    p[2] = (unsigned char)((v >> 16) & 0xFF);
    p[3] = (unsigned char)((v >> 24) & 0xFF);
}

static void wr_u16(unsigned char *p, uint16_t v)
{
    p[0] = (unsigned char)(v & 0xFF);
    p[1] = (unsigned char)((v >> 8) & 0xFF);
}

static int wav_write_mono(const char *path, const int16_t *pcm, int n, int fs)
{
    FILE *f = fopen(path, "wb");
    unsigned char h[44];
    uint32_t data_bytes = (uint32_t)n * 2;
    unsigned char *le;
    int i;

    if (!f) {
        fprintf(stderr, "无法写入 %s\n", path);
        return -1;
    }

    memcpy(h, "RIFF", 4);
    wr_u32(h + 4, 36 + data_bytes);
    memcpy(h + 8, "WAVEfmt ", 8);
    wr_u32(h + 16, 16);              /* fmt chunk size */
    wr_u16(h + 20, 1);               /* PCM */
    wr_u16(h + 22, 1);               /* mono */
    wr_u32(h + 24, (uint32_t)fs);
    wr_u32(h + 28, (uint32_t)fs * 2);/* byte rate */
    wr_u16(h + 32, 2);               /* block align */
    wr_u16(h + 34, 16);              /* bits */
    memcpy(h + 36, "data", 4);
    wr_u32(h + 40, data_bytes);

    if (fwrite(h, 1, 44, f) != 44) { fclose(f); return -1; }

    /* 按小端序写出，不依赖主机字节序 */
    le = (unsigned char *)malloc((size_t)n * 2);
    if (!le) { fclose(f); return -1; }
    for (i = 0; i < n; i++) {
        uint16_t u = (uint16_t)pcm[i];
        le[2 * i]     = (unsigned char)(u & 0xFF);
        le[2 * i + 1] = (unsigned char)((u >> 8) & 0xFF);
    }
    fwrite(le, 1, (size_t)n * 2, f);
    free(le);

    fclose(f);
    return 0;
}

/* 立体声交错 16-bit 写出（口径 3，票 #51）：左右平面各 n 个 float，
 * 按 L0 R0 L1 R1 ... 交错后写入。mono 链路继续走 wav_write_mono，
 * 产物路径与听感包不变。 */
static int wav_write_stereo(const char *path, const float *l, const float *r,
                            int n, int fs)
{
    FILE *f = fopen(path, "wb");
    unsigned char h[44];
    uint32_t data_bytes = (uint32_t)n * 4;   /* 2 声道 × 2 字节 */
    unsigned char *le;
    int i;

    if (!f) {
        fprintf(stderr, "无法写入 %s\n", path);
        return -1;
    }

    memcpy(h, "RIFF", 4);
    wr_u32(h + 4, 36 + data_bytes);
    memcpy(h + 8, "WAVEfmt ", 8);
    wr_u32(h + 16, 16);              /* fmt chunk size */
    wr_u16(h + 20, 1);               /* PCM */
    wr_u16(h + 22, 2);               /* stereo */
    wr_u32(h + 24, (uint32_t)fs);
    wr_u32(h + 28, (uint32_t)fs * 4);/* byte rate */
    wr_u16(h + 32, 4);               /* block align */
    wr_u16(h + 34, 16);              /* bits */
    memcpy(h + 36, "data", 4);
    wr_u32(h + 40, data_bytes);

    if (fwrite(h, 1, 44, f) != 44) { fclose(f); return -1; }

    /* 按小端序写出，不依赖主机字节序 */
    le = (unsigned char *)malloc((size_t)n * 4);
    if (!le) { fclose(f); return -1; }
    for (i = 0; i < n; i++) {
        uint16_t ul = (uint16_t)to_pcm16(l[i]);
        uint16_t ur = (uint16_t)to_pcm16(r[i]);
        le[4 * i]     = (unsigned char)(ul & 0xFF);
        le[4 * i + 1] = (unsigned char)((ul >> 8) & 0xFF);
        le[4 * i + 2] = (unsigned char)(ur & 0xFF);
        le[4 * i + 3] = (unsigned char)((ur >> 8) & 0xFF);
    }
    fwrite(le, 1, (size_t)n * 4, f);
    free(le);

    fclose(f);
    return 0;
}

typedef struct {
    int16_t *pcm;
    int      n;
    int      channels;
    int      rate;
} wav_t;

static int wav_read_mono(const char *path, wav_t *w)
{
    FILE *f;
    unsigned char hdr[12];
    unsigned char ck[8];
    int tag = 0, ch = 0, rate = 0, bits = 0;
    long data_off = -1;
    uint32_t data_len = 0;
    int16_t *raw = NULL;
    int i, frames;

    memset(w, 0, sizeof(*w));
    f = fopen(path, "rb");
    if (!f) { fprintf(stderr, "无法打开 %s\n", path); return -1; }

    if (fread(hdr, 1, 12, f) != 12 ||
        memcmp(hdr, "RIFF", 4) != 0 || memcmp(hdr + 8, "WAVE", 4) != 0) {
        fprintf(stderr, "%s 不是 RIFF/WAVE 文件\n", path);
        fclose(f);
        return -1;
    }

    for (;;) {
        uint32_t sz;
        if (fread(ck, 1, 8, f) != 8) break;
        sz = rd_u32(ck + 4);

        if (memcmp(ck, "fmt ", 4) == 0) {
            unsigned char b[16];
            if (fread(b, 1, 16, f) != 16) break;
            tag  = rd_u16(b);
            ch   = rd_u16(b + 2);
            rate = (int)rd_u32(b + 4);
            bits = rd_u16(b + 14);
            if (sz > 16) fseek(f, (long)(sz - 16 + (sz & 1)), SEEK_CUR);
        } else if (memcmp(ck, "data", 4) == 0) {
            data_off = ftell(f);
            data_len = sz;
            fseek(f, (long)(sz + (sz & 1)), SEEK_CUR);
        } else {
            fseek(f, (long)(sz + (sz & 1)), SEEK_CUR);
        }
    }

    if (tag != 1 || bits != 16 || (ch != 1 && ch != 2) || data_off < 0 || data_len == 0) {
        fprintf(stderr, "%s: 仅支持 16-bit PCM 单/双声道\n", path);
        fclose(f);
        return -1;
    }

    frames = (int)(data_len / (uint32_t)(2 * ch));
    raw = (int16_t *)malloc((size_t)frames * ch * sizeof(int16_t));
    w->pcm = (int16_t *)malloc((size_t)frames * sizeof(int16_t));
    if (!raw || !w->pcm) {
        fprintf(stderr, "内存不足\n");
        free(raw); free(w->pcm); w->pcm = NULL;
        fclose(f);
        return -1;
    }

    fseek(f, data_off, SEEK_SET);
    if (fread(raw, (size_t)2 * ch, (size_t)frames, f) != (size_t)frames) {
        fprintf(stderr, "%s: 数据段长度不足，可能已损坏\n", path);
        free(raw); free(w->pcm); w->pcm = NULL;
        fclose(f);
        return -1;
    }
    fclose(f);

    if (ch == 1) {
        memcpy(w->pcm, raw, (size_t)frames * sizeof(int16_t));
    } else {
        for (i = 0; i < frames; i++) {
            int32_t m = ((int32_t)raw[2 * i] + (int32_t)raw[2 * i + 1]) / 2;
            w->pcm[i] = (int16_t)m;
        }
    }

    free(raw);
    w->n = frames;
    w->channels = ch;
    w->rate = rate;
    return 0;
}

/* ============================================================================
 * 5. 合成素材
 *
 * 两路信号刻意做成不同音色、不同节奏，且电平足够高，使相加后间歇性过载。
 * 纯音 + 包络，不加噪声，以免噪声掩盖失真。
 * ==========================================================================*/

static void synth_voice(float *x, int n, int fs)
{
    const double f0 = 182.0;
    double hg[8];
    double ph = 0.0;
    int i, h;

    for (h = 1; h <= 7; h++) hg[h] = 1.0 / pow((double)h, 1.2);

    for (i = 0; i < n; i++) {
        double t = (double)i / fs;
        double f = f0 * (1.0 + 0.014 * sin(2.0 * PI * 5.1 * t));
        double v = 0.0;
        double syl, p, gate;

        ph += 2.0 * PI * f / fs;
        if (ph > 2.0 * PI) ph -= 2.0 * PI;

        for (h = 1; h <= 7; h++) v += hg[h] * sin((double)h * ph);

        syl = 0.5 - 0.5 * cos(2.0 * PI * 3.3 * t);
        syl = syl * syl;

        p = fmod(t, 2.4);
        gate = smoothstep(0.0, 0.15, p) * (1.0 - smoothstep(1.75, 1.95, p));

        x[i] = (float)(v * syl * gate);
    }
}

static void synth_pad(float *x, int n, int fs)
{
    static const double notes[3] = { 261.63, 329.63, 392.00 };
    double ph[3][3];
    int i, k, h;

    memset(ph, 0, sizeof(ph));

    for (i = 0; i < n; i++) {
        double t = (double)i / fs;
        double acc = 0.0;
        double trem, p, gate;

        for (k = 0; k < 3; k++) {
            for (h = 1; h <= 3; h++) {
                ph[k][h - 1] += 2.0 * PI * notes[k] * (double)h / fs;
                if (ph[k][h - 1] > 2.0 * PI) ph[k][h - 1] -= 2.0 * PI;
                acc += sin(ph[k][h - 1]) / (3.0 * (double)h);
            }
        }

        trem = 1.0 - 0.35 * (0.5 + 0.5 * sin(2.0 * PI * 0.55 * t));

        p = fmod(t, 3.2);
        gate = smoothstep(0.0, 0.35, p) * (1.0 - smoothstep(2.5, 2.9, p));

        x[i] = (float)(acc * trem * gate);
    }
}

/* 把单路缩放到指定峰值 */
static void normalize_peak(float *x, int n, double target)
{
    double pk = buf_peak(x, n);
    if (pk > 1e-9) buf_scale(x, n, (float)(target / pk));
}

/* ---- 立体声测试信号（口径 4/9，票 #52）------------------------------------
 *
 * 去相关配方（票 #52 定）：左声道 = 源本身，右声道 = 源延时 0.3 ms 后再按
 * 0.9995 慢读（−0.87 音分），线性插值。左声道不动是有意的：mono 路径
 * 逐位不变因此是结构上成立的，而不是靠开关。
 *
 * 去相关的重活是 0.3 ms 延时（= 第一级梳状零点 1.67 kHz，实测相关度 0.10）；
 * 音高偏移的作用是让梳状零点随时间缓慢移动，而不是固定不动。所以取 0.5‰
 * 就够——取大值虽然更「宽」，但 R 会明显滞后（48 s 素材 @5‰ 滞后 240 ms，
 * 已不是去相关而是回声）。
 *
 * 宽度系数在 M/S 域缩放 S：w=1 保持去相关对（默认，跳过 M/S 一步），
 * w=0 收回单声道（两声道逐位相等），w>1 加宽。
 *
 * 选 0.9995（读得慢）而不是 1.0005（读得快）：慢读时读指针始终落后于写指针，
 * 不会在结尾读到缓冲之外，只需处理开头的负索引。
 *
 * 实测（48 kHz 合成 2 s，w=1）：相关度 +0.104、R/L 能量比 −0.00 dB、
 * S/M 能量比 −0.9 dB。即 S 能量充足（与 M 同量级），§2.9 的宽度/pan
 * 判据有得可激。宽度扫描（`--stereo-width`，2 s）：
 *   w      0      0.5     1.0     1.5     2.0
 *   相关度 +1.000  +0.662  +0.104  −0.293  −0.529
 *   S/M dB −156.2  −6.9    −0.9    +2.6    +5.1
 */
#define STEREO_DELAY_MS  0.3      /* 右声道微延时 */
#define STEREO_RATIO     0.9995   /* 右声道慢读 0.5‰ ≈ −0.87 音分 */

static void stereo_pair(const float *mono, float *l, float *r,
                        int n, int fs, double width)
{
    const double delay = STEREO_DELAY_MS * 0.001 * (double)fs;
    int i;

    for (i = 0; i < n; i++) {
        double pos = (double)i * STEREO_RATIO - delay;
        int i0 = (int)floor(pos);
        double frac = pos - (double)i0;
        double v;

        l[i] = mono[i];
        if (i0 < 0) {
            v = 0.0;                      /* 延时线还没填满：开头留静音 */
        } else if (i0 + 1 >= n) {
            v = (double)mono[n - 1];      /* 慢读下不会走到，留作改大比率后的保护 */
        } else {
            v = (1.0 - frac) * (double)mono[i0] + frac * (double)mono[i0 + 1];
        }
        r[i] = (float)v;
    }

    if (width != 1.0) {
        for (i = 0; i < n; i++) {
            double m = 0.5 * ((double)l[i] + (double)r[i]);
            double s = 0.5 * ((double)l[i] - (double)r[i]);
            l[i] = (float)(m + width * s);
            r[i] = (float)(m - width * s);
        }
    }
}

/* 立体声素材实测（票 #52 点 1/4）：Pearson 相关度、R/L 能量比、S/M 能量比。
 * S/M 是 §2.9 判「侧能量是否足以激发宽度/pan」的直接依据。 */
static void stereo_stats(const char *tag, const float *l, const float *r, int n)
{
    double sll = 0.0, srr = 0.0, slr = 0.0, smm = 0.0, sss = 0.0;
    double den, corr, lr_db, sm_db;
    int i;

    for (i = 0; i < n; i++) {
        double m = 0.5 * ((double)l[i] + (double)r[i]);
        double s = 0.5 * ((double)l[i] - (double)r[i]);
        sll += (double)l[i] * l[i];
        srr += (double)r[i] * r[i];
        slr += (double)l[i] * r[i];
        smm += m * m;
        sss += s * s;
    }
    den = sqrt(sll * srr);
    corr  = (den > 1e-12) ? slr / den : 0.0;
    lr_db = (sll > 1e-12 && srr > 1e-12) ? 10.0 * log10(srr / sll) : 0.0;
    sm_db = (smm > 1e-12) ? 10.0 * log10((sss > 1e-12 ? sss : 1e-12) / smm) : -999.0;

    printf("      %-7s 相关度 %+.3f   R/L 能量比 %+.2f dB   S/M 能量比 %+.1f dB\n",
           tag, corr, lr_db, sm_db);
}

/* 1 kHz + 1.5 kHz，各自幅度由 level_db 指定。
 * invert_b 用于立体声链的「L/R 反相双音」（口径 9，票 #52）：把第二路输入
 * 取反，使 M=(a+b)/2 与 S=(a−b)/2 都非零且 S 被拉满。单声道链沿用同相。 */
static void make_two_tone(int16_t *a, int16_t *b, int n, int fs, double level_db,
                          int invert_b)
{
    double amp = pow(10.0, level_db / 20.0) * 32767.0;
    int i;
    for (i = 0; i < n; i++) {
        double t = (double)i / fs;
        double va = amp * sin(2.0 * PI * 1000.0 * t);
        double vb = amp * sin(2.0 * PI * 1500.0 * t);
        /* 浮点结果可能略超 32767，直接强制转换是未定义行为 */
        if (invert_b) vb = -vb;          /* |vb| ≤ 32767，取反不会溢出 int16 */
        if (va > 32767.0) va = 32767.0;
        if (va < -32768.0) va = -32768.0;
        if (vb > 32767.0) vb = 32767.0;
        if (vb < -32768.0) vb = -32768.0;
        a[i] = (int16_t)va;
        b[i] = (int16_t)vb;
    }
}

/* ============================================================================
 * 6. 表格输出（按显示宽度对齐，中文占 2 列）
 * ==========================================================================*/

static int disp_width(const char *s)
{
    const unsigned char *p = (const unsigned char *)s;
    int w = 0;

    while (*p) {
        unsigned cp;
        int len, i;

        if (*p < 0x80)                { cp = *p;          len = 1; }
        else if ((*p & 0xE0) == 0xC0) { cp = *p & 0x1F;   len = 2; }
        else if ((*p & 0xF0) == 0xE0) { cp = *p & 0x0F;   len = 3; }
        else                          { cp = *p & 0x07;   len = 4; }

        for (i = 1; i < len && p[i]; i++) cp = (cp << 6) | (p[i] & 0x3F);
        p += len;

        w += (cp >= 0x2E80) ? 2 : 1;   /* CJK 及全角区按 2 列 */
    }
    return w;
}

static void print_padded(const char *s, int width)
{
    int w = disp_width(s);
    fputs(s, stdout);
    while (w++ < width) putchar(' ');
}

static void print_right(const char *s, int width)
{
    int w = disp_width(s);
    while (w++ < width) putchar(' ');
    fputs(s, stdout);
}

static void fmt_db(char *buf, size_t sz, double db)
{
    (void)sz;
    if (db < -200.0) sprintf(buf, "-inf");
    else             sprintf(buf, "%.1f", db);
}

static void join_path(char *dst, size_t sz, const char *dir, const char *name)
{
    snprintf(dst, sz, "%s/%s", dir, name);
}

/* ============================================================================
 * 7. 主流程
 * ==========================================================================*/

typedef struct {
    const char *name;
    const char *file;
    mix_fn      fn;
    void       *ctx;
    int         nin;      /* 输入路数；旧 17 条恒 2（两个源） */
    int         nch_out;  /* 输出声道数：1 = mono（旧链路冻结），2 = stereo */
    metrics_t   prog;        /* 节目素材指标（响度对齐后） */
    double      match_db;    /* 响度对齐施加的增益 */
    double      imd_db;      /* 过载双音残差 */
    /* 立体声专属列（§4.3，仅 nch_out==2）：mono 链留 NAN，表格印 `—` */
    double      balance_db;  /* L/R 平衡 */
    double      xtalk_db;    /* 串扰（单源探针） */
    double      width_db;    /* 宽度 S/M 能量比 */
} algo_t;

static void print_usage(const char *prog)
{
    printf("用法: %s [选项] [源1.wav 源2.wav]\n\n", prog);
    printf("  --rate N       采样率，默认 48000\n");
    printf("  --sec  S       合成素材时长（秒），默认 8\n");
    printf("  --outdir DIR   输出目录，默认 audio_mix_out\n");
    printf("  --match DB     响度对齐目标，默认 -18 dBFS（只衰减不提升）\n");
    printf("  --no-match     关闭响度对齐\n");
    printf("  --stereo       立体声主跑（节目 L/R，mono 链仍写单声道文件）\n");
    printf("  --stereo-width W  立体声宽度系数，默认 1.0（0 = 收回单声道）\n");
    printf("  --snapshot     额外把全表指标写成 <outdir>/snapshot.tsv（ctest 快照锁用）\n");
    printf("  --help         显示本帮助\n\n");
    printf("不给 WAV 时使用内置合成素材。\n");
}

int main(int argc, char **argv)
{
    int fs = 48000;
    double seconds = 8.0;
    int match_on = 1;
    int snapshot = 0;
    double match_db = -18.0;
    const char *outdir = "audio_mix_out";
    const char *in1 = NULL, *in2 = NULL;
    int i, n, nalgo;
    /* 节目声道数：本轮「要几声道输出」。默认 1（与 #51 前的行为一致）；
     * `--stereo` 改成 2，mono 链自动走适配层扇出（口径 3）。
     * 注意：WAV 格式跟着**链路**的 nch_out 走，不跟这个走。 */
    int prog_nch = 1;
    double stereo_width = 1.0;   /* 固定宽度系数，见 stereo_pair() */
    long lim_hard_prog = 0, comp_hard_prog = 0, tp_hard_prog = 0;
    long comp_dr_hard_prog = 0, comp_rms_hard_prog = 0, comp_fb_hard_prog = 0;
    long comp_sc_hard_prog = 0, comp_up_hard_prog = 0;
    double lim_avg_gain = 1.0, lim_min_gain = 1.0;
    double comp_avg_gain = 1.0, comp_min_gain = 1.0;
    double tp_avg_gain = 1.0, tp_min_gain = 1.0;
    double comp_dr_avg_gain = 1.0, comp_dr_min_gain = 1.0;
    double comp_rms_avg_gain = 1.0, comp_rms_min_gain = 1.0;
    double comp_fb_avg_gain = 1.0, comp_fb_min_gain = 1.0;
    double comp_sc_avg_gain = 1.0, comp_sc_min_gain = 1.0;
    double comp_up_avg_gain = 1.0, comp_up_min_gain = 1.0, comp_up_max_gain = 1.0;
    double duck_path_resid = -999.0;   /* [16] 单路径残差（票 #47） */
    int16_t *src_a = NULL, *src_b = NULL, *src_c = NULL;
    float *ref = NULL, *mixbuf = NULL, *mixbuf_r = NULL;
    float *tapbuf = NULL, *aref = NULL;   /* [16] 单路径残差（票 #47） */
    float *loftap = NULL, *hitap = NULL;  /* [20] per-band tap（票 #57） */
    float *loref = NULL, *hiref = NULL;   /* [20] per-band 线性参照 */
    double band_lo_resid = -999.0, band_hi_resid = -999.0, band_allpass_resid = -999.0;
    int16_t *pcm = NULL;
    char path[512];
    limiter_cfg_t lim;
    comp_soft_cfg_t comp;
    comp_soft_cfg_t comp_dr, comp_rms, comp_fb, comp_sc, comp_up;
    truepeak_cfg_t tplim;
    pan_cfg_t pan_a, pan_b, pan_c;
    ms_cfg_t ms;
    mband_cfg_t mb;
    algo_t algos[23];

#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
#endif

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--help") || !strcmp(argv[i], "-h")) {
            print_usage(argv[0]);
            return 0;
        } else if (!strcmp(argv[i], "--rate") && i + 1 < argc) {
            fs = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--sec") && i + 1 < argc) {
            seconds = atof(argv[++i]);
        } else if (!strcmp(argv[i], "--outdir") && i + 1 < argc) {
            outdir = argv[++i];
        } else if (!strcmp(argv[i], "--match") && i + 1 < argc) {
            match_db = atof(argv[++i]);
            match_on = 1;
        } else if (!strcmp(argv[i], "--no-match")) {
            match_on = 0;
        } else if (!strcmp(argv[i], "--stereo")) {
            prog_nch = 2;
        } else if (!strcmp(argv[i], "--stereo-width") && i + 1 < argc) {
            stereo_width = atof(argv[++i]);
            prog_nch = 2;
        } else if (!strcmp(argv[i], "--snapshot")) {
            snapshot = 1;
        } else if (argv[i][0] != '-') {
            if (!in1) in1 = argv[i];
            else if (!in2) in2 = argv[i];
        }
    }

    if (fs < 8000 || fs > 192000) { fprintf(stderr, "采样率不合法\n"); return 1; }
    if (seconds < 0.5 || seconds > 600.0) { fprintf(stderr, "时长不合法\n"); return 1; }
    if (stereo_width < 0.0 || stereo_width > 4.0) {
        fprintf(stderr, "立体声宽度系数不合法（0 ~ 4）\n");
        return 1;
    }
    if (in1 && !in2) {
        fprintf(stderr, "需要两路 WAV；或都不给，使用合成素材\n");
        return 1;
    }

    MAKE_DIR(outdir);

    /* ---- 素材 ---- */
    if (in1 && in2) {
        wav_t wa, wb;
        if (wav_read_mono(in1, &wa) != 0) return 1;
        if (wav_read_mono(in2, &wb) != 0) { free(wa.pcm); return 1; }
        if (wa.rate != wb.rate) {
            fprintf(stderr, "两路采样率不同（%d / %d），请先重采样\n", wa.rate, wb.rate);
            free(wa.pcm); free(wb.pcm);
            return 1;
        }
        fs = wa.rate;
        n = wa.n < wb.n ? wa.n : wb.n;
        src_a = wa.pcm;
        src_b = wb.pcm;
        printf("素材: %s + %s（%d Hz, %.2f s, 取较短长度）\n",
               in1, in2, fs, (double)n / fs);
    } else {
        float *fa, *fb;
        n = (int)(seconds * fs);
        src_a = (int16_t *)malloc((size_t)n * sizeof(int16_t));
        src_b = (int16_t *)malloc((size_t)n * sizeof(int16_t));
        fa = (float *)malloc((size_t)n * sizeof(float));
        fb = (float *)malloc((size_t)n * sizeof(float));
        if (!src_a || !src_b || !fa || !fb) { fprintf(stderr, "内存不足\n"); return 1; }

        synth_voice(fa, n, fs);
        synth_pad(fb, n, fs);
        /* 每路各自满而不削，叠加后自然过载（约 +4~5 dBFS），
         * 这是真实混音里最常见的"总线推爆"场景。 */
        normalize_peak(fa, n, 0.95);
        normalize_peak(fb, n, 0.95);

        if (prog_nch == 2) {
            /* 立体声节目（口径 4，票 #52）：两路输入平面改为节目的 L/R。
             * L = 两个源的和（即单声道路径上的 a+b），R = L 的去相关副本。
             * 去相关是线性运算，所以「逐源去相关再相加」与「对和做一遍」
             * 逐位相同；这里直接对和做，少两份临时缓冲。
             * 节目对按同一因子归一，否则 L/R 能量比会被归一化吃掉。 */
            float *l, *r;
            double pk, pk_r;

            /* 源的和放进 L 缓冲。这里让 mono 与 l 别名是安全的：第一轮只做
             * l[i] = mono[i]（自赋值），之后不再读 mono；M/S 一轮只读写 l/r。
             * 若以后要在这两步之间插新的 mono 读取，必须先拆开两个缓冲。 */
            l = (float *)malloc((size_t)n * sizeof(float));
            r = (float *)malloc((size_t)n * sizeof(float));
            if (!l || !r) { fprintf(stderr, "内存不足\n"); free(l); free(r); return 1; }

            for (i = 0; i < n; i++) l[i] = fa[i] + fb[i];
            stereo_pair(l, l, r, n, fs, stereo_width);

            pk   = buf_peak(l, n);
            pk_r = buf_peak(r, n);
            if (pk_r > pk) pk = pk_r;
            if (pk > 1e-9) {
                float g = (float)(0.95 / pk);
                buf_scale(l, n, g);
                buf_scale(r, n, g);
            }

            for (i = 0; i < n; i++) {
                src_a[i] = to_pcm16(l[i]);
                src_b[i] = to_pcm16(r[i]);
            }

            join_path(path, sizeof(path), outdir, "00_src_lr.wav");
            wav_write_stereo(path, l, r, n, fs);

            printf("素材: 合成（立体声 L/R, %d Hz, %.1f s, 宽度系数 %.2f）\n",
                   fs, seconds, stereo_width);
            printf("      微延时 %.1f ms + 慢读 %.4f（%+.1f 音分）\n",
                   STEREO_DELAY_MS, STEREO_RATIO,
                   1200.0 * log((double)STEREO_RATIO) / log(2.0));
            stereo_stats("节目", l, r, n);
            free(l); free(r);
        } else {
            for (i = 0; i < n; i++) {
                src_a[i] = to_pcm16(fa[i]);
                src_b[i] = to_pcm16(fb[i]);
            }

            join_path(path, sizeof(path), outdir, "00_src_a.wav");
            wav_write_mono(path, src_a, n, fs);
            join_path(path, sizeof(path), outdir, "00_src_b.wav");
            wav_write_mono(path, src_b, n, fs);

            printf("素材: 合成（2 路, %d Hz, %.1f s）\n", fs, seconds);
            printf("      A 峰值 %.2f  B 峰值 %.2f  叠加峰值 %.2f（%+.1f dBFS）\n",
                   buf_peak(fa, n), buf_peak(fb, n),
                   buf_peak_sum(fa, fb, n), to_db(buf_peak_sum(fa, fb, n)));
        }
        free(fa); free(fb);
    }

    printf("响度对齐: %s", match_on ? "开启" : "关闭");
    if (match_on) printf("（目标 %.0f dBFS，只衰减不提升）", match_db);
    printf("\n输出目录: %s\n\n", outdir);

    /* ---- 公共缓冲 ---- */
    ref    = (float *)malloc((size_t)n * sizeof(float));
    mixbuf = (float *)malloc((size_t)n * sizeof(float));
    mixbuf_r = (float *)malloc((size_t)n * sizeof(float));
    pcm    = (int16_t *)malloc((size_t)n * sizeof(int16_t));
    tapbuf = (float *)malloc((size_t)n * sizeof(float));   /* [16] 闪避路径 a·g */
    aref   = (float *)malloc((size_t)n * sizeof(float));   /* 单路径残差的参照 a */
    loftap = (float *)malloc((size_t)n * sizeof(float));   /* [20] 低频段 tap */
    hitap  = (float *)malloc((size_t)n * sizeof(float));   /* [20] 高频段 tap */
    loref  = (float *)malloc((size_t)n * sizeof(float));   /* [20] 低频段线性参照 */
    hiref  = (float *)malloc((size_t)n * sizeof(float));   /* [20] 高频段线性参照 */
    if (!ref || !mixbuf || !mixbuf_r || !pcm || !tapbuf || !aref ||
        !loftap || !hitap || !loref || !hiref) {
        fprintf(stderr, "内存不足\n");
        return 1;
    }

    /* 第三路输入（[21]，nin=3）：取 M = (a+b)/2 的 int16 量化值。
     * 实数域上 (a+b+c)/3 = (a+b)/2，故 [21] 在节目素材上退化为 [2]
     * （§2.9.5）——验签价值在 nin=3 的调用路径，不在行为不同。 */
    src_c = (int16_t *)malloc((size_t)n * sizeof(int16_t));
    if (!src_c) { fprintf(stderr, "内存不足\n"); return 1; }
    for (i = 0; i < n; i++)
        src_c[i] = (int16_t)(((int32_t)src_a[i] + (int32_t)src_b[i]) / 2);

    for (i = 0; i < n; i++)
        ref[i] = (float)((int32_t)src_a[i] + (int32_t)src_b[i]) / 32768.0f;

    /* ---- 算法表 ---- */
    memset(&lim, 0, sizeof(lim));
    lim.ceiling = 0.891251f;   /* -1 dBFS */
    lim.look_ms = 5.0f;
    lim.atk_ms  = 1.0f;
    lim.rel_ms  = 80.0f;
    lim.pregain = 0.70710678f; /* 1/sqrt(2) */
    lim.fs      = fs;

    memset(&comp, 0, sizeof(comp));
    comp.threshold_db = -18.0f;   /* 对齐仓库响度锚点 */
    comp.ratio        = 4.0f;
    comp.knee_db      = 6.0f;
    comp.atk_ms       = 10.0f;
    comp.rel_ms       = 100.0f;
    comp.pregain      = 1.0f;
    comp.fs           = fs;

    /* 三变体参数骨架沿 [8]，差异只在检测器/拓扑（条款票 #23） */
    memset(&comp_dr, 0, sizeof(comp_dr));
    comp_dr.threshold_db = -18.0f;
    comp_dr.ratio        = 4.0f;
    comp_dr.knee_db      = 6.0f;
    comp_dr.atk_ms       = 10.0f;   /* 骨架保留：decoupled 无独立起控系数 */
    comp_dr.rel_ms       = 100.0f;   /* = τR 快释放；τA=500ms 在实现内定死 */
    comp_dr.pregain      = 1.0f;
    comp_dr.fs           = fs;

    memset(&comp_rms, 0, sizeof(comp_rms));
    comp_rms.threshold_db = -18.0f;
    comp_rms.ratio        = 4.0f;
    comp_rms.knee_db      = 6.0f;
    comp_rms.atk_ms       = 10.0f;
    comp_rms.rel_ms       = 100.0f;
    comp_rms.pregain      = 1.0f;
    comp_rms.fs           = fs;   /* M=10ms 在实现内按 fs 换算 */

    memset(&comp_fb, 0, sizeof(comp_fb));
    comp_fb.threshold_db = -18.0f;
    comp_fb.ratio        = 4.0f;
    comp_fb.knee_db      = 0.0f;   /* 硬拐点：原文形式优先（票 #23） */
    comp_fb.atk_ms       = 0.0f;   /* attack=0：拓扑固有，无起释时间 */
    comp_fb.rel_ms       = 100.0f;
    comp_fb.pregain      = 1.0f;
    comp_fb.fs           = fs;

    /* [16] 侧链 ducking / [17] Upward：参数骨架全沿 [8]（条款票 #43） */
    memset(&comp_sc, 0, sizeof(comp_sc));
    comp_sc.threshold_db = -18.0f;
    comp_sc.ratio        = 4.0f;
    comp_sc.knee_db      = 6.0f;
    comp_sc.atk_ms       = 10.0f;
    comp_sc.rel_ms       = 100.0f;
    comp_sc.pregain      = 1.0f;
    comp_sc.fs           = fs;
    /* §2.8 的 [16] 判据用单路径残差（票 #47）：只量被闪避的 a 路径。
     * 现行 out vs a+b 口径的读数由「b 相对 a 的电平」决定而不由算法决定，
     * 四类输入跨度 35.9 dB 且会因 [16] 几乎不动作而退化通过。 */
    comp_sc.tap          = tapbuf;

    memset(&comp_up, 0, sizeof(comp_up));
    comp_up.threshold_db = -18.0f;
    comp_up.ratio        = 4.0f;
    comp_up.knee_db      = 6.0f;
    comp_up.atk_ms       = 10.0f;
    comp_up.rel_ms       = 100.0f;   /* 不设提升上限：代价以 gain_max 呈现 */
    comp_up.pregain      = 1.0f;
    comp_up.fs           = fs;

    memset(&tplim, 0, sizeof(tplim));
    tplim.ceiling = 0.891251f;   /* −1 dBTP（EBU R128 §m 上限） */
    tplim.look_ms = 5.0f;
    tplim.atk_ms  = 1.0f;
    tplim.rel_ms  = 80.0f;
    tplim.pregain = 0.70710678f; /* 1/sqrt(2) */
    tplim.fs      = fs;

    algos[0].name = "线性相加 + 饱和";        algos[0].file = "01_sum_clip.wav";
    algos[0].fn = mix_audio_simple;          algos[0].ctx = NULL;
    algos[1].name = "平均 1/2";               algos[1].file = "02_average.wav";
    algos[1].fn = mix_audio_average;          algos[1].ctx = NULL;
    algos[2].name = "防削波 a+b-ab/M";        algos[2].file = "03_noclip.wav";
    algos[2].fn = mix_audio_no_clipping;      algos[2].ctx = NULL;
    algos[3].name = "contra (a^2+b^2)/(a+b)"; algos[3].file = "04_contra.wav";
    algos[3].fn = mix_audio_your_formula;     algos[3].ctx = NULL;
    algos[4].name = "tanh 软饱和";            algos[4].file = "05_tanh_sat.wav";
    algos[4].fn = mix_audio_tanh_sat;         algos[4].ctx = NULL;
    algos[5].name = "三次软削波 x-x^3/3";     algos[5].file = "06_cubic_soft.wav";
    algos[5].fn = mix_audio_cubic_soft;     algos[5].ctx = NULL;
    algos[6].name = "float + 前瞻限幅";       algos[6].file = "07_float_limiter.wav";
    algos[6].fn = mix_float_limiter;          algos[6].ctx = &lim;
    algos[7].name = "softknee 压缩器";        algos[7].file = "08_softknee.wav";
    algos[7].fn = mix_soft_knee;              algos[7].ctx = &comp;
    algos[8].name = "truepeak 前瞻限幅";      algos[8].file = "09_truepeak.wav";
    algos[8].fn = mix_truepeak_limiter;       algos[8].ctx = &tplim;
    algos[9].name = "μ 律对照 (mu=255)";      algos[9].file = "10_mulaw.wav";
    algos[9].fn = mix_audio_mulaw;           algos[9].ctx = NULL;
    algos[10].name = "A 律对照 (A=87.6)";     algos[10].file = "11_alaw.wav";
    algos[10].fn = mix_audio_alaw;           algos[10].ctx = NULL;
    algos[11].name = "arctan 软削波";         algos[11].file = "12_arctan.wav";
    algos[11].fn = mix_audio_arctan;         algos[11].ctx = NULL;
    algos[12].name = "双释放压缩器";          algos[12].file = "13_dual_release.wav";
    algos[12].fn = mix_comp_dual_release;    algos[12].ctx = &comp_dr;
    algos[13].name = "RMS 侧链压缩器";        algos[13].file = "14_rms_detect.wav";
    algos[13].fn = mix_comp_rms_detect;      algos[13].ctx = &comp_rms;
    algos[14].name = "反馈型压缩器";          algos[14].file = "15_feedback_comp.wav";
    algos[14].fn = mix_comp_feedback;        algos[14].ctx = &comp_fb;
    algos[15].name = "侧链 ducking 压缩器";   algos[15].file = "16_sidechain_ducking.wav";
    algos[15].fn = mix_comp_sidechain_duck;  algos[15].ctx = &comp_sc;
    algos[16].name = "Upward 压缩器";         algos[16].file = "17_upward.wav";
    algos[16].fn = mix_comp_upward;          algos[16].ctx = &comp_up;

    /* ---- 第五批六链（票 #57）：登记表 §6.18–§6.21 ---- */
    memset(&pan_a, 0, sizeof(pan_a));
    pan_a.law = PAN_LAW_LINEAR;
    pan_a.position = 0.5;                 /* 口径 12：±0.5 */
    memset(&pan_b, 0, sizeof(pan_b));
    pan_b.law = PAN_LAW_EQUAL;
    pan_b.position = 0.5;
    memset(&pan_c, 0, sizeof(pan_c));
    pan_c.law = PAN_LAW_COMPRO;
    pan_c.position = 0.5;

    memset(&ms, 0, sizeof(ms));
    ms.width = 1.5;                       /* 口径 12：k=1.5 */

    memset(&mb, 0, sizeof(mb));
    mb.fc = 200.0;                        /* 口径 12：交叉 200 Hz */
    mb.fs = fs;
    /* per-band tap 必须在双音测试前用掉（同 [16] 的 tapbuf 惯例） */
    mb.lo_tap = loftap;
    mb.hi_tap = hitap;

    algos[17].name = "pan 线性 [18a]";        algos[17].file = "18a_pan_linear.wav";
    algos[17].fn = mix_pan_law;              algos[17].ctx = &pan_a;
    algos[18].name = "pan 等功率 [18b]";      algos[18].file = "18b_pan_equal.wav";
    algos[18].fn = mix_pan_law;              algos[18].ctx = &pan_b;
    algos[19].name = "pan 折中 -4.5 [18c]";   algos[19].file = "18c_pan_compro.wav";
    algos[19].fn = mix_pan_law;              algos[19].ctx = &pan_c;
    algos[20].name = "M-S 宽度 [19]";         algos[20].file = "19_ms_width.wav";
    algos[20].fn = mix_ms_width;             algos[20].ctx = &ms;
    algos[21].name = "2 段 LR4 @200Hz [20]";  algos[21].file = "20_band_lr4.wav";
    algos[21].fn = mix_band_lr4;             algos[21].ctx = &mb;
    algos[22].name = "3 路平均 [21]";         algos[22].file = "21_nway3.wav";
    algos[22].fn = mix_nway_average;         algos[22].ctx = NULL;
    nalgo = 23;

    /* 旧 17 条全部 nin=2 / nch_out=1：单声道冻结（口径 3，票 #51）。
     * nch_out 是**链路自身产出的声道数**，不是节目声道数。
     * 第五批六链：pan 三律与 M-S 出立体声（nch_out=2）；LR4 与 3 路平均是
     * 单声道维度的事（nch_out=1），3 路平均声明 nin=3（验签名，口径 1）。 */
    for (i = 0; i < 17; i++) {
        algos[i].nin = 2;
        algos[i].nch_out = 1;
    }
    for (i = 17; i < 20; i++) { algos[i].nin = 2; algos[i].nch_out = 2; }  /* pan */
    algos[20].nin = 2; algos[20].nch_out = 2;                              /* M-S */
    algos[21].nin = 2; algos[21].nch_out = 1;                              /* LR4 */
    algos[22].nin = 3; algos[22].nch_out = 1;                              /* 3 路 */

    /* ---- 逐条链路：处理 -> 响度对齐 -> 度量 -> 写 WAV ----
     * 平面视图（口径 2）：in 是 N 路输入平面，out 是 nch 路输出平面，均非交错。
     * 节目声道数 prog_nch 是本轮的“要几声道”；链路声道数少于它时走 mono 适配层
     * 扇出（口径 3）。旧 17 条两者都是 1，直接调，指标与写出路径不变。 */
    for (i = 0; i < nalgo; i++) {
        const int16_t *inv[3];
        float *outv[2];
        long clamped;
        double rms;
        float g = 1.0f;
        int k;

        inv[0] = src_a;  inv[1] = src_b;  inv[2] = src_c;   /* nin=3 的链路才读 in[2] */
        outv[0] = mixbuf; outv[1] = mixbuf_r;

        if (algos[i].nch_out < prog_nch) {
            /* mono 链路扇出到节目声道数（口径 3） */
            clamped = mix_mono_adapt(algos[i].fn, inv, algos[i].nin, outv,
                                     prog_nch, n, algos[i].ctx);
        } else {
            clamped = algos[i].fn(inv, algos[i].nin, outv, algos[i].nch_out,
                                  n, algos[i].ctx);
        }
        rms = buf_rms_n(RO_PLANES(outv), algos[i].nch_out, n);

        if (match_on && rms > 1e-9) {
            g = (float)(pow(10.0, match_db / 20.0) / rms);
            if (g > 1.0f) g = 1.0f;          /* 只衰减，避免重新削波 */
        }
        /* 响度对齐按声道 0 的 RMS 算（单声道口径）；立体声的能量和口径见 #53 */
        if (g != 1.0f) {
            buf_scale(mixbuf, n, g);
            if (prog_nch == 2) buf_scale(mixbuf_r, n, g);
        }

        algos[i].match_db = 20.0 * log10((double)g);
        measure_n(RO_PLANES(outv), algos[i].nch_out, ref, n, &algos[i].prog);
        algos[i].prog.clamped  = clamped;
        algos[i].prog.shape_db = resid_shape_n(RO_PLANES(outv), algos[i].nch_out,
                                              ref, n, fs / 100);
        /* dBTP 取各声道最大值（§4.2） */
        {
            int c;
            double tp = -999.0;
            for (c = 0; c < algos[i].nch_out; c++) {
                double v = truepeak_dbtp(outv[c], n);
                if (v > tp) tp = v;
            }
            algos[i].prog.dbtp = tp;
        }

        /* 立体声专属列（§4.3）：平衡与宽度直接从节目输出算；
         * 串扰需要单源探针，放到节目统计存走之后（见下）。 */
        if (algos[i].nch_out == 2) {
            double rl = buf_rms(outv[0], n);
            double rr = buf_rms(outv[1], n);
            double smm = 0.0, sss = 0.0;
            int j;

            algos[i].balance_db = (rl > 1e-12 && rr > 1e-12)
                                ? 20.0 * log10(rl / rr) : 0.0;
            for (j = 0; j < n; j++) {
                double mid = 0.5 * ((double)outv[0][j] + (double)outv[1][j]);
                double sid = 0.5 * ((double)outv[0][j] - (double)outv[1][j]);
                smm += mid * mid;
                sss += sid * sid;
            }
            algos[i].width_db = (smm > 1e-12)
                              ? 10.0 * log10((sss > 1e-12 ? sss : 1e-12) / smm)
                              : -999.0;
        } else {
            algos[i].balance_db = NAN;
            algos[i].xtalk_db   = NAN;
            algos[i].width_db   = NAN;
        }

        join_path(path, sizeof(path), outdir, algos[i].file);
        /* WAV 格式跟**链路**的 nch_out 走，不跟 prog_nch 走（票 #51 点 3：
         * mono 链路仍写单声道文件，听感包工具链不用改）。 */
        if (algos[i].nch_out == 2) {
            wav_write_stereo(path, mixbuf, mixbuf_r, n, fs);
        } else {
            for (k = 0; k < n; k++) pcm[k] = to_pcm16(mixbuf[k]);
            wav_write_mono(path, pcm, n, fs);
        }
    }

    /* 保存节目素材的限幅器/压缩器统计，避免被后面的双音测试覆盖 */
    lim_hard_prog   = lim.hard_clips;
    lim_avg_gain    = lim.gain_sum;
    lim_min_gain    = lim.gain_min;
    comp_hard_prog  = comp.hard_clips;
    comp_avg_gain   = comp.gain_sum;
    comp_min_gain   = comp.gain_min;
    tp_hard_prog    = tplim.hard_clips;
    tp_avg_gain     = tplim.gain_sum;
    tp_min_gain     = tplim.gain_min;
    comp_dr_hard_prog = comp_dr.hard_clips;
    comp_dr_avg_gain  = comp_dr.gain_sum;
    comp_dr_min_gain  = comp_dr.gain_min;
    comp_rms_hard_prog = comp_rms.hard_clips;
    comp_rms_avg_gain  = comp_rms.gain_sum;
    comp_rms_min_gain  = comp_rms.gain_min;
    comp_fb_hard_prog = comp_fb.hard_clips;
    comp_fb_avg_gain  = comp_fb.gain_sum;
    comp_fb_min_gain  = comp_fb.gain_min;
    comp_sc_hard_prog = comp_sc.hard_clips;
    comp_sc_avg_gain  = comp_sc.gain_sum;
    comp_sc_min_gain  = comp_sc.gain_min;
    comp_up_hard_prog = comp_up.hard_clips;
    comp_up_avg_gain  = comp_up.gain_sum;
    comp_up_min_gain  = comp_up.gain_min;
    comp_up_max_gain  = comp_up.gain_max;   /* 最大提升量（§2.8 必报项） */

    /* §2.8 的 [16] 单路径残差（票 #47）：闪避路径 a·g 对参照 a 的残差。
     * 必须在节目素材上算（tap 里是上面逐条链路的最后一次写入），且要在
     * 双音测试前把 tap 关掉——双音的 tn 可以大于 n，会越界写 tapbuf。 */
    for (i = 0; i < n; i++) aref[i] = (float)src_a[i] / 32768.0f * comp_sc.pregain;
    duck_path_resid = resid_shape_n(RO_PLANES(&tapbuf), 1, aref, n, fs / 100);
    comp_sc.tap = NULL;

    /* ---- [20] per-band 残差（§2.9.4）----
     * LR4 求和是**全通**（幅度 1、相位随频变），所以残差必须在**段内**量：
     * 每段 tanh 输出对**该段的线性信号**。拿求和信号跟输入比会把相位漂移
     * 当成失真。
     * 必须在双音测试前算——mb.lo_tap/hi_tap 会被双音复用覆盖。 */
    {
        mband_coef_t bc;

        mband_lr4_coef(&bc, mb.fc, fs);
        for (i = 0; i < n; i++)
            mixbuf[i] = (float)(((double)src_a[i] + (double)src_b[i]) / 2.0 / 32768.0);
        mband_lr4_split(&bc, mixbuf, loref, hiref, n);
        band_lo_resid = resid_shape_n(RO_PLANES(&loftap), 1, loref, n, fs / 100);
        band_hi_resid = resid_shape_n(RO_PLANES(&hitap), 1, hiref, n, fs / 100);

        /* 全通底噪：线性 LR4 求和（lo+hi）vs 单声道输入。
         * **只报不判**——全通只保幅度不保相位，这个残差必然很大，是 LR4 的
         * 数学性质不是实现缺陷（§2.9.4）。 */
        for (i = 0; i < n; i++) mixbuf_r[i] = (float)src_a[i] / 32768.0f;
        for (i = 0; i < n; i++) mixbuf[i] = loref[i] + hiref[i];
        band_allpass_resid = resid_shape_n(RO_PLANES(&mixbuf), 1, mixbuf_r, n, fs / 100);
    }
    mb.lo_tap = NULL;
    mb.hi_tap = NULL;

    /* ---- 立体声专属列：串扰（单源探针，§4.3）----
     * 只给源 a（in[1] 全零），串扰 = 20·log10(小声道的 RMS / 大声道的 RMS) ≤ 0。
     * 程序级拆不开两个源，算不出渗漏。
     * **必须在节目统计存走之后跑**：它复用 ctx，会覆盖 gain_sum/gain_min 等。 */
    {
        int16_t *zero = (int16_t *)calloc((size_t)n, sizeof(int16_t));

        if (zero) {
            for (i = 0; i < nalgo; i++) {
                const int16_t *pinv[2];
                float *poutv[2];
                double rl, rr, hi, lo2;

                if (algos[i].nch_out != 2) continue;

                pinv[0] = src_a; pinv[1] = zero;
                poutv[0] = mixbuf; poutv[1] = mixbuf_r;
                algos[i].fn(pinv, algos[i].nin, poutv, 2, n, algos[i].ctx);

                rl = buf_rms(poutv[0], n);
                rr = buf_rms(poutv[1], n);
                hi  = (rl > rr) ? rl : rr;
                lo2 = (rl > rr) ? rr : rl;
                /* 完全隔离时小声道为 0 → 记 -999（表格印 -inf） */
                algos[i].xtalk_db = (hi > 1e-12 && lo2 > 1e-12)
                                  ? 20.0 * log10(lo2 / hi) : -999.0;
            }
            free(zero);
        }
    }

    /* ---- 过载双音测试：单音 0 dBFS，合成峰值 +6 dBFS ---- */
    {
        int tn = fs;                 /* 1 秒足够 */
        int16_t *ta = (int16_t *)malloc((size_t)tn * sizeof(int16_t));
        int16_t *tb = (int16_t *)malloc((size_t)tn * sizeof(int16_t));
        int16_t *tb_inv = (int16_t *)malloc((size_t)tn * sizeof(int16_t));
        int16_t *tc = (int16_t *)malloc((size_t)tn * sizeof(int16_t));
        float *tref = (float *)malloc((size_t)tn * sizeof(float));
        float *tout = (float *)malloc((size_t)tn * sizeof(float));
        float *tout_r = (float *)malloc((size_t)tn * sizeof(float));

        if (ta && tb && tb_inv && tc && tref && tout && tout_r) {
            int k, j;

            make_two_tone(ta, tb, tn, fs, 0.0, 0);
            /* 立体声链用的第二路取反（口径 9，票 #52）：S 被拉满、M 不归零。
             * |tb| ≤ 32767，所以取反不会溢出 int16。 */
            for (j = 0; j < tn; j++) tb_inv[j] = (int16_t)(-tb[j]);
            /* [21] 的第三路（同节目素材口径）：c = (a+b)/2 的 int16 量化值 */
            for (j = 0; j < tn; j++)
                tc[j] = (int16_t)(((int32_t)ta[j] + (int32_t)tb[j]) / 2);

            for (k = 0; k < nalgo; k++) {
                metrics_t m;
                const int16_t *tinv[3];
                float *toutv[2];

                /* 口径 9：立体声链用 R 取反的双音，单声道链沿用同相双音
                 * ——旧 17 条的双音数字因此逐位不变。 */
                tinv[0] = ta;
                tinv[1] = (algos[k].nch_out == 2) ? tb_inv : tb;
                /* [21] 声明 nin=3，会读 in[2]：双音下第三路同样取 M=(L+R)/2。
                 * 数组必须是 3 个元素，否则读越界（ASan 抓过）。 */
                tinv[2] = tc;
                toutv[0] = tout; toutv[1] = tout_r;

                /* 参照跟着实际输入走，否则立体声链的残差量的是别的信号 */
                for (j = 0; j < tn; j++)
                    tref[j] = (float)((int32_t)tinv[0][j] + (int32_t)tinv[1][j]) / 32768.0f;

                if (algos[k].nch_out < prog_nch) {
                    mix_mono_adapt(algos[k].fn, tinv, algos[k].nin, toutv,
                                   prog_nch, tn, algos[k].ctx);
                } else {
                    algos[k].fn(tinv, algos[k].nin, toutv, algos[k].nch_out,
                                tn, algos[k].ctx);
                }
                /* 指标取声道 0；立体声判读列（L/R 平衡、串扰、宽度）见 #53 */
                measure_n(RO_PLANES(toutv), algos[k].nch_out, tref, tn, &m);
                algos[k].imd_db = m.resid_db;
            }
        }
        free(ta); free(tb); free(tb_inv); free(tc);
        free(tref); free(tout); free(tout_r);
    }

    /* ---- 快照锁（口径 10）：全表指标按机器可读格式落盘 ---- */
    if (snapshot) {
        char spath[512];
        FILE *fp;

        join_path(spath, sizeof(spath), outdir, "snapshot.tsv");
        fp = fopen(spath, "w");
        if (!fp) {
            fprintf(stderr, "无法写入快照 %s\n", spath);
            return 1;
        }
        /* 表头以 # 起头，列序即表格列序；残差 -inf 记 -999（同 to_db 约定）。 */
        fprintf(fp, "# name\tpeak_db\trms_db\tcrest\tclamped\tmatch_db\tdbtp\tshape_db\timd_db\n");
        for (i = 0; i < nalgo; i++)
            fprintf(fp, "%s\t%.6f\t%.6f\t%.6f\t%ld\t%.6f\t%.6f\t%.6f\t%.6f\n",
                    algos[i].name,
                    to_db(algos[i].prog.peak),
                    to_db(algos[i].prog.rms),
                    algos[i].prog.crest,
                    algos[i].prog.clamped,
                    algos[i].match_db,
                    algos[i].prog.dbtp,
                    algos[i].prog.shape_db,
                    algos[i].imd_db);
        fclose(fp);
        printf("快照: %s\n", spath);
    }

    /* ---- 输出表格 ----
     * 名称列 23 宽：最长链路名 `contra (a^2+b^2)/(a+b)` 正好 22 列，
     * 再窄的话紧跟其后的「通道」列会与名称粘连。 */
    print_padded("方案", 23);
    print_padded("通道", 8);
    print_right("峰值dBFS", 9);
    print_right("RMSdBFS", 8);
    print_right("波峰因数", 9);
    print_right("钳位", 9);
    print_right("匹配增益", 9);
    print_right("dBTP", 9);
    print_right("波形残差dB", 12);
    print_right("互调残差dB", 12);
    print_right("平衡dB", 9);
    print_right("串扰dB", 9);
    print_right("宽度dB", 9);
    putchar('\n');
    printf("------------------------------------------------------------------------------------------------------------"
           "-----------------------\n");
    for (i = 0; i < nalgo; i++) {
        char s1[32], s2[32];
        fmt_db(s1, sizeof(s1), algos[i].prog.shape_db);
        fmt_db(s2, sizeof(s2), algos[i].imd_db);

        print_padded(algos[i].name, 23);
        print_padded(algos[i].nch_out == 2 ? "stereo" : "mono", 8);
        printf("%9.1f%8.1f%9.1f%9ld%9.1f%9.1f%12s%12s",
               to_db(algos[i].prog.peak),
               to_db(algos[i].prog.rms),
               algos[i].prog.crest,
               algos[i].prog.clamped,
               algos[i].match_db,
               algos[i].prog.dbtp,
               s1, s2);
        /* 立体声三列（§4.3）：mono 链印 `—`（扇出得到的 L==R 不是测量值） */
        if (algos[i].nch_out == 2) {
            printf("%9.1f%9.1f%9.1f\n",
                   algos[i].balance_db, algos[i].xtalk_db, algos[i].width_db);
        } else {
            print_right("—", 9);
            print_right("—", 9);
            print_right("—", 9);
            putchar('\n');
        }
    }
    printf("------------------------------------------------------------------------------------------------------------"
           "-----------------------\n");
    printf("限幅器: 平均增益 %.1f dB, 最小增益 %.1f dB, 安全钳位 %ld, 前瞻 %.1f ms, 起控 %.1f ms, 释放 %.0f ms\n",
           to_db(lim_avg_gain), to_db(lim_min_gain), lim_hard_prog,
           lim.look_ms, lim.atk_ms, lim.rel_ms);
    printf("压缩器: 平均增益 %.1f dB, 最小增益 %.1f dB（最大衰减 %.1f dB）, 安全钳位 %ld, T=%.0f dBFS, R=%.0f:1, W=%.0f dB, 起控 %.0f ms, 释放 %.0f ms\n",
           to_db(comp_avg_gain), to_db(comp_min_gain), -to_db(comp_min_gain),
           comp_hard_prog, comp.threshold_db, comp.ratio, comp.knee_db,
           comp.atk_ms, comp.rel_ms);
    printf("双释放压缩器: 平均增益 %.1f dB, 最小增益 %.1f dB（最大衰减 %.1f dB）, 安全钳位 %ld, T=%.0f dBFS, R=%.0f:1, W=%.0f dB, 快释放 %.0f ms, 慢平均 500 ms\n",
           to_db(comp_dr_avg_gain), to_db(comp_dr_min_gain), -to_db(comp_dr_min_gain),
           comp_dr_hard_prog, comp_dr.threshold_db, comp_dr.ratio, comp_dr.knee_db,
           comp_dr.rel_ms);
    printf("RMS 侧链压缩器: 平均增益 %.1f dB, 最小增益 %.1f dB（最大衰减 %.1f dB）, 安全钳位 %ld, T=%.0f dBFS, R=%.0f:1, W=%.0f dB, 窗 10 ms, 起控 %.0f ms, 释放 %.0f ms\n",
           to_db(comp_rms_avg_gain), to_db(comp_rms_min_gain), -to_db(comp_rms_min_gain),
           comp_rms_hard_prog, comp_rms.threshold_db, comp_rms.ratio, comp_rms.knee_db,
           comp_rms.atk_ms, comp_rms.rel_ms);
    printf("反馈型压缩器: 平均增益 %.1f dB, 最小增益 %.1f dB（最大衰减 %.1f dB）, 安全钳位 %ld, T=%.0f dBFS, R=%.0f:1, 硬拐点, 释放 %.0f ms\n",
           to_db(comp_fb_avg_gain), to_db(comp_fb_min_gain), -to_db(comp_fb_min_gain),
           comp_fb_hard_prog, comp_fb.threshold_db, comp_fb.ratio, comp_fb.rel_ms);
    printf("侧链 ducking 压缩器: 平均增益 %.1f dB, 最小增益 %.1f dB（最大衰减 %.1f dB）, 安全钳位 %ld, T=%.0f dBFS, R=%.0f:1, W=%.0f dB, 起控 %.0f ms, 释放 %.0f ms\n",
           to_db(comp_sc_avg_gain), to_db(comp_sc_min_gain), -to_db(comp_sc_min_gain),
           comp_sc_hard_prog, comp_sc.threshold_db, comp_sc.ratio, comp_sc.knee_db,
           comp_sc.atk_ms, comp_sc.rel_ms);
    printf("Upward 压缩器: 平均增益 %.1f dB, 最大提升 %.1f dB, 最小增益 %.1f dB, 安全钳位 %ld, T=%.0f dBFS, R=%.0f:1, W=%.0f dB, 起控 %.0f ms, 释放 %.0f ms\n",
           to_db(comp_up_avg_gain), to_db(comp_up_max_gain), to_db(comp_up_min_gain),
           comp_up_hard_prog, comp_up.threshold_db, comp_up.ratio, comp_up.knee_db,
           comp_up.atk_ms, comp_up.rel_ms);
    {
        char s[32];
        fmt_db(s, sizeof(s), duck_path_resid);
        printf("侧链 ducking 单路径残差: %s dB（闪避路径 a·g 对参照 a；§2.8 的 [16] 判据口径，票 #47）\n", s);
    }
    {
        char s1[32], s2[32], s3[32];
        fmt_db(s1, sizeof(s1), band_lo_resid);
        fmt_db(s2, sizeof(s2), band_hi_resid);
        fmt_db(s3, sizeof(s3), band_allpass_resid);
        printf("[20] 2 段 LR4 per-band 残差: 低频 %s dB, 高频 %s dB（各段 tanh 输出对*该段*的线性信号；§2.9.4 判据）\n",
               s1, s2);
        printf("[20] 分频求和全通底噪: %s dB（线性 LR4 求和 vs 单声道输入；**只报不判**——全通保幅度不保相位，\n"
               "     这是 LR4 的数学性质而非实现缺陷，Linkwitz 1976 p. 7）\n", s3);
    }
    printf("真峰值限幅器: 平均增益 %.1f dB, 最小增益 %.1f dB, 安全钳位 %ld, 前瞻 %.1f ms, 起控 %.1f ms, 释放 %.0f ms, ceiling %.4f (%.1f dBTP)\n",
           to_db(tp_avg_gain), to_db(tp_min_gain), tp_hard_prog,
           tplim.look_ms, tplim.atk_ms, tplim.rel_ms, tplim.ceiling,
           20.0 * log10((double)tplim.ceiling));

    printf("\n指标说明:\n");
    printf("  匹配增益   = 为对齐响度施加的增益；0 dB 表示该算法本身已低于目标电平。\n");
    printf("  波形残差   = 节目素材上、剥离 10 ms 尺度慢变增益后的残差。只反映波形形状改变，\n");
    printf("               因此限幅器与逐样本公式可以公平比较。-inf 表示完全线性。\n");
    printf("  互调残差   = 1 kHz + 1.5 kHz 各 0 dBFS（合成峰值 +6 dBFS）下的同一指标，不含增益剥离。\n");
    printf("  dBTP       = 真峰值：BS.1770-4 Annex 2 的 4× 过采样 FIR（48 阶 4 相位）检测链测得的\n");
    printf("               样本间峰（重建峰）。满幅正弦若峰恰在采样点上，读数 ≈ 0 dBTP；\n");
    printf("               样本间峰高于采样峰才体现为正读数（欠读界 0.688 dB @4×）。\n");
    printf("  平均法的残差（约 -86 / -95 dB）来自整数除法向零截断，非算法缺陷；\n");
    printf("  改用 (a+b+1)>>1 可消除。\n");
    printf("  限幅器改变的是电平，不是波形：互调残差极低；削波改变的是波形，残差高且不可逆。\n");
    printf("  响度对齐只衰减不提升：高于目标的链路被衰减到目标，两条链都低于目标时保留\n");
    printf("  各自自然电平（两条链门限一致时 WAV 之间的差别才是失真、动态与音色）。\n");
    printf("\n生成的 WAV:\n");
    if (!in1) {
        if (prog_nch == 2) printf("  %s/00_src_lr.wav   节目 L/R（立体声）\n", outdir);
        else               printf("  %s/00_src_a.wav, 00_src_b.wav   两路原始素材\n", outdir);
    }
    for (i = 0; i < nalgo; i++) printf("  %s/%s\n", outdir, algos[i].file);

    free(src_a); free(src_b); free(src_c);
    free(ref); free(mixbuf); free(mixbuf_r); free(pcm);
    free(tapbuf); free(aref);
    free(loftap); free(hitap); free(loref); free(hiref);
    return 0;
}
