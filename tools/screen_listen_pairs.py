#!/usr/bin/env python3
# 盲听前客观初筛（票 #27；盲态安全：输出不含任何链路身份）。
# 对每块 .content/{block}_p/_q.wav（两被选）做四类客观对比（块名不限前缀，
# 第四批的 explore4_* 也一并扫；--batch4 包需先不带 --no-content 生成一次）：
#   1) diff_db：两被选对齐后逐样本残差能量比（dB）——两选项整体差多远；
#   2) hf_share_db：残差中高频带(10–16.5k)能量占比——残差是毛刺型还是平滑增益型；
#   3) env_max_db：20 ms 均方根包络去全局偏移后的最大瞬时差——慢变增益轨迹差（压缩器维度）；
#   4) splash：各自相对 orig 的链路引入溅射事件数/最强增量（detect_hf_splash 差分逻辑）。
# 锚点标定（--calibrate）：上批已知结论（票 #21）——
#   music cubic↔basis：可辨（0/5 选基准）；music softknee↔basis：可辨（0/5）；
#   voice softknee↔basis：不可辨带（2/5，位置噪声）；music float↔truepeak：不可辨。
# 用法: python3 tools/screen_listen_pairs.py [--calibrate-dir DIR] [--pkg listen_package]

import argparse
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import detect_hf_splash as dhs


def aligned_diff_db(x, y):
    n = min(len(x), len(y))
    x, y = x[:n], y[:n]
    d = x - y
    den = np.sum(x * x)
    if den <= 0.0 or np.sum(d * d) <= 0.0:
        return float("-inf")
    return 10.0 * np.log10(np.sum(d * d) / den)


def hf_share_db(x, y):
    """残差的高频带能量占残差总能量的比值（dB，rfft 谱线能量和）。"""
    n = min(len(x), len(y))
    d = x[:n] - y[:n]
    if len(d) == 0 or np.sum(d * d) <= 0.0:
        return float("-inf")
    sp = np.abs(np.fft.rfft(d)) ** 2
    f = np.fft.rfftfreq(len(d), 1.0 / 48000.0)
    total = np.sum(sp)
    hf = np.sum(sp[(f >= 10e3) & (f <= 16.5e3)])
    if total <= 0 or hf <= 0:
        return float("-inf")
    return 10.0 * np.log10(hf / total)


def diff_shape_db(x, y):
    """RMS 对齐后的残差比（剥掉整体响度差，只看波形形状/音色差异）。"""
    n = min(len(x), len(y))
    x, y = x[:n], y[:n]
    rx = np.sqrt(np.sum(x * x) / n + 1e-20)
    ry = np.sqrt(np.sum(y * y) / n + 1e-20)
    return aligned_diff_db(x, y * (rx / ry))


def env_max_db(x, y, win_ms=20.0, fs=48000):
    """20 ms RMS 包络，去全局 dB 偏移后取最大瞬时差（慢变增益轨迹差）。"""
    n = min(len(x), len(y))
    x, y = x[:n], y[:n]
    w = max(1, int(win_ms * fs / 1000))
    nb = n // w
    if nb < 2:
        return 0.0
    ex = np.sqrt(np.sum(x[:nb * w].reshape(nb, w) ** 2, axis=1) / w + 1e-20)
    ey = np.sqrt(np.sum(y[:nb * w].reshape(nb, w) ** 2, axis=1) / w + 1e-20)
    dx = 20.0 * np.log10(ex + 1e-12)
    dy = 20.0 * np.log10(ey + 1e-12)
    return float(np.max(np.abs((dx - dy) - np.mean(dx - dy))))


def splash_pq(pa, pb):
    """p 相对 q 的链路引入溅射：事件数与最强增量（dB）。"""
    xa, fs = dhs.read_mono(pa)
    xb, _ = dhs.read_mono(pb)
    n = min(len(xa), len(xb))
    e, e0, frame_s = splash_delta(xa[:n], xb[:n], fs)
    delta = e - e0
    hit = delta > 6.0
    ev = dhs.merge_runs(hit, frame_s)
    peak = float(np.max(delta)) if len(delta) else 0.0
    return len(ev), peak


