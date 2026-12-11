#!/usr/bin/env python3
"""盲听包响度拉平（pair-min 纯衰减；票 #35；立体声支持见票 #58）。

工具侧 `--match -18` 是「只衰减不提升」：两条链的自然 RMS 都低于目标时，
对齐不生效，包里会留下两条链各自的自然电平差（第三批实测 0.72–3.01 dB）。
强制二选一会被「响者胜」主导，听感判定因此失效。

本模块在生成器一侧补一次纯衰减拉平：每对两段取 RMS 较低者为目标，把较高
的一段按差值衰减，使两段 RMS 严格相等。只做衰减，不做提升——提升会把峰值
重新推向满幅，等于往被测信号里注入新失真，对比就被污染了。

生成器（make_listen_package.py）与核验脚本（verify_listen_package.py）共用
这份实现，保证同一对输入换算出同一份字节。

**立体声（票 #58）**：第五批的包把全部文件统一写成立体声（mono 链路经适配层
扇出成 L==R），所以读/写都按多声道处理。RMS 用**两声道能量和**口径
`sqrt((ΣL²+ΣR²)/(2n))`，与 `src/main.c` 的 `buf_rms_n()`（登记表 §4.2）一致；
两声道施加**同一个**增益，保持声道间电平关系不被拉平改变。
"""

import array
import math
import os
import shutil
import sys
import wave

# 两段 RMS 差的上限（dB）：低于此值视为已拉平，不再改写文件
TOL_DB = 1e-6

# 支持的声道数与位宽（本仓库工具链只产出这两种）
ALLOWED_CH = (1, 2)


def read_wav(path):
    """读 16-bit PCM（单/双声道），返回 (每声道样本列表, 采样率, 声道数)。

    多声道返回 list[array]，单声道是长度 1 的列表——调用方统一按「声道列表」
    处理，不必再分支。
    """
    try:
        with wave.open(path, "rb") as w:
            ch, sw, sr, n = w.getnchannels(), w.getsampwidth(), w.getframerate(), w.getnframes()
            raw = w.readframes(n)
    except (OSError, wave.Error) as e:
        sys.exit(f"error: cannot read wav {path}: {e}")
    if ch not in ALLOWED_CH or sw != 2:
        sys.exit(f"error: 只支持 16-bit 单/双声道：{path}（ch={ch} sw={sw}）")

    allv = array.array("h")
    allv.frombytes(raw)
    if sys.byteorder == "big":        # WAV 是小端，array 按主机序还原
        allv.byteswap()
    if ch == 1:
        return [allv], sr, 1
    return [allv[0::2], allv[1::2]], sr, 2


def rms_db(channels):
    """多声道样本 RMS 转 dBFS（满幅 32768 记 0 dB；按声道数平均 = 能量和口径）。

    `sqrt(Σ_c Σ_i x² / (nch·n))`，与 `src/main.c` 的 `buf_rms_n()` 同式。
    """
    n = len(channels[0]) if channels else 0
    if n == 0:
        return float("-inf")
    acc = 0
    for ch in channels:
        for v in ch:
            acc += v * v
    r = math.sqrt(acc / (len(channels) * n)) / 32768.0
    return 20.0 * math.log10(r) if r > 0 else float("-inf")


def level_pair(path_a, path_b):
    """把两段拉到等 RMS：返回 (gain_a_db, gain_b_db)，其中一个恒为 0。

    较低的一段保持原样，较高的一段按差值衰减（纯衰减）。文件按需就地改写。
    立体声文件两声道施加同一增益（不改变声道间电平关系）。
    """
    a, sr_a, _ = read_wav(path_a)
    b, sr_b, _ = read_wav(path_b)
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


def scaled_samples(channels, gain_db):
    """按 dB 增益缩放每个声道，四舍五入并钳位到 int16 域。"""
    if gain_db == 0.0:
        return channels
    g = 10.0 ** (gain_db / 20.0)
    out = []
    for ch in channels:
        o = array.array("h", bytes(len(ch) * 2))
        for i, v in enumerate(ch):
            x = v * g
            s = int(x + 0.5) if x >= 0 else -int(-x + 0.5)
            o[i] = 32767 if s > 32767 else (-32768 if s < -32768 else s)
        out.append(o)
    return out


def wav_file_bytes(path, gain_db):
    """返回「按 gain_db 缩放后」的完整 WAV 文件字节（生成器写它，核验脚本核它）。"""
    chans, sr, nch = read_wav(path)
    return pack_wav(chans, sr, nch, gain_db)


