#!/usr/bin/env python3
# 盲听文件包生成器（wayfinder 票 #20；协议 = 票 #19 决议）。
# 用法：python3 tools/make_listen_package.py [--seed N] [--force] [--batch3|--batch4]
#                                     [--key-out PATH] [--pin-pkg DIR --pin-key PATH --pin-blocks B1,B2]
#   缺省 = 上批（[7]/[8]/[9] vs [1] + 探索组，票 #19 协议，行为不变）；
#   --batch3 = 第三批四组（票 #25：[13][14][15] vs [8]、[12] vs [6]，无探索组）。
#   --batch4 = 第四批（票 #43：[16]/[17] vs [8] 两组正式 + [16] vs 固定系数闪避一组探索，
#              探索组 5 轮只听不判）。
#   --pin-* = 保留指定块的代号与音频（判定已落笔不改；票 #35）。
# 响度：工具 --match -18 只衰减不提升，两条链都低于目标时不会拉平，故生成器
#       再做一次 pair-min 纯衰减拉平（见 tools/listen_level.py，票 #35）。
# 可复现：同 seed 重跑目录结构与音频逐字节一致（音频由确定性 C 工具生成）。

import argparse
import json
import os
import random
import re
import secrets
import shutil
import subprocess
import sys
import tempfile
from itertools import product

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import listen_level as level  # noqa: E402  （同目录工具模块，与核验脚本共用）
import make_fixed_duck  # noqa: E402  （探索组：固定系数闪避，票 #45）

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PKG = os.path.join(REPO, "listen_package")
KEY_PATH = os.path.join(REPO, "listen_package.key.json")
CONTENT = os.path.join(PKG, ".content")

# 链路 → 工具输出文件名（登记表 §6；[[...]] 内不写入任何交付文档）
CHAIN_FILES = {
    "basis": "01_sum_clip.wav",      # [1] 线性相加+硬饱和（基准）
    "cubic": "06_cubic_soft.wav",    # [7] 三次软削波
    "softknee": "08_softknee.wav",   # [8] softknee 压缩器
    "truepeak": "09_truepeak.wav",   # [9] truepeak 前瞻限幅
    "float": "07_float_limiter.wav", # [5] float 前瞻限幅（探索组）
}
GROUP_VARIANTS = ["cubic", "softknee", "truepeak"]  # 组 → 被测链路（随机指派）

# 第三批（票 #25 协议 / #24 实现）：四组对比的链路文件名（登记表 §6.12–§6.15）
CHAIN_FILES_B3 = {
    "tanh": "05_tanh_sat.wav",               # [6] tanh 软饱和（arctan 组基准位）
    "softknee": "08_softknee.wav",           # [8] softknee 压缩器（三变体组基准位）
    "arctan": "12_arctan.wav",               # [12] arctan 软削波
    "dual_release": "13_dual_release.wav",   # [13] 双释放
    "rms_detect": "14_rms_detect.wav",       # [14] RMS 侧链
    "feedback": "15_feedback_comp.wav",      # [15] 反馈型
}
# 第三批对比组（票 #25 决议；g4 基准 = [6] tanh，票 #25 勘误/裁定：非 cubic）
BATCH3_GROUPS = [
    {"variant": "dual_release", "basis": "softknee"},  # [13] vs [8] 单变量:释放结构
    {"variant": "rms_detect",   "basis": "softknee"},  # [14] vs [8] 单变量:检测器
    {"variant": "feedback",     "basis": "softknee"},  # [15] vs [8] 拓扑+拐点两维
    {"variant": "arctan",       "basis": "tanh"},      # [12] vs [6] 同族 A/B
]

# 第四批（票 #43 协议 / #45 实现）：链路文件名（登记表 §6.16/§6.17）
CHAIN_FILES_B4 = {
    "softknee": "08_softknee.wav",                   # [8] 两组的共同基准位
    "sidechain_ducking": "16_sidechain_ducking.wav",  # [16] 侧链 ducking
    "upward": "17_upward.wav",                       # [17] Upward
    # 探索组基准：固定系数闪避，由 make_fixed_duck 生成（不是 audio_mix 输出，故无文件名）
    "fixed_duck": None,
}
# 两组正式对比（单变量：检测源 a+b→b；增益方向 ≤0→≥1），各 2 素材 × 5 轮 = 20 判定位
BATCH4_GROUPS = [
    {"variant": "sidechain_ducking", "basis": "softknee"},  # [16] vs [8]
    {"variant": "upward",            "basis": "softknee"},  # [17] vs [8]
]
# 探索组（只听不判）：[16] vs 固定系数闪避，2 素材 × 5 轮 = 10 判定位（§3.2）
BATCH4_EXPLORE_GROUP = "explore4"
BATCH4_EXPLORE = {"variant": "sidechain_ducking", "basis": "fixed_duck"}
# [16] 统计行（供解析 ḡ）："侧链 ducking 压缩器: 平均增益 -5.1 dB, ..."
RE_DUCK_AVG = re.compile(r"侧链 ducking 压缩器:\s*平均增益\s*(-?\d+\.\d+)\s*dB")
MATERIALS = ["voice", "music"]

