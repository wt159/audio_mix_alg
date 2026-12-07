#!/usr/bin/env python3
"""解盲 + 统计（票 #21 体例；票 #46 用）。

读 `listen_package/records.md`（人耳填好的判定表）+ 解盲钥匙（仓库外），按 §3 的
档位映射出每块档位、每组的从严合成结论、位置偏差对照，以及探索组的定性记录。

**这是解盲步骤**：跑它之前不得打开钥匙。填表不全时拒绝运行（避免半盲状态下
提前泄漏身份）。

档位映射（§3 原文，按「选基准」计）：≥4 → 劣于、2–3 → 不劣于、≤1 → 更优；
两素材从严合成（任一素材「劣于」→ 该链路 FAIL）。等价地按「选变体」计：
≤1 → 劣于、2–3 → 不劣于、≥4 → 更优。

用法：
  python3 tools/decode_listen_records.py <key.json> [--records PATH] [--md]
"""

import argparse
import json
import os
import re
import sys

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_RECORDS = os.path.join(REPO, "listen_package", "records.md")

RE_BLOCK = re.compile(r"^## 第 \d+ 听 · `([A-Za-z0-9_]+)/`")
RE_ROUND = re.compile(r"^- 轮 (\d+)（`([A-Z]{3})` vs `([A-Z]{3})`）")
RE_CHOICE = re.compile(r"选 → `([A-Z]{3})`")
RE_BLANK = re.compile(r"选 → ______")
RE_EXPLORE_ROUND = re.compile(r"^- 轮 (\d+)（`([A-Z]{3})` vs `([A-Z]{3})`）：能分辨？(.*)$")
RE_Q = re.compile(r"^- (.+)$")


def parse_records(path):
    """返回 ({block: {round: chosen_code}}, {block: [(round, a, b, answer)]}, [block 顺序])。"""
    try:
        with open(path, encoding="utf-8") as f:
            lines = f.read().splitlines()
    except OSError as e:
        sys.exit(f"error: cannot read {path}: {e}")

    rounds, explore, order = {}, {}, []
    cur = None
    for line in lines:
        blk_m = RE_BLOCK.match(line)
        if blk_m:
            cur = blk_m.group(1)
            order.append(cur)
            continue
        if cur is None:
            continue
        rnd_m = RE_ROUND.match(line)
        pick_m = RE_CHOICE.search(line)
        if rnd_m and pick_m:
            rounds.setdefault(cur, {})[int(rnd_m.group(1))] = pick_m.group(1)
            continue
        exp_m = RE_EXPLORE_ROUND.match(line)
        if exp_m:
            explore.setdefault(cur, []).append(
                (int(exp_m.group(1)), exp_m.group(2), exp_m.group(3), exp_m.group(4).strip()))
            continue
        q_m = RE_Q.match(line)
        if q_m and cur in explore:
            explore[cur].append((None, None, None, q_m.group(1).strip()))
    return rounds, explore, order


def tier_exact(variant_wins, n):
    """严格按 §3：选基准 = n - variant_wins；≥4 劣于 / 2–3 不劣于 / ≤1 更优（n=5）。"""
    basis = n - variant_wins
    if basis >= 4:
        return "劣于"
    if basis <= 1:
        return "更优"
    return "不劣于"


