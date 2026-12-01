# 侧链 ducking 与 Upward 压缩器的出处核对（票 #42）

> 服务于地图 [#41](https://github.com/wt159/audio_mix_alg/issues/41) 的两条新链路 `[16]` / `[17]`。
> 核对对象：`next-candidates-survey.md` §2 轴 E / 轴 G 的转述。

## 结论摘要

| 问题 | 结论 |
| --- | --- |
| §3.1 的侧链引语是否逐字存在 | **存在，但定位错了**——在 **§3.1.1**（p. 403），不是 §3.1；原句用的是 `ducker`，所以按 `ducking` 检索全文为 0 |
| upward compression 有没有条款级一手出处 | **没有**。Giannoulis 2012 全文 `upward` / `expand` / `parallel` **各 0 次**；检索到的「upward compression」文献全是实践者博客与词典，无学术条款。`[17]` 必须记「本仓库构造」 |
| 反向 knee 怎么处理 | **有干净答案，不需引文**：Eq(4) 的镜像形式 `cdB_up(xG) = −cdB_down(2T − xG)`，连续、可验证，见 §3 |

**附带收益**：顺带把 `src/comp_soft.c` 的增益计算机与 Eq(4) 逐项对照了一遍，**完全一致**（§4）。

## 1. §3.1.1 侧链表述（逐字）

原文位置：**§3.1.1 "An Alternate Digital Feedback Compressor"，p. 403**。

> Since the side-chain is now fed by the input signal, we could instead feed in an arbitrary signal
> in the side-chain, in order to achieve side-chaining operation (e.g., to implement a ducker or a
> de-esser). A similar technique has been used in analog compressors such as the SSL Bus Compressor
> (by using a slave VCA that mirrors the main VCA's action) and proposed for digital designs [10].

三点必须记进登记表，否则后人会误读：

1. **`ducking` 这个词全文不出现**，论文用的是 `ducker`（仅此 1 处）。调研报告按 `ducking` 检索会得到 0 次，容易误判为「无出处」。
2. **该表述在「alternate feedback compressor」语境**：那里的侧链本来就由输入信号馈入，所以「换成任意信号」是自然延伸。前馈设计（`[8]` 的结构）的侧链同样由输入馈入（§3.1 Fig. 6(a)），把检测器输入从 `a+b` 换成 `b` 是直接类比——但这是**类比**，原文没有为前馈结构单独写这句。
3. **论文只给了「侧链可喂任意信号」这个机制**，没有给 ducking 的公式，也没有给 `out = a·g(b) + b` 这种「闪避后混回侧链信号」的写法。后者是本仓库的工程选择（地图 #41 Notes 已裁定）。

## 2. Upward：否定结论

**Giannoulis 2012 全文不讨论 upward 压缩。** 逐词计数（pdfminer 提取，不分大小写）：

| 词 | 次数 |
| --- | --- |
| `upward` | 0 |
| `expand` | 0 |
| `parallel` | 0 |
| `ducker` | 1 |

论文的动态范围处理只覆盖 downward（§2.2 Eq(2)–(4) 的增益计算机全部围绕「超过阈值才衰减」构造；§2.2 开篇即写 "Once the signal level exceeds the threshold value, it is attenuated according to the ratio"）。

补证检索（2026-12，DuckDuckGo，三组查询）：`"upward compression"` 的结果**全部**是实践者文献——博客、插件厂商教程、音频词典（Amped Studio / iZotope / Unison / Ozgy 等），没有 JAES / DAFx / IEEE 的条款级定义。加学术限定词（`JAES` / `Audio Engineering Society` / `DAFx` / `IEEE`）后结果集退化到 394 字节，即无匹配。

**结论**：`[17]` 的「公式出处」不得写「Giannoulis §2.2 Eq(4) 变体」——那会让读者以为论文里有个「变体」。正确写法是本仓库构造 + 推导，按 5 条基准算法「本仓库既有」的入册惯例处理。

## 3. 反向 knee 的推导（本仓库构造）

### 3.1 论文 Eq(4) 原式

论文 Eq(4) 是**输出电平**形式（p. 400）：

```text
yG = xG                                        2(xG − T) < −W
yG = xG + (1/R − 1)(xG − T + W/2)²/(2W)        2|xG − T| ≤ W
yG = T + (xG − T)/R                            2(xG − T) > W
```

换成**增益**形式 `cdB = yG − xG`：

```text
cdB_down(xG) = 0                              2(xG − T) < −W
cdB_down(xG) = (1/R − 1)(xG − T + W/2)²/(2W)  2|xG − T| ≤ W
cdB_down(xG) = (1/R − 1)(xG − T)              2(xG − T) > W
```

`R > 1` 时 `(1/R − 1) < 0`，故三个分支的增益都 ≤ 0——这是「只衰减」的数学来源。

### 3.2 镜像形式

upward 要的是**阈值下提升、阈值上单位增益**。把输入绕阈值镜像再取负即可：

```text
cdB_up(xG) = −cdB_down(2T − xG)
```

展开成三个分支：

```text
cdB_up(xG) = 0                                2(xG − T) > W      （阈值上：单位增益）
cdB_up(xG) = (1 − 1/R)(T − xG + W/2)²/(2W)    2|xG − T| ≤ W      （拐点区）
cdB_up(xG) = (1 − 1/R)(T − xG)                2(xG − T) < −W     （阈值下：提升）
```

**连续性验证**（`R = 4`，故 `1 − 1/R = 0.75`）：

| 接点 | 下支 / 拐点支 | 拐点支 / 上支 |
| --- | --- | --- |
| `xG = T − W/2` | `0.75·(W/2)` vs `0.75·(W/2 + W/2)²/(2W) = 0.75·W/2` ✓ | — |
| `xG = T + W/2` | — | `0.75·(−W/2 + W/2)²/(2W) = 0` vs 上支 `0` ✓ |

**数值校验**：`R = 4`、`xG = T − 20 dB` → 提升 `0.75 × 20 = 15 dB`。`W = 0` 时退化为硬拐点（阈值下 `(1 − 1/R)(T − xG)`，阈值上 0），与 Eq(4) 的 `W = 0` 退化行为同构。

### 3.3 对实现的两条硬约束

1. **分支条件翻转**：Eq(4) 的「超过阈值才动作」变成「低于阈值才动作」，不是简单取负。
2. **`comp_soft.c` 的钳位必须反向**：现在 `src/comp_soft.c:130` 是 `if (g_db > 0) g_db = 0;`（只衰减）。upward 要 `if (g_db < 0) g_db = 0;`（增益 ≥ 0）。这一行正是 §2.3「增益只衰减不放大」不变量的实现，也是本图要新开 §2.8 条款的根本原因——**不是换个函数名，是把一条登记表级不变量改向**。

## 4. 附带核对：`src/comp_soft.c` vs Eq(4)

`soft_knee_gain_db()`（`src/comp_soft.c:72`）与论文 Eq(4) 逐项对照，**完全一致**：

| 论文 Eq(4) | `comp_soft.c` |
| --- | --- |
| `2(xG − T) < −W` → `yG = xG`（增益 0） | `over = 2*(xg - T)`；`over < -knee_db` → `return 0` |
| `2\|xG − T\| ≤ W` → `(1/R − 1)(xG − T + W/2)²/(2W)` | `z = xg - T + knee_db*0.5`；`(1/ratio - 1)*z*z/(2*knee_db)` |
| `2(xG − T) > W` → `T + (xG − T)/R`（增益 `(1/R−1)(xG−T)`） | `(1/ratio - 1)*(xg - threshold_db)` |
| `W = 0` 时退化为硬拐点 | `else if (xg <= threshold_db) return 0` |

结论：`[8]` 的实现可原样作为 `[17]` 的基座，只需按 §3.2 加镜像分支并按 §3.3 翻转钳位。

## 5. 登记表字段建议措辞

**§6.16 `[16]` 侧链 ducking 压缩器**

> 公式出处：D. Giannoulis, M. Massberg, J. D. Reiss, "Digital Dynamic Range Compressor Design—A Tutorial and Analysis", JAES 60(6), 2012, **§3.1.1（p. 403）**侧链表述："Since the side-chain is now fed by the input signal, we could instead feed in an arbitrary signal in the side-chain, in order to achieve side-chaining operation (e.g., to implement a ducker or a de-esser)." 增益计算机与检测器沿 [8]（§2.2 Eq(4) / §2.3.3 Eq(15)），仅将检测器输入由 `a+b` 换为 `b`。注：原文该表述在 alternate feedback compressor 语境，用于前馈结构属直接类比；`ducking` 一词全文不出现，原文用 `ducker`。

**§6.17 `[17]` Upward 压缩器**

> 公式出处：**本仓库构造**——Eq(4) 的镜像形式 `cdB_up(xG) = −cdB_down(2T − xG)`（即同一软拐点抛物线绕阈值镜像并取负：阈值下提增益、阈值上单位增益），推导与连续性验证见 `docs/research/ducking-upward-sources.md` §3。**"upward compression" 无条款级学术出处**：Giannoulis 2012 全文 `upward` 0 次，检索所得均为实践者文献，故不引条款，按 5 条基准算法「本仓库既有」的入册惯例处理。

## 6. 取材方法（供复现）

- **PDF 来源**：`https://joshreiss.github.io/documents/2012/GiannoulisMassbergReiss-dynamicrangecompression-JAES2012.pdf`（646 KB，10 页）。
  **注意**：作者旧托管地址 `www.eecs.qmul.ac.uk/~josh/documents/...` 已失效（`ERR_SSL_PROTOCOL_ERROR`，Jina 侧同样报错，非本机网络问题），作者已迁至 GitHub Pages。调研报告 §5 的参考文献本来就记的是 GitHub Pages 地址，本票最初误用了旧地址——**查文献先读仓库已有的参考文献表，不要凭印象拼 URL**。
- **提取**：`pdfminer.high_level.extract_text`（`pdftotext` 未安装）。
- **检索**：`r.jina.ai` 代理 DuckDuckGo HTML 端点（本机 Exa 免费额度 429，Semantic Scholar 亦 429；`fetch_content` 无 provider 配置）。

## 参考文献

1. D. Giannoulis, M. Massberg, J. D. Reiss, "Digital Dynamic Range Compressor Design—A Tutorial and Analysis", *J. Audio Eng. Soc.* **60**(6), 2012, pp. 399–408. §2.2 Eq(4)（p. 400）、§3.1.1（p. 403）。