# 第五批（票 #58 协议）：立体声探索组，**只听不判**。
# 链路文件名见登记表 §6.18–§6.21。
CHAIN_FILES_B5 = {
    "tanh": "05_tanh_sat.wav",          # [6] 全带 tanh，作 [20] 的对照
    "fold": "02_average.wav",           # M-S 折叠基准：k=0 的 [19] 与 [2] **逐位相同**
                                          #（§2.9.3 回归锚，已实测 0/4800 不一致），故直接用 [2] 的输出，
                                          # 不必为 k=0 另开一条链路
    "pan_linear": "18a_pan_linear.wav",  # [18a]
    "pan_equal": "18b_pan_equal.wav",    # [18b]
    "pan_compro": "18c_pan_compro.wav",  # [18c]
    "ms_width": "19_ms_width.wav",       # [19]（k=1.5）
    "band_lr4": "20_band_lr4.wav",       # [20]
}
# 五组对照 × 2 素材 × 1 轮 = 10 判定位（与第四批 explore4 的 10 位同量级，票 #58）。
BATCH5_GROUPS = [
    {"variant": "pan_equal",  "basis": "pan_linear"},   # 线性 vs 等功率（中点差 2.0 dB）
    {"variant": "pan_compro",  "basis": "pan_linear"},   # 线性 vs 折中（中点差 1.5 dB）
    {"variant": "ms_width",    "basis": "fold"},         # M-S 加宽 vs 折叠
    {"variant": "band_lr4",    "basis": "tanh"},         # 分段削波 vs 全带
    {"variant": "pan_compro",  "basis": "pan_equal"},    # 等功率 vs 折中（中点差 0.5 dB，最细）
]
BATCH5_EXPLORE_GROUP = "explore5"
# 需要**交叉素材**（a、b 不同）才能激发的链路：`[19]` M-S 自混时 S=(a−a)/2=0，
# 加宽完全失效（实测输出 100% L==R，k=0 与 k=1.5 逐字节相同）。所以只要一组里
# 任一角色是这条链，该组就用两个不同素材（a = 本素材, b = 另一个素材），使 S≠0。
# 按**链路名**而不是组号标记——组号是随机指派的，不能硬绑。
BATCH5_CROSS_CHAINS = {"ms_width"}
# 第五批轮数：1 轮/块（判定位 = 5 组 × 2 素材 × 1 = 10，票 #58 的 10–15 位）
N_ROUNDS_B5 = 1
LETTERS = "CDEFGHJKLMNPQRSTUVWXYZ"  # 去掉 A/B/I/O：单字母透盲 + 视觉易混
GUIDE = ("选你在听感上更接受的一段——失真/毛刺更少、更自然；"
         "无法分辨时任意选，统计天然吸收随机性（真无差异时期望五五开，落在「不劣于」带）。")
N_ROUNDS = 5
EXPLORE_QUESTIONS = [
    "两段能否分辨？（可辨 / 不可辨）",
    "若可辨：倾向哪边（写代号）+ 一句感受。",
]


def ensure_dir(path: str) -> None:
    try:
        os.makedirs(path, exist_ok=True)
    except OSError as e:
        sys.exit(f"error: cannot create directory {path}: {e}")


def fs_rmtree(path: str) -> None:
    try:
        shutil.rmtree(path)
    except OSError as e:
        sys.exit(f"error: cannot remove {path}: {e}")


def write_text(path: str, text: str) -> None:
    try:
        with open(path, "w", encoding="utf-8") as f:
            f.write(text)
    except OSError as e:
        sys.exit(f"error: cannot write {path}: {e}")


def dir_codes(path: str) -> list:
    try:
        names = os.listdir(path)
    except OSError as e:
        sys.exit(f"error: cannot list {path}: {e}")
    return sorted(os.path.splitext(f)[0] for f in names if f.endswith(".wav"))


# 双路求和型链路：登记式 `out = a·g + b`，自混（a = b）时输出约等于 `2a`。
# 自混包对这类型链路天然抬升约 +6 dB（实测 +4.67 dB RMS），等响度对齐又会
# 把它压低，动态被挤——听感上可能被误报为「破音」（票 #46 实测，§3.2.1）。
# 包里必须就此告知，否则读者会把电平抬升当成失真。
TWO_PATH_CHAINS = {
    "sidechain_ducking": "[16] 侧链 ducking",
    "upward": "[17] Upward",
    "fixed_duck": "固定系数闪避",
}


def two_path_note(groups: list, explore: dict | None) -> str:
    """自混包里出现双路求和型链路时返回告示；否则返回空串。"""
    hits = []
    for spec in groups:
        for role in ("variant", "basis"):
            name = spec.get(role)
            if name in TWO_PATH_CHAINS and TWO_PATH_CHAINS[name] not in hits:
                hits.append(TWO_PATH_CHAINS[name])
    for role in ("variant", "basis"):
        name = (explore or {}).get(role)
        if name in TWO_PATH_CHAINS and TWO_PATH_CHAINS[name] not in hits:
            hits.append(TWO_PATH_CHAINS[name])
    if not hits:
        return ""
    return (
        "\n## 关于双路求和型链路（读前必看）\n\n"
        f"本包含**双路求和型**链路：{('、'.join(hits))}。它们的登记式是 `out = a·g + b`，"
        "两路都混进输出。而本包是**同一条素材同时当 `a` 和 `b`**（自混），所以这类链路"
        "的输出天然约等于 `2a`——比输入高约 **+6 dB**（实测 +4.67 dB RMS / +2.32 dB 峰值），"
        "等响度对齐后又被压低，动态被挤。\n\n"
        "**这不等于失真**：包内已核验无数字钳位（0 钳位、0 近满幅、0 大跳变）。"
        "听感上像破音时，请记得这是公式语义 + 自混设计的叠加，不是算法缺陷。"
        "双路求和型链路的**纯增益对照**应看同 `a`、同 `b`、只差 `g` 是否跟随的固定系数体例。\n"
    )