def splash_delta(x, x0, fs):
    hf_lo, hf_hi, ref_lo, ref_hi = 10e3, 16.5e3, 2e3, 4e3
    e, frame_s = dhs.splash_series(x, fs, hf_lo, hf_hi, ref_lo, ref_hi)
    e0, _ = dhs.splash_series(x0, fs, hf_lo, hf_hi, ref_lo, ref_hi)
    m = min(len(e), len(e0))
    return e[:m], e0[:m], frame_s


def pair_metrics(pa, pb, orig=None):
    xa, _ = dhs.read_mono(pa)
    xb, _ = dhs.read_mono(pb)
    row = {
        "diff_db": aligned_diff_db(xa, xb),
        "shape_db": diff_shape_db(xa, xb),
        "hf_share_db": hf_share_db(xa, xb),
        "env_max_db": env_max_db(xa, xb),
        "splash": "n/a",
        "splash_peak": "n/a",
    }
    c1, p1 = splash_pq(pa, pb)
    row["splash"] = f"{c1}"
    row["splash_peak"] = f"{p1:.1f}"
    return row


def print_row(tag, r):
    print(f"  {tag:<34} diff={r['diff_db']:>7.1f}  shape={r['shape_db']:>7.1f}"
          f"  hf/残差={r['hf_share_db']:>6.1f}  envMax={r['env_max_db']:>5.1f}"
          f"  splash={r['splash']}(峰值 {r['splash_peak']} dB)")


def calib_outputs():
    """用当前二进制重跑上批素材自混（既有 11 链行为未变，输出与上批同构）。"""
    import subprocess
    import tempfile
    out = {}
    for mat in ("music", "voice"):
        src = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                           "assets", f"cc_{mat}.wav")
        try:
            d = tempfile.mkdtemp(prefix=f"calib_{mat}_")
            subprocess.run(["./audio_mix", src, src, "--match", "-18", "--outdir", d],
                           cwd=os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                           check=True)
        except (subprocess.CalledProcessError, OSError) as e:
            sys.exit(f"error: 标定跑数失败（先 make）：{e}")
        out[mat] = d
    return out


def main():
    ap = argparse.ArgumentParser(description="盲听前客观初筛（盲态安全）")
    ap.add_argument("--pkg", default="listen_package")
    ap.add_argument("--no-calibrate", action="store_true", help="跳过上批锚点标定")
    ap.add_argument("--blocks", default="all", help="逗号分隔块名（缺省全部 g*_）")
    args = ap.parse_args()

    if not args.no_calibrate:
        d = calib_outputs()
        print("== 锚点标定（上批已知结论，票 #21；当前二进制重跑）==")
        anchors = [
            ("music cubic↔basis 可辨(0/5)", "music", "06_cubic_soft.wav", "01_sum_clip.wav"),
            ("music softknee↔basis 可辨(0/5)", "music", "08_softknee.wav", "01_sum_clip.wav"),
            ("music float↔truepeak 不可辨", "music", "07_float_limiter.wav", "09_truepeak.wav"),
            ("voice softknee↔basis 不可辨带(2/5)", "voice", "08_softknee.wav", "01_sum_clip.wav"),
        ]
        for tag, mat, fa, fb in anchors:
            print_row(tag, pair_metrics(os.path.join(d[mat], fa),
                                        os.path.join(d[mat], fb)))

    content = os.path.join(args.pkg, ".content")
    try:
        names = os.listdir(content)
    except OSError as e:
        sys.exit(f"error: cannot list {content}: {e}")
    blocks = sorted(f[:-6] for f in names if f.endswith("_p.wav"))
    if not blocks:
        sys.exit(f"error: no blocks found in {content}")
    if args.blocks != "all":
        want = [b.strip() for b in args.blocks.split(",")]
        blocks = [b for b in blocks if b in want]
    print(f"\n== 包初筛（{len(blocks)} 块，身份无关）==")
    for b in blocks:
        p = os.path.join(content, f"{b}_p.wav")
        q = os.path.join(content, f"{b}_q.wav")
        print_row(b, pair_metrics(p, q))


if __name__ == "__main__":
    main()