def main():
    ap = argparse.ArgumentParser(description="解盲 + 统计（跑前不得打开钥匙）")
    ap.add_argument("key", help="解盲钥匙 JSON")
    ap.add_argument("--records", default=DEFAULT_RECORDS, help="判定记录表（缺省 listen_package/records.md）")
    ap.add_argument("--md", action="store_true", help="额外输出可粘贴进登记表的 Markdown 表")
    args = ap.parse_args()

    try:
        with open(args.key, encoding="utf-8") as f:
            key = json.load(f)
    except (OSError, ValueError) as e:
        sys.exit(f"error: cannot load key: {e}")

    rounds, explore, order = parse_records(args.records)

    # 完整性闸门：正式块每轮都要有选择，否则拒绝解盲
    # （探索组只记定性答案、不选代号，不入闸门）
    need = {}
    for rk in key["rounds"]:
        if key["groups"].get(rk["block"].split("_")[0], {}).get("explore"):
            continue
        need.setdefault(rk["block"], {})[rk["round"]] = (rk["basis_code"], rk["variant_code"])
    missing = []
    for blk, rr in need.items():
        for r, (bc, vc) in rr.items():
            got = rounds.get(blk, {}).get(r)
            if got not in (bc, vc):
                missing.append(f"{blk}/round{r}")
    if missing:
        sys.exit(f"error: 判定未填完或与钥匙不符（{len(missing)} 处）：{', '.join(missing[:6])}"
                 f"{' …' if len(missing) > 6 else ''}\n"
                 f"       填完再解盲（半盲状态下提前解盲会污染后续判定）。")

    # 逐块解盲
    print(f"== 解盲（seed {key.get('seed')}）==")
    rows, by_group = [], {}
    later_hit = later_basis = later_total = 0
    later_hit_set, later_basis_set = set(), set()
    for blk, rr in need.items():
        gname = blk.split("_")[0]
        ent = key["groups"][gname]
        explore_group = bool(ent.get("explore"))
        m = "voice" if blk.endswith("voice") else "music"
        vw = 0
        for r, (bc, vc) in sorted(rr.items()):
            chosen = rounds[blk][r]
            if chosen == vc:
                vw += 1
            if not explore_group:                       # 位置偏差只统计正式块
                later = max(bc, vc)
                later_total += 1
                later_basis += (later == bc)
                later_hit += (chosen == later)
                if chosen == later:
                    later_hit_set.add((blk, r))
                if later == bc:
                    later_basis_set.add((blk, r))
        n = len(rr)
        arms = f"{ent.get('basis', 'basis')} vs {ent['variant']}"
        if explore_group:
            rows.append((blk, arms, vw, n, "—（只听不判）", "探索"))
            by_group.setdefault(gname, {})[m] = None
        else:
            t = tier_exact(vw, n)
            rows.append((blk, arms, vw, n, t, m))
            by_group.setdefault(gname, {})[m] = t

    print(f"{'块':<18}{'对照':<32}{'选变体':>8}{'档位':>10}")
    for blk, arms, vw, n, t, _m in rows:
        print(f"{blk:<18}{arms:<32}{f'{vw}/{n}':>8}{t:>10}")

    # 从严合成（§3：任一素材「劣于」→ FAIL）
    print("\n== 从严合成（任一素材「劣于」→ FAIL）==")
    for gname in sorted(by_group):
        ent = key["groups"][gname]
        tiers = [t for t in by_group[gname].values() if t]
        if not tiers:
            print(f"{gname:<10}{ent['variant']:<22}探索组，不计入验收")
            continue
        verdict = "FAIL" if "劣于" in tiers else "PASS"
        detail = "，".join(f"{m} {t}" for m, t in sorted(by_group[gname].items()) if t)
        print(f"{gname:<10}{ent['variant']:<22}{verdict:<6}（{detail}）")

    # 位置偏差对照（沿 #21 教训）
    # 判据用「集合相等」而非「计数相等」：计数相等可能只是巧合（本次 8/20 vs 8/20，
    # 但两集合交集仅 3、各自独占 5，且 8/20 显著低于纯位置驱动的 20/20）。
    if later_total:
        print(f"\n== 位置偏差对照 ==\n  选择 = 字母序后列：{later_hit}/{later_total}"
              f"（基准落在后列：{later_basis}/{later_total}）")
        rate = later_hit / later_total
        if later_hit_set == later_basis_set:
            print("  两集合完全重合 → 选择可由字母位置完全解释，需按 #21 体例降级为位置驱动")
        else:
            print(f"  两集合不重合（交集 {len(later_hit_set & later_basis_set)}）"
                  f" → 选择不跟随字母位置，无位置驱动伪影")
        if rate >= 0.85 or rate <= 0.15:
            print(f"  但后列命中率 {rate:.0%} 偏离随机过半 → 提示位置偏好，按 #21 体例降级")
        else:
            print(f"  后列命中率 {rate:.0%} 在随机带内（纯位置驱动应接近 100%）")

    # 探索组定性记录
    if explore:
        print("\n== 探索组（只听不判，结论进 §6.16 生态位措辞）==")
        for blk in explore:
            print(f"  {blk}/")
            for r, a, b, ans in explore[blk]:
                if r is None:
                    print(f"    {ans}")
                else:
                    print(f"    轮 {r}（{a} vs {b}）：{ans}")

    if args.md:
        print("\n== 登记表用 Markdown ==")
        print("| 块 | 对照 | 选变体 | 档位 |")
        print("|---|---|---|---|")
        for blk, arms, vw, n, t, _m in rows:
            print(f"| {blk} | {arms} | {vw}/{n} | {t} |")
    return 0


if __name__ == "__main__":
    sys.exit(main())