def run_tool(material: str, files: dict, other: str | None = None) -> tuple:
    """跑工具出全部链路：`build/audio_mix <a> <b> --match -18`（票 #20 正文约定）。

    `other` 为 None 时自混（a = b = 本素材，沿批例）；非 None 时用**交叉素材**
    （a = 本素材, b = other），供第五批的 `[19]` 组——M-S 在自混下 S=(a−a)/2 = 0，
    加宽完全失效（实测输出 100% L==R，k=0 与 k=1.5 逐字节相同），必须两路不同才激发得了。

    返回 (链路名 -> 输出路径, 输出目录, 工具 stdout)；stdout 供第四批解析 [16] 的
    平均增益 ḡ（§3.2 探索组定义，票 #45）。files 里值为 None 的链路不由工具产出。
    """
    binary = os.path.join(REPO, "build", "audio_mix")
    if not os.path.isfile(binary):
        sys.exit("error: build/audio_mix 未构建，先 cmake --build build")
    src = os.path.join(REPO, "assets", f"cc_{material}.wav")
    src2 = os.path.join(REPO, "assets", f"cc_{other}.wav") if other else src
    try:
        outdir = tempfile.mkdtemp(prefix=f"pkg_build_{material}_{other or 'self'}_")
    except OSError as e:
        sys.exit(f"error: cannot create build directory: {e}")
    proc = subprocess.run([binary, src, src2, "--match", "-18", "--outdir", outdir],
                          cwd=REPO, check=True, capture_output=True, text=True)
    named = {k: v for k, v in files.items() if v}
    missing = [v for v in named.values() if not os.path.isfile(os.path.join(outdir, v))]
    if missing:
        sys.exit(f"error: audio_mix 输出缺文件: {missing}")
    return {k: os.path.join(outdir, v) for k, v in named.items()}, outdir, proc.stdout


