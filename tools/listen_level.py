#!/usr/bin/env python3
"""盲听包响度拉平（pair-min 纯衰减；票 #35）。

工具侧 `--match -18` 是「只衰减不提升」：两条链的自然 RMS 都低于目标时，
对齐不生效，包里会留下两条链各自的自然电平差（第三批实测 0.72–3.01 dB）。
强制二选一会被「响者胜」主导，听感判定因此失效。

本模块在生成器一侧补一次纯衰减拉平：每对两段取 RMS 较低者为目标，把较高
的一段按差值衰减，使两段 RMS 严格相等。只做衰减，不做提升——提升会把峰值
重新推向满幅，等于往被测信号里注入新失真，对比就被污染了。

生成器（make_listen_package.py）与核验脚本（verify_listen_package.py）共用
这份实现，保证同一对输入换算出同一份字节。
"""

import array
import math
import sys
import wave

# 两段 RMS 差的上限（dB）：低于此值视为已拉平，不再改写文件
TOL_DB = 1e-6


def read_wav(path):
    """读 16-bit 单声道 PCM，返回 (样本数组, 采样率)。"""
    try:
        with wave.open(path, "rb") as w:
            ch, sw, sr, n = w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()
            raw = w.readframes(n)
    except (OSError, wave.Error) as e:
        sys.exit(f"error: cannot read wav {path}: {e}")
    if ch != 1 or sw != 2:
        sys.exit(f"error: 只支持 16-bit 单声道：{path}（ch={ch} sw={sw}）")
    a = array.array("h")
    a.frombytes(raw)
    if sys.byteorder == "big":        # WAV 是小端，array 按主机序还原
        a.byteswap()
    return a, sr


def rms_db(samples):
    """样本 RMS 转 dBFS（满幅 32768 记 0 dB）。"""
    if not samples:
        return float("-inf")
    acc = 0
    for v in samples:
        acc += v * v
    r = math.sqrt(acc / len(samples)) / 32768.0
    return 20.0 * math.log10(r) if r > 0 else float("-inf")


def level_pair(path_a, path_b):
    """把两段拉到等 RMS：返回 (gain_a_db, gain_b_db)，其中一个恒为 0。

    较低的一段保持原样，较高的一段按差值衰减（纯衰减）。文件按需就地改写。
    """
    a, sr_a = read_wav(path_a)
    b, sr_b = read_wav(path_b)
    if sr_a != sr_b:
        sys.exit(f"error: 采样率不一致：{path_a}={sr_a} {path_b}={sr_b}")
    da, db_ = rms_db(a), rms_db(b)
    if not (math.isfinite(da) and math.isfinite(db_)):
        return 0.0, 0.0
    diff = da - db_
    if abs(diff) <= TOL_DB:
        return 0.0, 0.0
    if diff > 0:                      # a 更响：衰减 a
        _rewrite(path_a, a, sr_a, -diff)
        return -diff, 0.0
    _rewrite(path_b, b, sr_b, diff)   # b 更响：衰减 b（diff 为负）
    return 0.0, diff


def scaled_samples(samples, gain_db):
    """按 dB 增益缩放样本，四舍五入并钳位到 int16 域。"""
    if gain_db == 0.0:
        return samples
    g = 10.0 ** (gain_db / 20.0)
    out = array.array("h", bytes(len(samples) * 2))
    for i, v in enumerate(samples):
        x = v * g
        s = int(x + 0.5) if x >= 0 else -int(-x + 0.5)
        out[i] = 32767 if s > 32767 else (-32768 if s < -32768 else s)
    return out


def wav_file_bytes(path, gain_db):
    """返回「按 gain_db 缩放后」的完整 WAV 文件字节（生成器写它，核验脚本核它）。"""
    samples, sr = read_wav(path)
    return pack_wav(samples, sr, gain_db)


def pack_wav(samples, sr, gain_db):
    """把样本打包成 44 字节头的 16-bit 单声道 WAV（已按 gain_db 缩放）。"""
    body = scaled_samples(samples, gain_db)
    if sys.byteorder == "big":
        body = array.array("h", body)
        body.byteswap()
    data = body.tobytes()
    n = len(data)
    hdr = b"".join([
        b"RIFF", (36 + n).to_bytes(4, "little"), b"WAVE",
        b"fmt ", (16).to_bytes(4, "little"),
        (1).to_bytes(2, "little"),            # PCM
        (1).to_bytes(2, "little"),            # 单声道
        sr.to_bytes(4, "little"),
        (sr * 2).to_bytes(4, "little"),       # 字节率
        (2).to_bytes(2, "little"),            # 块对齐
        (16).to_bytes(2, "little"),           # 位深
        b"data", n.to_bytes(4, "little"),
    ])
    return hdr + data


def _rewrite(path, samples, sr, gain_db):
    try:
        with open(path, "wb") as f:
            f.write(pack_wav(samples, sr, gain_db))
    except OSError as e:
        sys.exit(f"error: cannot write {path}: {e}")
