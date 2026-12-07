# 六条新链的一手出处核对（票 #54）

> 服务于地图 [#50](https://github.com/wt159/audio_mix_alg/issues/50) 的六条新链路（pan law 三律 / M-S 矩阵 / LR4 交叉 / N 路平均）。
> 核对对象：`next-candidates-survey.md` §2 轴 B / 轴 C / 轴 E 的转述。
> 按 ADR-0008 两类来源裁定：① 条款/公式号的一手文献；② 本仓库构造 + 推导位置。

## 结论摘要

| 问题 | 结论 |
| --- | --- |
| pan law 三律（线性 / −3 dB / −4.5 dB） | **线性律与 −3 dB 等功率律有条款级出处**（Web Audio API §6.3.1 等功率 panning 算法；Hodgson 2010 教材定义 pan pot 为独立增益控制）。**−4.5 dB 折中律查无条款级出处**——Robjohns（Sound on Sound，2016-08；Wayback 快照 2016-07-27）为实践者文献，Hodgson 2010 未给 −4.5 dB 数值，故 −4.5 dB 记「本仓库构造」 |
| M-S 编码矩阵（Blumlein 1931） | **已核原文，有条款级出处**：UK patent 394325 **说明书 p. 2 lines 88–100 及 Claim 6（p. 19）**逐字记载 half the sum / half the difference；由此对应 M=(L+R)/2、S=(L−R)/2。**宽度缩放 k（S 乘 k）查无条款级出处**，故记「本仓库构造」。原报告所谓「专利 §5 Matrix processing of stereo signals」为误引，已删除 |
| Linkwitz-Riley 4 阶交叉 | **已核作者刊载的论文全文影像，三条核心论断均有原文依据**：Linkwitz 1976 p. 6「OPTIMUM CROSSOVER FUNCTION」明确写相同 Butterworth 级联、交叉点各 −6 dB、和为 unity；Eq(35) 及 p. 7「AUDIBILITY OF DELAY DISTORTION」明确写全通、幅度为 1、和信号相位随频率变化。不再以 Wikipedia 作证 |
| N 路等权平均 | **查无条款级出处**——按 ADR-0008 第 ② 类「本仓库既有」惯例处理，与 [1]–[4]、[6] 同列 |

---

## 1. pan law 三律

### 1.1 线性 pan law（中点 −6 dB）

**出处类别**：① 条款/公式号

**一手来源**：Hodgson, Jay. *Understanding Records: A Field Guide to Recording Practice*. Continuum, 2010. p. 162–163.

> "Pan pots split audio signals into left and right channels, each equipped with its own discrete gain (volume) control."

**推导**：线性律即两通道独立增益，中点时各通道增益 0.5（−6 dB），总功率 0.25 + 0.25 = 0.5（−3 dB），但峰值电压和为 1.0（0 dB）。这是「constant voltage」律，中点 −6 dB 指单通道衰减。

**登记建议**：公式出处写「Hodgson 2010, p. 162–163（pan pot 为独立增益控制）」，推导位置写「线性律即两通道独立线性插值，中点单通道 −6 dB，见本报告 §1.1」。

### 1.2 −3 dB 等功率 pan law（constant power）

**出处类别**：① 条款/公式号

**一手来源**：W3C. *Web Audio API 1.1*, §6.3.1「PannerNode 'equalpower' Panning」. <https://webaudio.github.io/web-audio-api/#panning-algorithm>

> 算法定义：输入方位角 azimuth，计算 x = (azimuth + 90) / 180，然后 gainL = cos(x · π/2)，gainR = sin(x · π/2)。

**验证**：中点 azimuth = 0 → x = 0.5 → gainL = cos(π/4) = √2/2 ≈ 0.707（−3 dB），gainR = sin(π/4) = √2/2 ≈ 0.707（−3 dB）。功率和 = 0.5 + 0.5 = 1.0（0 dB），即**中点声功率恒定**。

**立法本义**：Web Audio 规范未 explicitly 陈述「听感恒定」或「声功率恒定」的立法理由，但算法名称 `equalpower` 与数学性质（cos² + sin² = 1）明确指向**功率恒定**。Hodgson 2010 教材亦将 pan law 分为 constant voltage / constant power / compromise 三类（p. 163）。

**登记建议**：公式出处写「W3C Web Audio API 1.1 §6.3.1（equalpower panning 算法，gainL = cos(x·π/2), gainR = sin(x·π/2)）」，并注「中点单通道 −3 dB，功率和恒定 0 dB」。

### 1.3 −4.5 dB 折中律

**出处类别**：② 本仓库构造

**检索记录**：
- 关键词：`"pan law -4.5dB"`、`"compromise pan law"`、`"4.5 dB center attenuation"`。
- 库：DuckDuckGo、Google Scholar、AES e-library。
- 结果：只找到实践者技术文章，未找到给出该数值的 AES 论文或标准条款。已核正文及存档：**Hugh Robjohns, "Q. What pan-law setting should I use?", *Sound on Sound*, Published August 2016**，[现页面](https://www.soundonsound.com/sound-advice/q-what-pan-law-setting-should-use)；[Wayback Machine 2016-07-27 10:41:36 快照](https://web.archive.org/web/20160727104136/https://www.soundonsound.com/sound-advice/q-what-pan-law-setting-should-use)。本次直接读取了快照正文，原报告的失效链接与占位式存档链接已替换。

**Robjohns 原文引语**（2016-08，正文直接核对）：

> "Most mixing consoles and a great many DAWs employ a compromise option of 4.5dB centre attenuation, which is half-way between the two previous ideals. The idea is to present a very reasonable compromise with only minor level variations as a source is panned across the sound stage, regardless of the listening format."

**分析**：Robjohns 是 Sound on Sound 技术编辑，属**实践者文献**（practitioner literature），按票 #54 要求「禁止拿实践者博客当条款级出处」，故 −4.5 dB 不得引 Robjohns 为条款级来源。该文把「两个 previous ideals」说明为扬声器重放时 −3 dB、单声道电相加时 −6 dB；这能说明折中的经验动机，不能升级为标准条款。Hodgson 2010 教材提到「compromise」类别但未给具体数值。

**结论**：−4.5 dB 折中律**查无条款级出处**。本票只确认事实：线性律与等功率律分别采用 −6 dB、−3 dB 中点衰减；−4.5 dB 是两者之间的经验折中值，Robjohns 未指明最初提出者或首次采用年代。具体函数构造不在本调研票中发明，交由 §2.9 门槛票裁定。

**登记建议**：公式出处写「本仓库构造——−4.5 dB 为线性律与等功率律之间的经验折中值，检索与事实核对见 `docs/research/batch5-sources.md` §1.3；具体构造与推导由 §2.9 门槛票裁定」。

---

## 2. M-S 编码矩阵

### 2.1 Blumlein 1931 原始专利

**出处类别**：① 条款/公式号

**一手来源**：UK Patent 394,325. "Improvements in and relating to Sound-transmission, Sound-recording and Sound-reproducing Systems". Alan Dower Blumlein. Application date: 14 December 1931. Accepted: 14 June 1933.

**原文入口与核对范围**：
- [Google Patents GB394325A](https://patents.google.com/patent/GB394325A/en)：国家专利局摘要明确写 "the current in the upper output channel is half the sum of the two inputs whereas that in the lower output channel is half the difference in the inputs"。
- [完整专利说明书扫描页 p. 2](https://www.pspatialaudio.com/blumlein_patent_Page_02.jpg)、[p. 19（Claims 起页）](https://www.pspatialaudio.com/blumlein_patent_Page_19.jpg)：逐行核对了印刷页码与行号。
- [OCR 全文 PDF 的 Wayback 快照（2024-12-29）](https://web.archive.org/web/20241229162255id_/https://adfest.pl/a/GB394325A(OCR).pdf)：供全文检索；定位以扫描页为准。

**说明书 p. 2 lines 88–100（逐字）**：

> "These are arranged so that the current flowing into the summation channel will represent half the sum, or the mean, of the currents flowing in the two original channels, while the current flowing into the difference channel will represent half the difference of the currents in the original channels."

**Claim 6，说明书 p. 19 lines 65–75（逐字）**：

> "A system of sound transmission, wherein impulses from two microphones transmitted over individual channels are adapted to interact whereby two sets of impulses are further transmitted consisting in half the sum and half the difference respectively of the original impulses, said impulses being thereafter modified as herein described and fed to loud speakers whereby the sound is to be reproduced."

**定位纠正**：原报告写的「专利第 5 节 Matrix processing of stereo signals」**不是 Blumlein 专利原文的节标题**，而是 Wikipedia 条目的段名，现已删除。原文的条款级出处是上述**说明书 p. 2 与 Claim 6**，不是「第 70 条 claims」。

**编码矩阵**：说明书中的 "half the sum" 与 "half the difference" 直接对应：
- M = (L + R) / 2
- S = (L − R) / 2

**解码矩阵**：同页 lines 110–119 写 "combined and re-separated by the same process"，接着写两最终通道分别为 "the sum of these voltages" 与 "the difference between these voltages"。对 M/S 作和差，并吸收公共的 2 倍缩放，即：
- L = M + S
- R = M − S

**登记建议**：公式出处写「UK Patent 394,325 (1931), 说明书 p. 2 lines 88–100、110–119；Claim 6（p. 19）——half the sum / half the difference 及再次 sum / difference 分离，对应 M=(L+R)/2、S=(L−R)/2 与 L=M+S、R=M−S」。

### 2.2 宽度缩放 k（S 乘 k）

**出处类别**：② 本仓库构造

**检索记录**：
- 关键词：`"mid-side width"`、`"stereo widening S gain"`、`"MS matrix width parameter"`
- 库：DuckDuckGo、GitHub（FFmpeg、JUCE、Faust）
- 结果：**查无条款级出处**。Blumlein 专利未将宽度参数化；实践文献有实现级先例但无公式条款。

**实现级先例**（非条款级，仅供佐证）：
- FFmpeg `libavfilter/af_stereotools.c`：`mlev` / `slev` 参数独立控制 M/S 电平，可组合出宽度效果，但非显式「width = k · S」参数。
- JUCE `juce_dsp` 模块：无显式 width 参数，需用户自行矩阵。

**结论**：宽度缩放 k（S 乘 k）是**本仓库构造**。Blumlein 专利提供的是固定和差矩阵，未给出 `S' = k·S` 这一形式的宽度参数。实践文献中的宽度控制多为独立 M/S 增益或插件厂商自定义参数，无统一公式条款。

**登记建议**：公式出处写「本仓库构造——在 Blumlein 矩阵基础上引入宽度参数 k：S' = k · S，解码 L' = M + k·S, R' = M − k·S。推导位置见本报告 §2.2；基础矩阵的一手出处为 Blumlein 专利说明书 p. 2 及 Claim 6，宽度参数化无条款级出处」。

---

## 3. Linkwitz-Riley 4 阶交叉

### 3.1 原始出处

**出处类别**：① 条款/公式号

**一手来源**：Linkwitz, Siegfried H. "Active Crossover Networks for Noncoincident Drivers". *Journal of the Audio Engineering Society*, Vol. 24, No. 1, pp. 2–8, January/February 1976.

**Linkwitz 官方出版物列表**：<https://www.linkwitzlab.com/publications.htm> 第 17 项

> "This paper is the origin of the 'Linkwitz-Riley' crossover."

**AES e-library**：<https://www.aes.org/e-lib/browse.cfm?elib=2649>

**正文核对说明**：不是只读 AES 摘要。本次已逐页读取作者在 Linkwitz Lab 刊载的 **1976 论文全文影像**：[论文页索引](https://www.linkwitzlab.com/JAES/jaes_papers76.htm)。本报告页码采用 **JAES 印刷页码 pp. 2–8**；网站影像文件名 `active_xo-1.png` 至 `active_xo-14.png` 每两页连续编号（例如 `active_xo-10.png` 是 JAES p. 6，`active_xo-12.png` 是 JAES p. 7）。

**通行引用**：Linkwitz 1976 为原始论文。原论文 p. 6 写 "It has been pointed out by R. Riley that the cascade of two identical Butterworth filters will meet all the above requirements"，因此不能把 Riley 的贡献写成「Riley 1984 独立论文」；本报告不引用未核实的 1984 文献。

### 3.2 LR4 的正确构造

**出处类别**：① 条款/公式号（已核论文正文，不再使用 Wikipedia 充当出处）

**一手来源**：Linkwitz 1976，**JAES p. 6，OPTIMUM CROSSOVER FUNCTION；Eqs. (33)–(35)**，[作者刊载原文影像](https://www.linkwitzlab.com/medien/JAES/active_xo-10.png)。

> "It has been pointed out by R. Riley that the cascade of two identical Butterworth filters will meet all the above requirements."

> "For example, cascading two first-order Butterworth filters to obtain a second-order, 12-dB per octave slope crossover network: ... The resulting network is an all-pass filter."

原文 Eq. (33) 给出一阶 Butterworth 低通平方：

```text
F_L = 1 / (1 + s_n)^2                                                (33)
```

Fig. 5(b) 及正文随后明确讨论 "24-dB per octave filter function"。把相同构造再用于二阶 Butterworth，即：

```text
L(s) = 1 / (s_n^2 + sqrt(2) s_n + 1)^2
H(s) = s_n^4 / (s_n^2 + sqrt(2) s_n + 1)^2
```

这正是 **LR4 = 两个相同的二阶 Butterworth 节级联**，不是四阶 Butterworth。作者后来在 [Crossovers 页 §B item 6](https://www.linkwitzlab.com/crossovers.htm) 也以归一化形式逐式写出：

> "4th order Linkwitz-Riley filter (24 dB/oct, LR4) by squaring H3"

> "HP4 = s^4 / (s^2 + 1.41s + 1)^2 and LP4 = 1 / (s^2 + 1.41s + 1)^2"

### 3.3 交叉点 −6 dB 与同相相加全通平坦

**出处类别**：① 条款/公式号（已核论文正文）

**交叉点与求和**——Linkwitz 1976，**JAES p. 6，OPTIMUM CROSSOVER FUNCTION 要求 (1)–(3)**：

> "The phase difference ... between the drive signals at the crossover frequency has to be zero in order to avoid tilting in the radiation pattern."

> "The output amplitude from the high-pass and low-pass section has to be 6 dB down at the crossover frequency so that the sum of the two is unity and no peaking occurs."

**幅度平坦但相位变化**——Linkwitz 1976，**JAES p. 7，AUDIBILITY OF DELAY DISTORTION**，[作者刊载原文影像](https://www.linkwitzlab.com/medien/JAES/active_xo-12.png)：

> "The optimum network has all-pass characteristics. The amplitude response is unity, but the phase of the summed signal changes with frequency. The network has a frequency-dependent group delay."

**与 Butterworth 的差别**——Linkwitz 1976，**JAES p. 4，Eqs. (19)–(22)**，[作者刊载原文影像](https://www.linkwitzlab.com/medien/JAES/active_xo-6.png)：二阶 Butterworth 高低通**同相**相连时，

> "If the drivers are connected in phase, the combined output will cancel at the crossover frequency ... For the out-of-phase connection a 3-dB rise in frequency response results at the crossover frequency."

因此：
1. **交叉点 −6 dB**：LR4 高、低通各 −6 dB，且同相；二者电压相加为 unity（0 dB），不是各 −3 dB 后再求和。
2. **全通而非透明直通**：幅度响应为 1，但和信号相位随频率变化、群延迟随频率变化。论文 Eq. (5) 也定义 all-pass 为 `F0 = FL(jω) + FH(jω) = 1·e^(jφ(ω))`。这足以支撑「分频再求和是全通、不透明」——「不透明」限定为**非单位相位 / 非零群延迟**，不是幅度染色。
3. **与二阶 Butterworth 分频的差别**：同相二阶 Butterworth 会在交叉点相消；反相连接则出现 +3 dB 峰。LR 构造通过相同 Butterworth 节级联并满足同相条件，避免该峰值。

**登记建议**：公式出处写「Linkwitz, JAES 24(1), 1976：p. 4 Eqs. (19)–(22)（二阶 Butterworth 同相相消 / 反相 +3 dB）；p. 6 OPTIMUM CROSSOVER FUNCTION、Eqs. (33)–(35)（相同 Butterworth 节级联、各 −6 dB、和为 unity）；p. 7 AUDIBILITY OF DELAY DISTORTION（全通、幅度 unity、相位及群延迟随频率变化）」。

---

## 4. N 路等权平均

**出处类别**：② 本仓库构造

**检索记录**：
- 关键词：`"N-channel equal weight average"`、`"N-way mixing average"`、`"multi-channel summing formula"`
- 库：DuckDuckGo、AES e-library、IEEE Xplore
- 结果：**查无条款级出处**。N 路等权平均是基础算术操作，无专门文献条款。

**结论**：按 ADR-0008 第 ② 类「本仓库既有」惯例处理，与 [1]–[4]、[6]（线性相加、平均、防削波、contra、tanh）同列。

**登记建议**：公式出处写「本仓库既有（无文献公式；N 路等权平均为基础算术，实现见 `src/mix_algos.c`）」。

---

## 5. 登记表字段建议措辞汇总

### 5.1 pan law 线性律

> 公式出处：Hodgson, *Understanding Records*, 2010, p. 162–163（pan pot 为独立增益控制）；线性律即两通道独立线性插值，中点单通道 −6 dB。

### 5.2 pan law −3 dB 等功率律

> 公式出处：W3C Web Audio API 1.1 §6.3.1（equalpower panning 算法，gainL = cos(x·π/2), gainR = sin(x·π/2)）；中点单通道 −3 dB，功率和恒定 0 dB。

### 5.3 pan law −4.5 dB 折中律

> 公式出处：**本仓库构造**——−4.5 dB 为线性律与等功率律之间的经验折中值，检索与事实核对见 `docs/research/batch5-sources.md` §1.3；具体构造与推导由 §2.9 门槛票裁定。

### 5.4 M-S 编码矩阵

> 公式出处：UK Patent 394,325 (1931), 说明书 p. 2 lines 88–100、110–119；Claim 6（p. 19）——half the sum / half the difference 及再次 sum / difference 分离，对应 M=(L+R)/2、S=(L−R)/2 与 L=M+S、R=M−S。

### 5.5 M-S 宽度缩放 k

> 公式出处：**本仓库构造**——在 Blumlein 矩阵基础上引入宽度参数 k：S' = k · S，解码 L' = M + k·S, R' = M − k·S。推导见 `docs/research/batch5-sources.md` §2.2；基础矩阵的一手出处为 Blumlein 专利说明书 p. 2 及 Claim 6，宽度参数化无条款级出处。

### 5.6 Linkwitz-Riley 4 阶交叉

> 公式出处：Linkwitz, JAES 24(1), 1976：p. 4 Eqs. (19)–(22)（二阶 Butterworth 同相相消 / 反相 +3 dB）；p. 6 OPTIMUM CROSSOVER FUNCTION、Eqs. (33)–(35)（相同 Butterworth 节级联、各 −6 dB、和为 unity）；p. 7 AUDIBILITY OF DELAY DISTORTION（全通、幅度 unity、相位及群延迟随频率变化）。

### 5.7 N 路等权平均

> 公式出处：本仓库既有（无文献公式；N 路等权平均为基础算术，实现见 `src/mix_algos.c`）。

---

## 6. 取材方法（供复现）

- **Web Audio API**：`https://webaudio.github.io/web-audio-api/#panning-algorithm`（W3C 官方规范，含 §6.3.1 equalpower panning 算法）。
- **Linkwitz 1976 正文**：`https://www.linkwitzlab.com/JAES/jaes_papers76.htm`（作者刊载全文影像）；核心核对页为 `medien/JAES/active_xo-6.png`（JAES p. 4）、`active_xo-10.png`（p. 6）、`active_xo-12.png`（p. 7）。作者 `crossovers.htm` §B item 6 另给出 LR4 归一化 HP4/LP4 公式。本版不再引用 Wikipedia 的 LR 条目。
- **Blumlein patent**：`https://patents.google.com/patent/GB394325A/en`（国家专利局摘要）+ `https://www.pspatialaudio.com/blumlein_patent_Page_02.jpg`（说明书 p. 2）+ `...Page_19.jpg`（Claim 6）。OCR PDF 的 Wayback 快照为 `https://web.archive.org/web/20241229162255id_/https://adfest.pl/a/GB394325A(OCR).pdf`（2024-12-29）；条款定位以扫描页为准。
- **Pan law**：`https://en.wikipedia.org/wiki/Pan_law`（重定向至 Panning (audio)）；Hodgson 2010 教材页码经 Wikipedia 引用确认。
- **−4.5 dB**：Robjohns 2016 年 8 月问答的现页 `https://www.soundonsound.com/sound-advice/q-what-pan-law-setting-should-use` 与 2016-07-27 Wayback 快照均已读取；本版已替换失效的旧 URL 和占位式存档链接。

## 参考文献

1. Hodgson, Jay. *Understanding Records: A Field Guide to Recording Practice*. Continuum, 2010. p. 162–163.
2. W3C. *Web Audio API 1.1*, §6.3.1「PannerNode 'equalpower' Panning」. <https://webaudio.github.io/web-audio-api/#panning-algorithm>
3. UK Patent 394,325. "Improvements in and relating to Sound-transmission, Sound-recording and Sound-reproducing Systems". Alan Dower Blumlein. 1931. 说明书 p. 2 lines 88–100、110–119；Claim 6（p. 19）. [Google Patents](https://patents.google.com/patent/GB394325A/en)；[说明书扫描页索引](https://www.pspatialaudio.com/blumlein_patent.htm).
4. Linkwitz, Siegfried H. "Active Crossover Networks for Noncoincident Drivers". *JAES* **24**(1), 1976, pp. 2–8. p. 4 Eqs. (19)–(22)、p. 6 Eqs. (33)–(35)、p. 7「AUDIBILITY OF DELAY DISTORTION」. [作者刊载论文全文影像](https://www.linkwitzlab.com/JAES/jaes_papers76.htm).
5. Linkwitz, Siegfried H. "Crossovers", §B item 6（LR4 归一化 HP4/LP4 公式）. <https://www.linkwitzlab.com/crossovers.htm>
6. Robjohns, Hugh. "Q. What pan-law setting should I use?". *Sound on Sound*, August 2016. [现页面](https://www.soundonsound.com/sound-advice/q-what-pan-law-setting-should-use)；[Wayback Machine，2016-07-27 10:41:36](https://web.archive.org/web/20160727104136/https://www.soundonsound.com/sound-advice/q-what-pan-law-setting-should-use).