def fresh_codes(rng: random.Random, n: int, used: set) -> list:
    pool = ["".join(c) for c in product(LETTERS, repeat=3) if "".join(c) not in used]
    picks = rng.sample(pool, n)
    used.update(picks)
    return picks


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--seed", type=int, default=None, help="随机种子（缺省新取，记录进钥匙）")
    ap.add_argument("--force", action="store_true", help="覆盖已存在的 listen_package/")
    ap.add_argument("--batch3", action="store_true",
                    help="第三批四组协议（票 #25：[13][14][15] vs [8]、[12] vs [6]，无探索组）")
    ap.add_argument("--batch4", action="store_true",
                    help="第四批协议（票 #43：[16]/[17] vs [8] 两组正式 + [16] vs 固定系数闪避一组探索）")
    ap.add_argument("--batch5", action="store_true",
                    help="第五批协议（票 #58：立体声探索组，五组对照 × 2 素材 × 1 轮 = 10 判定位，只听不判）")
    ap.add_argument("--key-out", default=None,
                    help="钥匙输出路径（缺省仓库根 listen_package.key.json；第三批建议写到仓库外）")
    ap.add_argument("--pin-blocks", default=None,
                    help="钉住的块（逗号分隔，如 g4_music,g4_voice）：代号、摆位、音频与判定记录原样保留")
    ap.add_argument("--pin-pkg", default=None, help="旧包目录（与 --pin-blocks 合用，读 .content 与 records.md）")
    ap.add_argument("--pin-key", default=None, help="旧钥匙（与 --pin-blocks 合用，取钉住块的代号与组指派）")
    ap.add_argument("--no-content", action="store_true",
                    help=".content/ 只作硬链接源，生成后删除（票 #34：解盲后无保密意义，真源可由 seed 重建）")
    args = ap.parse_args()
    if args.batch3 and args.batch4:
        sys.exit("error: --batch3 与 --batch4 互斥")
    if (args.batch3 or args.batch4) and args.batch5:
        sys.exit("error: --batch5 与 --batch3/--batch4 互斥")
    seed = args.seed if args.seed is not None else secrets.randbits(48)
    rng = random.Random(seed)

    # 批模式配置：缺省沿上批（行为不变）；--batch3 / --batch4 / --batch5 换组配置与链路表
    n_rounds = N_ROUNDS
    if args.batch3:
        chain_files = CHAIN_FILES_B3
        group_specs = BATCH3_GROUPS[:]
    elif args.batch4:
        chain_files = CHAIN_FILES_B4
        group_specs = BATCH4_GROUPS[:]
    elif args.batch5:
        chain_files = CHAIN_FILES_B5
        group_specs = BATCH5_GROUPS[:]
        n_rounds = N_ROUNDS_B5
    else:
        chain_files = CHAIN_FILES
        group_specs = [{"variant": v, "basis": "basis"} for v in GROUP_VARIANTS]

    if os.path.exists(PKG):
        if not args.force:
            print("listen_package/ 已存在；确认无误可加 --force 覆盖", file=sys.stderr)
            return 1
        # 已落笔的判定表是档案：重建会把它清成空表（票 #34 教训）。钉住块不会被重写，
        # 但也拦不住「整包重出」这种误操作，所以这里硬性拦一道。
        wrote = filled_rounds(os.path.join(PKG, "records.md"))
        if wrote and not args.pin_blocks:
            sys.exit(f"error: listen_package/records.md 已有 {wrote} 条判定记录，重建会销毁它；\n"
                     f"       如需保留请用 --pin-blocks，或先备份 records.md")
        fs_rmtree(PKG)
    ensure_dir(PKG)
    ensure_dir(CONTENT)

    # 1) 跑工具：每素材自混一批
    #    第四批多一步：从工具统计行取 [16] 的平均增益 ḡ，生成探索组的固定系数闪避
    #    （§3.2 定义 out = a·ḡ + b；自混下 a = b = 素材，故为常数增益）。
    src: dict = {}
    duck_avg_db: dict = {}
    for m in MATERIALS:
        paths, outdir, text = run_tool(m, chain_files)
        src[m] = paths
        if args.batch4:
            hit = RE_DUCK_AVG.search(text)
            if not hit:
                sys.exit(f"error: 未能从工具输出解析 [16] 平均增益（{m}）；统计行格式是否变了？")
            duck_avg_db[m] = float(hit.group(1))
            fixed = os.path.join(outdir, "fixed_duck.wav")
            make_fixed_duck.build(os.path.join(REPO, "assets", f"cc_{m}.wav"),
                                  os.path.join(REPO, "assets", f"cc_{m}.wav"),
                                  duck_avg_db[m], fixed)
            src[m]["fixed_duck"] = fixed

    # 第五批：含交叉素材链的组要另跑一遍（a、b 不同）。自混下 [19] 的 S=(a−a)/2=0，
    # 加宽完全失效；只有两路不同才能激发宽度（票 #58）。组名在随机指派后才能确定，
    # 所以这里先把**两个素材的交叉输出**全跑好，到内容循环里按组选。
    cross_src = {}     # (素材, 另一素材) -> 链路名 -> 路径
    if args.batch5:
        need = any({s.get("variant"), s.get("basis")} & BATCH5_CROSS_CHAINS
                   for s in group_specs)
        if need:
            for m in MATERIALS:
                other = next((x for x in MATERIALS if x != m), None)
                if other is None:
                    continue
                paths, _, _ = run_tool(m, chain_files, other=other)
                cross_src[(m, other)] = paths

    # 2) 组 ↔ 链路随机指派；块（组×素材）听序随机
    #    钉住的块（--pin-blocks）沿用旧包的组指派、代号与摆位：判定已落笔不改（票 #35）。
    pinned = set(filter(None, (args.pin_blocks or "").split(",")))
    old_key = None
    old_records = ""
    if pinned:
        if not args.batch3:
            sys.exit("error: --pin-blocks 仅用于 --batch3 包")
        if not (args.pin_pkg and args.pin_key):
            sys.exit("error: --pin-blocks 需同时给 --pin-pkg 与 --pin-key")
        if os.path.realpath(args.pin_pkg) == os.path.realpath(PKG):
            sys.exit("error: --pin-pkg 不能指向正在重建的 listen_package/")
        try:
            with open(args.pin_key, encoding="utf-8") as f:
                old_key = json.load(f)
            with open(os.path.join(args.pin_pkg, "records.md"), encoding="utf-8") as f:
                old_records = f.read()
        except (OSError, ValueError) as e:
            sys.exit(f"error: 读旧包/旧钥匙失败: {e}")
        missing = pinned - {rk["block"] for rk in old_key["rounds"]}
        if missing:
            sys.exit(f"error: 旧钥匙里没有这些块: {sorted(missing)}")

    spec_by_variant = {s["variant"]: s for s in group_specs}
    if old_key:                                    # 钉住的组沿用旧指派，其余组吃剩下的 spec
        group_map = {}
        for gname in sorted({b.split("_")[0] for b in pinned}):
            entry = old_key["groups"][gname]
            spec = dict(spec_by_variant[entry["variant"]])
            spec["basis"] = entry.get("basis", "basis")
            group_map[gname] = spec
        taken = {s["variant"] for s in group_map.values()}
        rest_specs = [s for s in group_specs if s["variant"] not in taken]
        rest_groups = [g for g in (f"g{i + 1}" for i in range(len(group_specs))) if g not in group_map]
        rng.shuffle(rest_specs)
        group_map.update(zip(rest_groups, rest_specs, strict=True))
    else:
        rng.shuffle(group_specs)
        group_map = {f"g{i + 1}": group_specs[i] for i in range(len(group_specs))}
    cells = [(g, m) for g in group_map for m in MATERIALS]
    if old_key:                                    # 钉住的块保持原位（records 的「第 N 听」编号不变）
        fixed = {i: blk for i, blk in enumerate(old_key["listening_order"]) if blk in pinned}
        free = [f"{g}_{m}" for g, m in cells if f"{g}_{m}" not in pinned]
        rng.shuffle(free)
        cells = [tuple((fixed[i] if i in fixed else free.pop(0)).split("_", 1))
                 for i in range(len(cells))]
    else:
        rng.shuffle(cells)

    # 第四批探索组（§3.2：只听不判）：[16] vs 固定系数闪避，2 素材 × 5 轮 = 10 判定位。
    # 结构同正式块（代号 + 5 轮轮换），但排在全部正式块之后，且不记 PASS/FAIL。
    all_specs = dict(group_map)
    if args.batch4:
        explore_cells = [(BATCH4_EXPLORE_GROUP, m) for m in MATERIALS]
        rng.shuffle(explore_cells)
        all_specs[BATCH4_EXPLORE_GROUP] = dict(BATCH4_EXPLORE)
        cells += explore_cells
    explore_blocks = {f"{BATCH4_EXPLORE_GROUP}_{m}" for m in MATERIALS} if args.batch4 else set()

    # 3) 内容文件（真实文件，中性命名）+ 每轮硬链接随机代号摆位
    #    未钉住的块在此做 pair-min 纯衰减拉平（票 #35）：工具侧 --match -18 只衰减不提升，
    #    两条链自然电平都低于目标时不会拉平，包里会残留 0.72–3.01 dB 电平差。
    pinned_rounds = {}
    for rk in (old_key["rounds"] if old_key else []):
        if rk["block"] in pinned:
            pinned_rounds.setdefault(rk["block"], {})[rk["round"]] = rk
    used = {c for rk in pinned_rounds.values() for e in rk.values()
            for c in (e["basis_code"], e["variant_code"])}
    content_files = []
    rounds_key = []
    pair_gain = {}
    cross_material = {}    # 组名 -> True（只标记「该组需交叉素材」，另一素材由 (m) 推）
    for g, m in cells:
        gdir = f"{g}_{m}"
        p = os.path.join(CONTENT, f"{gdir}_p.wav")
        q = os.path.join(CONTENT, f"{gdir}_q.wav")
        # 第五批：含交叉素材链的组用 a≠b（否则 [19] 的 S=0，加宽听不出来）
        spec_g = all_specs[g]
        use_cross = (args.batch5 and
                     bool({spec_g.get("variant"), spec_g.get("basis")} & BATCH5_CROSS_CHAINS))
        if use_cross:
            cross_material[g] = True     # 只记「该组需交叉」，另一素材由 (m) 推
        # 交叉组取 cross_src[m, 另一素材]，其余自混（不写闭包，避开循环变量绑定歧义）
        if use_cross:
            other = next(x for x in MATERIALS if x != m)
            srcmap = cross_src[(m, other)]
        else:
            srcmap = src[m]

        if gdir in pinned:      # 钉住：直接拷旧包 .content（字节不变，判定已落笔不改）
            for name, dst in (("p", p), ("q", q)):
                src_file = os.path.join(args.pin_pkg, ".content", f"{gdir}_{name}.wav")
                if not os.path.isfile(src_file):
                    sys.exit(f"error: 旧包缺文件: {src_file}")
                shutil.copyfile(src_file, dst)
            pair_gain[gdir] = {"basis": 0.0, "variant": 0.0}
        else:
            # 第五批：包体**全部立体声**（票 #58）——mono 链的 WAV 在现场扇出成 L==R，
            # 否则同一判定位一段单声道一段立体声，宽窄差会污染对照。
            if args.batch5:
                level.to_stereo(srcmap[spec_g["basis"]], p)
                level.to_stereo(srcmap[spec_g["variant"]], q)
            else:
                shutil.copyfile(srcmap[spec_g["basis"]], p)
                shutil.copyfile(srcmap[spec_g["variant"]], q)
            ga, gb = level.level_pair(p, q)
            pair_gain[gdir] = {"basis": ga, "variant": gb}
        content_files += [p, q]
        for r in range(1, n_rounds + 1):
            if gdir in pinned:
                rk = pinned_rounds[gdir][r]
                basis_code, variant_code = rk["basis_code"], rk["variant_code"]
            else:
                code_p, code_q = fresh_codes(rng, 2, used)
                basis_is_p = rng.randrange(2) == 0
                basis_code = code_p if basis_is_p else code_q
                variant_code = code_q if basis_is_p else code_p
            rdir = os.path.join(PKG, gdir, f"round{r}")
            ensure_dir(rdir)
            os.link(p, os.path.join(rdir, basis_code + ".wav"))
            os.link(q, os.path.join(rdir, variant_code + ".wav"))
            rounds_key.append({"block": gdir, "round": r,
                               "basis_code": basis_code,
                               "variant_code": variant_code})

    # 4) 探索组（每素材一轮，正式块判完后再听；仅旧批用此机制，三/四/五批不用）
    explore_key = []
    if not (args.batch3 or args.batch4 or args.batch5):
        for m in MATERIALS:
            edir = f"explore_{m}"
            p = os.path.join(CONTENT, f"{edir}_p.wav")
            q = os.path.join(CONTENT, f"{edir}_q.wav")
            shutil.copyfile(src[m]["float"], p)
            shutil.copyfile(src[m]["truepeak"], q)
            content_files += [p, q]
            code_p, code_q = fresh_codes(rng, 2, used)
            ensure_dir(os.path.join(PKG, edir))
            os.link(p, os.path.join(PKG, edir, code_p + ".wav"))
            os.link(q, os.path.join(PKG, edir, code_q + ".wav"))
            explore_key.append({"dir": edir, "material": m,
                                "float_code": code_p, "truepeak_code": code_q})

    listen_order = [f"{g}_{m}" for g, m in cells] \
        + [f"explore_{m}" for m in MATERIALS
           if not (args.batch3 or args.batch4 or args.batch5)]

    # 回放自检三件（票 #60）：立体声包必须先确认回放链路不把立体声下混。
    # pan 位置与 M-S 宽度都是**双耳现象**，单声道回放下判定位测的不是被测对象
    # （票 #59 教训：第五批 10/10 「不能分辨」但回放只有左声道，8/10 作废）。
    # 源取包内已持久化的首块文件——`.content` 会被 --no-content 删掉，不能依赖。
    if args.batch5:
        sc_dir = os.path.join(PKG, "selfcheck")
        ensure_dir(sc_dir)
        first = rounds_key[0]
        level.write_selfcheck(
            os.path.join(PKG, first["block"], f"round{first['round']}",
                         first["basis_code"] + ".wav"),
            sc_dir)

    # 5) 钥匙（仓库根单独文件；试听人判完前不得打开。第三批生成后移出仓库，钥匙不入库）
    head = subprocess.run(["git", "rev-parse", "HEAD"], cwd=REPO,
                          capture_output=True, text=True, check=True).stdout.strip()
    groups_key = {}
    for g in all_specs:
        spec = all_specs[g]
        entry = {"variant": spec["variant"], "chain_file": chain_files[spec["variant"]]}
        if spec["basis"] != "basis":          # 第三批：基准链按组配置（g4 = [6] tanh，票 #25）
            entry["basis"] = spec["basis"]
        if g in {BATCH4_EXPLORE_GROUP}:
            entry["explore"] = True            # 第四批探索组：只听不判
        groups_key[g] = entry
    key = {
        "seed": seed,
        "warning": "解盲钥匙——全部判定记录完成后方可查看（票 #19：全判完统一解盲）",
        "generated_from": head,
        "tool_args": ["--match", "-18"],
        "materials": {m: f"assets/cc_{m}.wav" for m in MATERIALS},
        "chain_files": chain_files,
        "groups": groups_key,
        "listening_order": listen_order,
        "rounds": rounds_key,
        "explore": explore_key,
        "pair_gain_db": pair_gain,      # 每对两段施加的纯衰减（票 #35；生成器与核验共用）
    }
    if args.batch3:
        key["batch"] = 3
    if args.batch4:
        key["batch"] = 4
        key["fixed_duck_gain_db"] = duck_avg_db   # ḡ:[16] 平均线性增益(核验脚本用它重算)
    if args.batch5:
        key["batch"] = 5
        # 交叉素材的组：核验脚本按它重跑 a≠b 的输出（票 #58）
        if cross_material:
            key["cross_material"] = cross_material
    if pinned:
        key["pinned_blocks"] = sorted(pinned)     # 代号/音频沿用旧包，未重新随机
    key_out = args.key_out or KEY_PATH
    key_dir = os.path.dirname(os.path.abspath(key_out))
    if key_dir:
        ensure_dir(key_dir)
    write_text(key_out, json.dumps(key, ensure_ascii=False, indent=2) + "\n")

    # 6) 试听指引 / 记录表 / 署名
    write_docs(listen_order, batch3=args.batch3, batch4=args.batch4, batch5=args.batch5,
               n_rounds=n_rounds,
               explore_blocks=explore_blocks, pinned=pinned, old_records=old_records,
               cross_material=cross_material,
               two_path_note_text=two_path_note(group_specs, BATCH4_EXPLORE if args.batch4 else None))

    # 7) 静默自检（按计划结构核对，不打印任何代号→链路对应）
    all_codes = [c for rk in rounds_key for c in (rk["basis_code"], rk["variant_code"])]
    all_codes += [c for ek in explore_key for c in (ek["float_code"], ek["truepeak_code"])]
    expect = n_rounds * 2 * len(cells) + len(explore_key) * 2
    if len(all_codes) != expect:
        sys.exit(f"error: 代号总数异常: {len(all_codes)} != {expect}")
    if len(set(all_codes)) != len(all_codes):
        sys.exit("error: 代号不唯一")
    for rk in rounds_key:
        for c in (rk["basis_code"], rk["variant_code"]):
            p = os.path.join(PKG, rk["block"], f"round{rk['round']}", c + ".wav")
            if not os.path.isfile(p):
                sys.exit(f"error: round file missing: {rk['block']}/round{rk['round']}/{c}")
    for ek in explore_key:
        for c in (ek["float_code"], ek["truepeak_code"]):
            p = os.path.join(PKG, ek["dir"], c + ".wav")
            if not os.path.isfile(p):
                sys.exit(f"error: explore file missing: {ek['dir']}/{c}")
    for p in content_files:
        try:
            st = os.stat(p)
        except OSError:
            sys.exit(f"error: content file missing: {p}")
        if st.st_nlink < 2:
            sys.exit(f"error: hard link not in place: {p}")

    # 8) 响度自检：每个判定位两段 RMS 差必须 ≤0.01 dB（票 #35 验收；只打印差，不打印对应）
    worst = 0.0
    for rk in rounds_key:
        rdir = os.path.join(PKG, rk["block"], f"round{rk['round']}")
        a, _, _ = level.read_wav(os.path.join(rdir, rk["basis_code"] + ".wav"))
        b, _, _ = level.read_wav(os.path.join(rdir, rk["variant_code"] + ".wav"))
        d = abs(level.rms_db(a) - level.rms_db(b))
        worst = max(worst, d)
        if d > 0.01:
            sys.exit(f"error: 响度未拉平 {rk['block']}/round{rk['round']}: {d:.3f} dB")

    if args.no_content:      # 硬链接已就位，删源不动 round 目录内容（票 #34）
        fs_rmtree(CONTENT)

    print(f"seed={seed}")
    print(f"blocks={len(cells)} rounds/block={n_rounds} explore_dirs={len(explore_key)} total_code_files={len(all_codes)}")
    if args.batch3:
        print("batch=3（票 #25：4 组 × 2 素材 × 5 轮 = 40 判定位，无探索组）")
    if args.batch4:
        n_formal = n_rounds * len(group_specs) * len(MATERIALS)   # 判定位 = 组×素材×轮
        n_explore = n_rounds * len(explore_blocks)
        print(f"batch=4（票 #43：{len(group_specs)} 组正式 × 2 素材 × 5 轮 = {n_formal} 判定位"
              f" + 探索组 {n_explore} 判定位只听不判；共 {n_formal + n_explore}；ḡ={duck_avg_db}）")
    if args.batch5:
        n_pos = n_rounds * len(group_specs) * len(MATERIALS)
        print(f"batch=5（票 #58：{len(group_specs)} 组 × 2 素材 × {n_rounds} 轮 = {n_pos} 判定位，"
              f"**只听不判**；包体全立体声；交叉素材组 {sorted(cross_material)}）")
    print(f"pair-min 拉平：{len(pair_gain)} 块，最大剩余 RMS 差 {worst:.4f} dB")
    if pinned:
        print(f"pinned={sorted(pinned)}（代号/音频/判定记录原样保留）")
    print("listen_order=" + " -> ".join(listen_order))
    print(f"package={PKG}")
    print(f"key={key_out}（判完前勿开）")
    return 0


