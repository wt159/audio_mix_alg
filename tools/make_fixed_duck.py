#!/usr/bin/env python3
"""固定系数闪避（票 #43 §3.2 探索组定义；票 #45 实现）。

探索组要隔离的是「衰减是否跟随人声包络」——策略层的固定系数闪避是内容层
侧链 ducking 在 `g` 恒为常数时的退化情形：

    out[i] = a[i]·ḡ + b[i]        ḡ = [16] 侧链 ducking 在同一素材上的平均线性增益

`ḡ` 取 `build/audio_mix` 统计行里 [16] 的「平均增益」（`gain_sum`，已除样本数），
且必须取 `--match -18` 那一次跑数的值——两段的**平均衰减量**才真的一致，差异
只剩「衰减是否跟随包络」。

自混说明：盲听包里素材是自混（`audio_mix 素材 素材`），故 a = b = 同一段素材，
`out = 素材·(ḡ+1)` 即一个**常数增益**。这不是退化事故，正是探索组要的东西：
[16] 输出为 `素材·(g(t)+1)`（增益跟随包络），固定系数输出为常数增益，两者经
pair-min 拉平后差异只剩动态形状。

与 listen_level 共用 WAV I/O，保证生成器与核验脚本换算出同一份字节。
"""

import argparse
import array
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import listen_level as level  # noqa: E402  （同目录工具模块）


def mix_fixed_duck(a, b, gain):
    """逐样本 out = a·gain + b，四舍五入并钳位到 int16 域（取较短长度）。"""
    n = min(len(a), len(b))
    out = array.array("h", bytes(n * 2))
    for i in range(n):
        x = a[i] * gain + b[i]
        s = int(x + 0.5) if x >= 0 else -int(-x + 0.5)
        out[i] = 32767 if s > 32767 else (-32768 if s < -32768 else s)
    return out


def build(src_a: str, src_b: str, gain_db: float, out_path: str) -> int:
    """读两路源 WAV，写固定系数闪避结果，返回样本数。

    票 #58 后 listen_level.read_wav 返回 (声道列表, 采样率, 声道数)；本工具
    （第四批探索组）仍只处理单声道源。
    """
    chans_a, sr_a, nch_a = level.read_wav(src_a)
    chans_b, sr_b, nch_b = level.read_wav(src_b)
    if sr_a != sr_b:
        sys.exit(f"error: 采样率不一致：{src_a}={sr_a} {src_b}={sr_b}")
    if nch_a != 1 or nch_b != 1:
        sys.exit(f"error: 固定系数闪避只支持单声道素材（{src_a}:{nch_a} {src_b}:{nch_b}）")
    samples = mix_fixed_duck(chans_a[0], chans_b[0], 10.0 ** (gain_db / 20.0))
    try:
        with open(out_path, "wb") as f:
            f.write(level.pack_wav([samples], sr_a, 1, 0.0))
    except OSError as e:
        sys.exit(f"error: cannot write {out_path}: {e}")
    return len(samples)


def main() -> int:
    ap = argparse.ArgumentParser(description="固定系数闪避：out = a·ḡ + b")
    ap.add_argument("--a", required=True, help="被闪避的一路（音乐）")
    ap.add_argument("--b", required=True, help="侧链一路（人声）")
    ap.add_argument("--gain-db", type=float, required=True,
                    help="ḡ 的 dB 值（取 [16] 统计行的「平均增益」，须是 --match -18 那次跑数）")
    ap.add_argument("--out", required=True, help="输出 WAV")
    args = ap.parse_args()

    n = build(args.a, args.b, args.gain_db, args.out)
    print(f"fixed_duck: gain={args.gain_db:+.2f} dB (linear {10.0 ** (args.gain_db / 20.0):.6f}), "
          f"samples={n}, out={args.out}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
