/*
 * mix_api.h — 链路统一签名与单声道适配层（口径 2/3，票 #51）
 *
 * 统一签名：N 路 int16 输入平面 -> nch 路 float 输出平面。
 *
 * 为什么输入留 int16 平面而不改 float：旧 17 条链路的算术必须逐位不变
 * （ctest 的 snapshot 用例锁着，容差 0）。新链路需要 float 域时在自己实现里转。
 *
 * 平面语义：in[i] / out[c] 都是长度 n 的连续缓冲，**不是交错**。每个平面各自
 * 0 基；调用者保证指针非空、n ≥ 0。链路只写 out[0 .. nch-1]，不越界。
 *
 * 链路契约：
 *   - nin / nch 取 algo_t 里声明的值，链路内部按声明读 in[0 .. nin-1]；
 *   - 返回值语义沿用旧签名——逐样本公式统计 |x|>1 的钳位样本数，动态链路统计
 *     安全钳位次数；
 *   - 旧 17 条恒 nin=2 / nch_out=1（单声道冻结，ADR 见 docs/adr/）。
 */
#ifndef MIX_API_H
#define MIX_API_H

#include <stdint.h>

typedef long (*mix_fn)(const int16_t *const *in, int nin,
                       float *const *out, int nch, int n, void *ctx);

/*
 * 单声道链路适配层：把 nch_out == 1 的链路接到多声道节目上。
 *
 * 输入侧原样传给链路——下混**不在这里**：把多声道原件折成单声道平面是素材层的
 * 事（wav_read_mono 的双声道取 L/R 均值；#52 的立体声合成素材同理），若在适配层
 * 下混，旧链路的 in[0]/in[1] 会被改成同一个信号，算术就不再逐位可复现。
 *
 * 输出侧做扇出：链路写 out[0]，再逐位复制到 out[1 .. nch-1]。
 *
 * 恒等性（tests/invariants.c 的 G 项）：nch=2 时 out[0] 与 out[1] 逐位相等，
 * 且逐位等于 nch=1 的输出——扇出不引入任何增益或舍入。
 */
long mix_mono_adapt(mix_fn fn, const int16_t *const *in, int nin,
                    float *const *out, int nch, int n, void *ctx);

#endif