def filled_rounds(path):
    """数一数 records.md 里已经落笔的判定条数（空表或文件不存在返回 0）。"""
    try:
        with open(path, encoding="utf-8") as f:
            text = f.read()
    except OSError:
        return 0
    return len(re.findall(r"选 → `[A-Z]{3}`", text))


def split_records_sections(text):
    """把 records.md 拆成 {块名: 段文本}（只认「## 第 N 听 · `块/`」开头的段）。"""
    out = {}
    cur_name, cur = None, []
    for line in text.splitlines():
        if line.startswith("## "):
            if cur_name:
                out[cur_name] = "\n".join(cur)
            m = re.search(r"`([A-Za-z0-9_]+)/`", line)
            cur_name, cur = (m.group(1) if m else None), [line]
        elif cur_name and line.startswith("---"):
            out[cur_name] = "\n".join(cur)
            cur_name, cur = None, []
        elif cur_name is not None:
            cur.append(line)
    if cur_name:
        out[cur_name] = "\n".join(cur)
    return out


def write_docs(listen_order: list, batch3: bool = False, batch4: bool = False,
               batch5: bool = False, n_rounds: int = N_ROUNDS,
               explore_blocks=None, pinned=None, old_records: str = "",
               two_path_note_text: str = "", cross_material=None) -> None:
    pinned = set(pinned or ())
    explore_blocks = set(explore_blocks or ())
    cross_material = set(cross_material or ())
    read_lines = []
    for i, blk in enumerate(listen_order, 1):
        if batch5:
            kind = "探索组（1 轮，只听不判）"
        elif blk in explore_blocks:
            kind = "探索组（5 轮，只听不判）"
        elif blk.startswith("explore"):
            kind = "探索组（两问）"
        else:
            kind = "正式块（5 轮强制选择）"
        read_lines.append(f"{i}. `{blk}/` —— {kind}")
    lines_block = "\n".join(read_lines)
    qblock = "\n".join(f"  - {q}" for q in EXPLORE_QUESTIONS)

    if batch3:
        proto = "票 #25 决议（第三批四组，无探索组）"
        ticket = "#26/#25"
        key_note = "生成后已移出仓库，不随包分发"
        explore_lines = ""
    elif batch5:
        proto = "票 #58 决议（第五批：立体声探索组，只听不判）"
        ticket = "#58/#57"
        key_note = "生成后移出仓库，不随包分发"
        explore_lines = (
            "- **全包均为探索组（只听不判）**：每块 1 轮，不选优劣，只记"
            "「能否分辨 / 哪边更自然 / 一句评语」。它不进验收统计，结论只进登记表的生态位措辞。\n"
            "- **本包全部是立体声 WAV**：单声道链路已扇出成 L==R（两声道相同），"
            "所以不要拿左右声道的宽窄做判断依据。\n"
            "- M-S 那一组的两段用**两个不同素材**做 a/b（不是自混）——"
            "自混下 S=(a−a)/2=0，加宽完全失效，只有两路不同才听得出来。\n")
    elif batch4:
        proto = "票 #43 决议（第四批：两组正式 + 一组探索）"
        ticket = "#45/#43"
        key_note = "生成后移出仓库，不随包分发"
        n_formal = len(read_lines) - len(explore_blocks)
        explore_lines = (
            f"- **探索组（{n_formal + 1}–{len(read_lines)}）只听不判**：在正式块全部判完后听，"
            f"每轮不选优劣，只记「能否分辨 / 哪边更自然 / 一句评语」。它不进验收统计，"
            f"结论只进登记表 §6.16 的生态位措辞。\n")
    else:
        proto = "票 #19 决议"
        ticket = "#20"
        key_note = "仓库根 `listen_package.key.json`（判完前勿开）"
        explore_lines = (f"- 探索组（{len(read_lines)-1}–{len(read_lines)}）在正式块**全部判完后**再听，"
                         f"答两问 + 自由评语：\n{qblock}\n")
    select_note = ("两段之中选**更接受**的一段。" if not batch4 else
                   "正式块：两段之中选**更接受**的一段；探索块：不选优劣，只记能否分辨与评语。")
    if batch5:
        select_note = "不选优劣——只记能否分辨、哪边更自然，附一句评语。"
    readme = f"""# 盲听文件包（票 {ticket}；协议 = {proto}）

> **WAV 不入库**：包内 WAV（含 `.content/`）已退出 git 跟踪，只留本文档三件，按 seed 用
> `tools/make_listen_package.py` 重建（seed 保管位置见 `docs/spec/algo-registry.md` §3）。
> 工作区文件原地未动，试听不受影响。

对比混音处理链路的听感。判定全部完成前，不要寻找或打开解盲钥匙（{key_note}），
也不要去翻 `docs/spec/algo-registry.md` §6、`src/` 源码或 git 历史对号——
单盲靠约定，判完自然全知。

## 你会听到什么

每轮一个目录、目录里两个随机代号（三个字母）的 WAV；{select_note}
同一块（目录）里 5 轮的音频相同，但**每轮代号与摆位重新随机**——逐轮独立判定，
即使与上一轮感觉相同也要重新选；**落笔不改**。
{two_path_note_text}

## 每轮判定引导语（判定时默念）

> {GUIDE}

## 试听顺序

{lines_block}

- 正式块（1–{len(read_lines) - len(explore_blocks)}）每块 5 轮，判定写进 `records.md` 对应行。
{explore_lines}- 块间换耳休息 ≥10 分钟；可分多次/分天听完，不要求一气呵成。
- 播放：任意支持 WAV 的播放器，同轮两文件来回切即可；素材 44.1 kHz / 16-bit / 单声道。
  **每轮两段已拉到等 RMS**（工具 `--match -18` 只衰减不提升，未达目标电平的链路不提升，
  故再由生成器按 pair-min 纯衰减拉平；票 #35），差异只反映失真与动态，不反映响度。
- 素材与人声段署名见 `CREDITS.md`。

## 判完之后

`records.md` 填完 → 才可解盲（钥匙不在包内/仓库，由主持方提供）→ 走票 #21 体例
落登记表判定。

## 复现

本包由 `tools/make_listen_package.py` 以记录在钥匙里的 seed 生成；同 seed 重跑目录与
音频逐字节一致（工具为确定性 C 代码，无随机性）。
"""
    write_text(os.path.join(PKG, "README-listen.md"), readme)

    rec = ["# 判定记录表（落笔不改）", "",
           "（判完由 agent 依钥匙解盲，流程沿票 #21 体例）", ""]
    keep = split_records_sections(old_records) if pinned else {}
    for i, blk in enumerate(listen_order, 1):
        rdir = os.path.join(PKG, blk)
        codes_here = dir_codes(rdir)
        if blk in pinned and blk in keep:        # 钉住块：判定已落笔，整段原样保留（票 #35）
            rec.append(keep[blk].rstrip())
            rec.append("")
            continue
        if batch5 or blk in explore_blocks:      # 探索块：只听不判
            label = "探索组 · 只听不判"
            rec += [f"## 第 {i} 听 · `{blk}/`（{label}）", ""]
            for r in range(1, n_rounds + 1):
                rcodes = dir_codes(os.path.join(rdir, f"round{r}"))
                rec += [f"- 轮 {r}（`{rcodes[0]}` vs `{rcodes[1]}`）："
                        f"能分辨？______　倾向/评语：______"]
            rec.append("")
        elif blk.startswith("explore"):
            rec += [f"## 第 {i} 听 · `{blk}/`（探索组）", "",
                    f"代号：`{codes_here[0]}` / `{codes_here[1]}`", ""]
            for q in EXPLORE_QUESTIONS:
                rec += [f"- {q}", ""]
            rec += ["- 自由评语：", ""]
        else:
            rec += [f"## 第 {i} 听 · `{blk}/`（{n_rounds} 轮）", ""]
            for r in range(1, n_rounds + 1):
                rcodes = dir_codes(os.path.join(rdir, f"round{r}"))
                rec.append(f"- 轮 {r}（`{rcodes[0]}` vs `{rcodes[1]}`）：选 → ______")
            rec.append("")
    rec += ["---", "解盲后才填：每块选的是基准还是被测（由 agent 依钥匙解码）。"]
    write_text(os.path.join(PKG, "records.md"), "\n".join(rec))

    # 开听表（票 #60）：原先是手写的，`--force` 重出包就丢；现由生成器产出，
    # 且把**回放自检**放在判定位之前——强制先确认回放链路保立体声。
    # 只对立体声包（第五批）产出：mono 包不存在「立体声下混」这回事。
    if batch5:
        kt = ["# 开听表（票 #58 · 第五批 · 立体声探索组）", "",
              "> 与 `records.md` 同序同代号。**只听不判**——不选优劣，只记"
              "「能否分辨 / 哪边更自然 / 一句评语」。",
              "> 每块 1 轮；每轮两段已等 RMS（≤0.001 dB），差异只反映失真与动态。",
              ">",
              "> **本包全部是立体声 WAV**，但单声道链路是扇出成 L==R 的——"
              "**不要拿左右声道的宽窄做判断依据**。",
              "",
              "## 听前必做：回放自检", "",
              "本包测的是**立体声**现象——pan 位置与 M-S 宽度都是**双耳现象**。"
              "回放链路若把立体声下混，判定位测的就不是被测对象。", "",
              "> 票 #59 的教训：第五批 10/10 判定位全填「不能分辨」，"
              "但回放设备**只有左声道**——8/10 判定位作废，整批结论未采信。", "",
              "先播这三个文件：", "",
              "| 文件 | 期望听到 |",
              "| --- | --- |",
              "| `selfcheck/1_left_only.wav` | **只在左耳 / 左音箱** |",
              "| `selfcheck/2_right_only.wav` | **只在右耳 / 右音箱** |",
              "| `selfcheck/3_both.wav` | 居中 |", "",
              "- [ ] 三个文件都符合期望", "",
              "**若两侧都有声、或都居中 → 回放链路把立体声下混了，"
              "立体声判定位无法进行。先修回放设备，不要硬听。**", "",
              "## 判定位", "",
              "| 序 | 块 | 轮 | 文件 A | 文件 B | 能分辨 | 倾向 / 评语 |",
              "| --- | --- | --- | --- | --- | --- | --- |"]
        for i, blk in enumerate(listen_order, 1):
            rdir = os.path.join(PKG, blk, "round1")
            rc = dir_codes(rdir)
            star = " ※" if blk.split("_")[0] in cross_material else ""
            kt.append(f"| {i} | `{blk}`{star} | 1 | `{rc[0]}` | `{rc[1]}` |  |  |")
        kt += ["", f"共 {len(listen_order)} 位（全为探索，不进验收统计）。", "",
               "※ = 该块的两段用**两个不同素材**做 a/b（M-S 需 S≠0 才能激发宽度）；"
               "其余块为自混。", "",
               "## 播放", "", "```bash",
               f"cd {PKG}/{listen_order[0]}/round1",
               f"paplay {dir_codes(os.path.join(PKG, listen_order[0], 'round1'))[0]}.wav"
               f" && paplay {dir_codes(os.path.join(PKG, listen_order[0], 'round1'))[1]}.wav",
               "```", "",
               "每块之间换耳休息 ≥10 分钟；可分多次/分天听完。"]
        write_text(os.path.join(PKG, "开听表.md"), "\n".join(kt))

    credits = """# 素材来源与署名（随包义务，票 #18/#20）

本包音频由仓库 `assets/` 两段素材经 `audio_mix`（`--match -18`）处理生成。

## 人声素材 `assets/cc_voice.wav` —— CC BY-SA 4.0

- 标题：Spoken Wikipedia — Eleventh Avenue (Manhattan)
- 朗读者 / 署名对象：JohnAnkerBow
- 来源：<https://commons.wikimedia.org/wiki/File:Spoken_Wikipedia_-_Eleventh_Avenue_(Manhattan).wav>
- 许可证：Creative Commons Attribution-Share Alike 4.0
  <https://creativecommons.org/licenses/by-sa/4.0/deed.zh>
- 修改说明：截取 48 s 段、立体声 L/R 均值转单声道（未施加增益或动态处理）。

## 音乐素材 `assets/cc_music.wav` —— 公有领域

- 曲目：Franz Schubert — Piano Sonata No. 13 in A major, D 664, II. Andante
- 演奏：Paul Pitman；录音由 Musopen 以公有领域发布
- 来源：<https://commons.wikimedia.org/wiki/File:Schubert_-_Piano_Sonata_No._13_in_A_major,_D664_-_II._Andante_(Paul_Pitman).flac>

分发本文件包时须随包携带本署名页；人声段衍生件按 CC BY-SA 4.0 相同方式共享。
"""
    write_text(os.path.join(PKG, "CREDITS.md"), credits)


if __name__ == "__main__":
    sys.exit(main())
