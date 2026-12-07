/*
 * mix_api.c — 单声道链路适配层（口径 3，票 #51）
 *
 * 只做输出扇出：链路按自己的声明写 out[0]，再逐位复制到其余声道。不碰输入、
 * 不做增益、不做舍入——恒等性由 tests/invariants.c 的 G 项逐位核对。
 */
#include <string.h>

#include "mix_api.h"

long mix_mono_adapt(mix_fn fn, const int16_t *const *in, int nin,
                    float *const *out, int nch, int n, void *ctx)
{
    long clamped;
    int c;

    if (!fn || !out || !out[0] || nch < 1) return 0;

    /* 链路只认单声道输出：声明 nch=1，写的就是 out[0] */
    clamped = fn(in, nin, out, 1, n, ctx);

    for (c = 1; c < nch; c++)
        if (out[c]) memcpy(out[c], out[0], (size_t)n * sizeof(float));

    return clamped;
}
