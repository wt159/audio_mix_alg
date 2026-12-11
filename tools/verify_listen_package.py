#!/usr/bin/env python3
# 盲听包完整性核验（票 #20 验收工具；票 #26 起支持第三批包；票 #35 起含响度拉平；
# 票 #58 起支持第五批立体声包与交叉素材组）。
# 用法：python3 tools/verify_listen_package.py <listen_package.key.json>
# 自己重跑 audio_mix 得到链路音频（工具确定性），再按钥匙 pair_gain_db 施加与生成器
# 相同的纯衰减，对照包内代号逐一核对；输出只含检查数与 PASS/FAIL，不打印任何代号→链路映射。
# 钥匙 groups[g].basis 缺省 = 上批 basis（[1] 线性相加）；指定时按组取基准链（第三批
# g1–g3 基准 = [8] softknee、g4 基准 = [6] tanh，票 #25）。

import hashlib
import json
import os
import re
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import listen_level as level  # noqa: E402  （与生成器共用同一拉平实现）
import make_fixed_duck  # noqa: E402  （第四批探索组：固定系数闪避，票 #45）

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PKG = os.path.join(REPO, "listen_package")
# [16] 统计行（与生成器同一正则）："侧链 ducking 压缩器: 平均增益 -5.1 dB, ..."
RE_DUCK_AVG = re.compile(r"侧链 ducking 压缩器:\s*平均增益\s*(-?\d+\.\d+)\s*dB")


def sha256(path):
    h = hashlib.sha256()
    try:
        with open(path, "rb") as f:
            for chunk in iter(lambda: f.read(1 << 20), b""):
                h.update(chunk)
    except OSError as e:
        sys.exit(f"error: cannot read {path}: {e}")
    return h.hexdigest()


