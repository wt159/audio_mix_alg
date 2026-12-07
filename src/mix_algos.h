/*
 * mix_algos.h — 逐样本混音公式（被测对象）
 *
 * 统一签名见 mix_api.h：N 路 int16 输入平面 -> nch 路 float 输出平面（未量化），
 * 返回被钳位的样本数；ctx 为各算法可选配置（逐样本公式均不使用）。
 * 本文件里的九条公式都是旧单声道链路：恒 nin=2 / nch_out=1，只读 in[0]/in[1]。
 */
#ifndef MIX_ALGOS_H
#define MIX_ALGOS_H

#include <stdint.h>

#include "mix_api.h"

long mix_audio_simple(const int16_t *const *in, int nin,
                      float *const *outv, int nch, int n, void *ctx);
long mix_audio_average(const int16_t *const *in, int nin,
                       float *const *outv, int nch, int n, void *ctx);
long mix_audio_no_clipping(const int16_t *const *in, int nin,
                           float *const *outv, int nch, int n, void *ctx);
long mix_audio_your_formula(const int16_t *const *in, int nin,
                            float *const *outv, int nch, int n, void *ctx);
long mix_audio_tanh_sat(const int16_t *const *in, int nin,
                        float *const *outv, int nch, int n, void *ctx);
long mix_audio_cubic_soft(const int16_t *const *in, int nin,
                          float *const *outv, int nch, int n, void *ctx);
long mix_audio_mulaw(const int16_t *const *in, int nin,
                      float *const *outv, int nch, int n, void *ctx);
long mix_audio_alaw(const int16_t *const *in, int nin,
                    float *const *outv, int nch, int n, void *ctx);
long mix_audio_arctan(const int16_t *const *in, int nin,
                      float *const *outv, int nch, int n, void *ctx);

#endif
