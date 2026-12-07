/*
 * nway.c — N 路等权平均（第五批 [21]，票 #57）
 *
 * 语义与门槛见 nway.h 与 docs/spec/algo-registry.md §2.9.5。
 */
#include <stdlib.h>
#include <string.h>

#include "nway.h"

long mix_nway_average(const int16_t *const *in, int nin,
                      float *const *out, int nch, int n, void *ctx)
{
    int i;

    (void)nch;
    (void)ctx;

    /* nin < 3 时第三路不存在，不能读 in[2]（越界）。退化输出静音而不是崩。 */
    if (!in || nin < 3 || !out || !out[0]) {
        if (out && out[0] && n > 0) memset(out[0], 0, (size_t)n * sizeof(float));
        return 0;
    }

    for (i = 0; i < n; i++) {
        /* 与 [2] 同口径：整数累加后向零截断 */
        int32_t v = ((int32_t)in[0][i] + (int32_t)in[1][i] + (int32_t)in[2][i]) / 3;

        out[0][i] = (float)v / 32768.0f;
    }
    return 0;
}
