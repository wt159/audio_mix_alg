/*
 * nway.h — N 路等权平均（第五批 [21]，票 #57）
 *
 * 存在理由是**验签名**：`nin = 3` 的调用路径能跑通且不越界（口径 1）。
 * 语义与门槛见 docs/spec/algo-registry.md §2.9.5。
 */
#ifndef NWAY_H
#define NWAY_H

#include <stdint.h>

#include "mix_api.h"

/*
 * [21] 3 路等权平均：`out = (in[0] + in[1] + in[2]) / 3`，**整数截断**
 * （与 [2] 同口径：C 的除法向零截断）。
 *
 * 第 3 路从哪来（§2.9.5 裁定）：节目只有两路输入平面，取 `c = M = (a+b)/2`
 * 的 int16 量化值。后果是实数域上 `(a+b+c)/3 = (a+b)/2`，所以本链在节目素材
 * 上**退化为 [2]**（量化后逐样本差 0 LSB）——这是有意的，验签价值在 nin=3
 * 路径，不在行为不同。
 *
 * 注意 `nin` 必须 ≥ 3；读到 in[2] 时若调用方没给就会越界，所以实现里
 * 先挡一道。
 */
long mix_nway_average(const int16_t *const *in, int nin,
                      float *const *out, int nch, int n, void *ctx);

#endif