def pack_wav(channels, sr, nch, gain_db):
    """打包成 44 字节头的 16-bit WAV（已按 gain_db 缩放）。

    声道数由 nch 决定；立体声按 L0 R0 L1 R1 ... 交错。
    """
    chans = scaled_samples(channels, gain_db)
    if nch == 1:
        body = chans[0]
    else:
        n = len(chans[0])
        body = array.array("h", bytes(n * nch * 2))
        for i in range(n):
            for c in range(nch):
                body[i * nch + c] = chans[c][i]
    if sys.byteorder == "big":
        body = array.array("h", body)
        body.byteswap()
    data = body.tobytes()
    n = len(data)
    block = nch * 2
    hdr = b"".join([
        b"RIFF", (36 + n).to_bytes(4, "little"), b"WAVE",
        b"fmt ", (16).to_bytes(4, "little"),
        (1).to_bytes(2, "little"),            # PCM
        nch.to_bytes(2, "little"),            # 声道数
        sr.to_bytes(4, "little"),
        (sr * block).to_bytes(4, "little"),   # 字节率
        block.to_bytes(2, "little"),          # 块对齐
        (16).to_bytes(2, "little"),           # 位深
        b"data", n.to_bytes(4, "little"),
    ])
    return hdr + data


def _rewrite(path, channels, sr, gain_db):
    nch = len(channels)
    try:
        with open(path, "wb") as f:
            f.write(pack_wav(channels, sr, nch, gain_db))
    except OSError as e:
        sys.exit(f"error: cannot write {path}: {e}")


def to_stereo(src_path, dst_path):
    """把单声道文件扇出成立体声（L==R）并写出；已是双声道时原样拷贝。

    票 #58 决定：第五批包体**全部立体声**，否则同一判定位里一段单声道一段
    立体声，听感上的宽窄差会污染对照。而 `audio_mix` 的 WAV 格式跟**链路**的
    `nch_out` 走（#51 点 3 的冻结契约：mono 链恒写单声道），所以扇出只能落在
    包装层，不能去改程序的写出路径。

    输入已按 ¶把单声道文件重复成两声道；输出用 pack_wav 重打包（零增益）。
    """
    chans, sr, nch = read_wav(src_path)
    if nch == 2:
        try:
            shutil.copyfile(src_path, dst_path)
        except OSError as e:
            sys.exit(f"error: cannot copy {src_path} -> {dst_path}: {e}")
        return
    try:
        with open(dst_path, "wb") as f:
            f.write(pack_wav([chans[0], chans[0]], sr, 2, 0.0))
    except OSError as e:
        sys.exit(f"error: cannot write {dst_path}: {e}")


SELFCHECK_FILES = ("1_left_only.wav", "2_right_only.wav", "3_both.wav")


def write_selfcheck(src_path, outdir, seconds=8):
    """生成回放自检三件：`L-only` / `R-only` / `both`（票 #60）。

    回放链路若把立体声下混，这三个文件会一起失效（两侧都有声或都居中），
    试听人据此在开听**之前**确认设备保立体声。

    票 #59 的教训：第五批 10/10 判定位全填「不能分辨」，但回放设备只有左声道，
    而 pan 位置与 M-S 宽度都是**双耳现象**——8/10 判定位测的不是被测对象，
    整批作废。包生成与核验只验证**文件**正确，验不了**耳朵**。

    取素材前 `seconds` 秒；立体声源先取 L/R 平均，保证测试信号本身不偏左右。
    """
    chans, sr, nch = read_wav(src_path)
    n = min(len(chans[0]), sr * seconds)
    if nch == 2:
        seg = array.array("h", bytes(n * 2))
        for i in range(n):
            seg[i] = (chans[0][i] + chans[1][i]) // 2
    else:
        seg = chans[0][:n]
    zeros = array.array("h", bytes(n * 2))
    for name, pair in (("1_left_only.wav", (seg, zeros)),
                       ("2_right_only.wav", (zeros, seg)),
                       ("3_both.wav", (seg, seg))):
        try:
            with open(os.path.join(outdir, name), "wb") as f:
                f.write(pack_wav(list(pair), sr, 2, 0.0))
        except OSError as e:
            sys.exit(f"error: cannot write {name}: {e}")
    return list(SELFCHECK_FILES)