def check(cond, what, fails, counter):
    counter[0] += 1
    if not cond:
        fails.append(what)


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: verify_listen_package.py <key.json>")
    try:
        with open(sys.argv[1], encoding="utf-8") as f:
            key = json.load(f)
    except (OSError, ValueError) as e:
        sys.exit(f"error: cannot load key: {e}")

    fails = []
    counter = [0]

    # 按钥匙的分对增益重算期望字节（票 #35：包内是拉平后的音频，不是工具原输出）
    chain_files = key["chain_files"]
    gains = key.get("pair_gain_db", {})
    fixed_gain = key.get("fixed_duck_gain_db", {})
    # 第五批（票 #58）：默认自混（a = b = cc_<m>.wav）；交叉素材的组（如 [19] M-S
    # 需 S≠0 才能激发宽度）在钥匙 cross_material 里标明另一路素材。
    cross = key.get("cross_material", {})
    paths = {}          # (material, chain) -> 工具输出路径
    expected = {}       # (material, chain, gain_db) -> sha256（拉平后字节）

    def tool_outdir(m, other=None):
        """跑一遍 audio_mix，返回输出目录与 stdout；other 非 None 时为交叉素材。"""
        src = os.path.join(REPO, key["materials"][m])
        src2 = os.path.join(REPO, key["materials"][other]) if other else src
        try:
            outdir = tempfile.mkdtemp(prefix=f"pkg_verify_{m}_")
            proc = subprocess.run([os.path.join(REPO, "build", "audio_mix"), src, src2,
                                   "--match", "-18", "--outdir", outdir],
                                  cwd=REPO, check=True, capture_output=True, text=True)
        except (OSError, subprocess.CalledProcessError) as e:
            sys.exit(f"error: audio_mix rebuild failed for {m}: {e}")
        return outdir, proc

    for m in key["materials"]:
        outdir, proc = tool_outdir(m)
        for c, f in chain_files.items():
            if f:                                   # None = 不由工具产出（fixed_duck）
                paths[(m, c)] = os.path.join(outdir, f)
        if "fixed_duck" in chain_files:
            # 固定系数闪避：由 ḡ 与两路源重算（与生成器同一实现），并核对 ḡ 未漂
            got = RE_DUCK_AVG.search(proc.stdout)
            if not got or abs(float(got.group(1)) - fixed_gain.get(m, 0.0)) > 0.05:
                fails.append(f"fixed-duck-gain {m}")
            fd = os.path.join(outdir, "fixed_duck.wav")
            src = os.path.join(REPO, key["materials"][m])
            make_fixed_duck.build(src, src, fixed_gain[m], fd)
            paths[(m, "fixed_duck")] = fd

    # 交叉素材的组：另跑一遍（a = 本素材, b = 另一素材），路径挂在 (m, gname, chain)
    cross_paths = {}
    for gname in cross:
        for m in key["materials"]:
            other = next((x for x in key["materials"] if x != m), None)
            if other is None:
                continue
            outdir, _ = tool_outdir(m, other)
            for c, f in chain_files.items():
                if f:
                    cross_paths[(m, gname, c)] = os.path.join(outdir, f)

    def want(m, chain, db, gname=None):
        """预期字节：零增益就是工具原输出（第五批先扇出成立体声）；非零增益按拉平后重打包。"""
        p = (cross_paths.get((m, gname, chain)) if gname in cross
             else paths[(m, chain)])
        if p is None:
            sys.exit(f"error: 无法定位链路音频 {m}/{gname}/{chain}")
        # 第五批：包体全立体声，mono 链的 WAV 在现场扇出成 L==R（票 #58）
        stereo = key.get("batch") == 5
        k4 = (m, gname, chain, db, stereo)
        if k4 not in expected:
            src_bytes = level.wav_file_bytes(p, db)      # 已含增益，仍是原声道数
            if not stereo:
                expected[k4] = hashlib.sha256(src_bytes).hexdigest()
            else:
                # 把已缩放的字节再走一遍「扇出」，保持与生成器同一路径
                tmpd = tempfile.mkdtemp(prefix="pkg_verify_ster_")
                tmpf = os.path.join(tmpd, "a.wav")
                try:
                    with open(tmpf, "wb") as f:
                        f.write(src_bytes)
                except OSError as e:
                    sys.exit(f"error: cannot write {tmpf}: {e}")
                outf = os.path.join(tmpd, "b.wav")
                level.to_stereo(tmpf, outf)
                expected[k4] = sha256(outf)
        return expected[k4]

    def chains_of(gname):
        entry = key["groups"][gname]
        return entry.get("basis", "basis"), entry["variant"]

    seen_basis = {}
    for rk in key["rounds"]:
        rdir = os.path.join(PKG, rk["block"], f"round{rk['round']}")
        fb = os.path.join(rdir, rk["basis_code"] + ".wav")
        fv = os.path.join(rdir, rk["variant_code"] + ".wav")
        m = "voice" if rk["block"].endswith("voice") else "music"
        gname = rk["block"].split("_")[0]
        basis_chain, variant = chains_of(gname)
        g = gains.get(rk["block"], {})
        db_b, db_v = g.get("basis", 0.0), g.get("variant", 0.0)
        check(sha256(fb) == want(m, basis_chain, db_b, gname),
              f"basis->{basis_chain} {rdir}", fails, counter)
        check(sha256(fv) == want(m, variant, db_v, gname), f"variant {rdir}", fails, counter)
        check(sha256(fv) != sha256(fb), f"distinct {rdir}", fails, counter)
        seen_basis.setdefault((m, basis_chain, db_b), set()).add(sha256(fb))
        # 响度拉平（票 #35）：同一判定位两段 RMS 必须相等
        a, _, _ = level.read_wav(fb)
        b, _, _ = level.read_wav(fv)
        check(abs(level.rms_db(a) - level.rms_db(b)) <= 0.01,
              f"level-match {rdir}", fails, counter)

    # 同一基准链且同一增益（票 #35 拉平后每块增益可不同）必须得到同一字节
    for (m, chain, db), hs in seen_basis.items():
        check(len(hs) == 1, f"basis-consistency {chain}/{m} @{db:.2f}dB", fails, counter)

    for ek in key.get("explore", []):
        d = os.path.join(PKG, ek["dir"])
        m = ek["material"]
        check(sha256(os.path.join(d, ek["float_code"] + ".wav")) == want(m, "float", 0.0),
              f"explore-float {d}", fails, counter)
        check(sha256(os.path.join(d, ek["truepeak_code"] + ".wav")) == want(m, "truepeak", 0.0),
              f"explore-tp {d}", fails, counter)

    # 代号摆位轮换：块内每轮重新随机（单轮包无轮换可言，按 ≥ min(2, 轮数) 判）
    n_rounds_key = max((rk["round"] for rk in key["rounds"]), default=1)
    for blk in {rk["block"] for rk in key["rounds"]}:
        bases = {rk["basis_code"] for rk in key["rounds"] if rk["block"] == blk}
        check(len(bases) >= min(2, n_rounds_key), f"position-rotation {blk}", fails, counter)

    # 回放自检三件（票 #60）：脚本验不了人的耳朵，但能验文件没写反——
    # 写反了自检本身失效，试听人会被误导成「设备没问题」。
    sc_dir = os.path.join(PKG, "selfcheck")
    if key.get("batch") == 5:
        check(os.path.isdir(sc_dir), "selfcheck-dir", fails, counter)
        if os.path.isdir(sc_dir):
            for name, kind in (("1_left_only.wav", "L"),
                               ("2_right_only.wav", "R"),
                               ("3_both.wav", "LR")):
                f = os.path.join(sc_dir, name)
                if not os.path.isfile(f):
                    check(False, f"selfcheck-missing {name}", fails, counter)
                    continue
                chans, _, nch = level.read_wav(f)
                l_nz = sum(1 for v in chans[0] if v != 0)
                r_nz = (sum(1 for v in chans[1] if v != 0) if nch == 2 else l_nz)
                same = (sum(1 for a, b in zip(chans[0], chans[1], strict=True) if a == b)
                        if nch == 2 else len(chans[0]))
                n = len(chans[0])
                if kind == "L":      # R 必须全零
                    ok = nch == 2 and l_nz > 0 and r_nz == 0
                elif kind == "R":    # L 必须全零
                    ok = nch == 2 and r_nz > 0 and l_nz == 0
                else:                # L==R 逐样本
                    ok = nch == 2 and l_nz > 0 and same == n
                check(ok, f"selfcheck-{kind} {name}", fails, counter)
        # 开听表必须含强制前置检查，且位置在判定位之前
        kt = os.path.join(PKG, "开听表.md")
        if os.path.isfile(kt):
            try:
                with open(kt, encoding="utf-8") as fh:
                    text = fh.read()
            except OSError as e:
                sys.exit(f"error: cannot read {kt}: {e}")
            i_sc = text.find("听前必做")
            i_pos = text.find("## 判定位")
            check(i_sc != -1, "kt-has-selfcheck", fails, counter)
            check(i_sc != -1 and i_pos != -1 and i_sc < i_pos,
                  "kt-selfcheck-before-positions", fails, counter)
        else:
            check(False, "kt-missing", fails, counter)

    print(f"checks={counter[0]} fails={len(fails)}")
    print("BLIND-PACKAGE VERIFY: " + ("PASS" if not fails else "FAIL " + "; ".join(fails[:5])))
    return 0 if not fails else 1


if __name__ == "__main__":
    sys.exit(main())
