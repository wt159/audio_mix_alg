# audio_mix_alg

音频混音算法对比 / A/B 试听工具（C99，无第三方依赖）。

布局：`src/main.c` 是入口（指标、WAV I/O、合成素材、表格输出、主流程）；被测算法和参考链路在同一 `src/` 目录：

- `src/mix_algos.{c,h}` — 九个逐样本公式（被测对象，链路 1/2/3/4/6/7/10/11/12）；
- `src/limiter.{c,h}` — 前瞻限幅器与 float 参考链路（链路 5）；
- `src/comp_soft.{c,h}` — 软拐点压缩器（链路 8）；
- `src/comp_variants.{c,h}` — 压缩器五链路：双释放/RMS 侧链/反馈拓扑/侧链 ducking/Upward（链路 13/14/15/16/17）；
- `src/truepeak.{c,h}` — 真峰值检测链与 dBTP 前瞻限幅（链路 9）与 dBTP 指标列。

把一个常被混淆的问题拆开：

- **混音（mixing）** = 线性相加，数学上唯一正确，且可逆；
- **防削波** = 独立的动态处理（限幅器），带时间常数，不是逐样本公式。

文件里保留九个「逐样本公式」作为被测对象（链路 1/2/3/4/6/7/10/11/12），另加**八**条动态链路（[5] float 前瞻限幅、[8] softknee 压缩器、[9] truepeak 真峰值限幅、[13] 双释放压缩器、[14] RMS 侧链压缩器、[15] 反馈型压缩器、[16] 侧链 ducking 压缩器、[17] Upward 压缩器）：

| # | 链路 | 特点 |
|---|------|------|
| 1 | 线性相加 + 硬饱和 | 基准，未过载时比特级无损 |
| 2 | 平均 (a+b)/2 | 完全线性，但每路固定 -6 dB |
| 3 | 防削波 `a+b-ab/M` | 同号压缩、异号线性，零点斜率跳变 |
| 4 | `(a²+b²)/(a+b)` | 对 b 的增量增益恒为 -1，且在 a+b=0 处发散 |
| 5 | float 域 + 前瞻限幅 | 推荐做法：1/√N 预增益 + lookahead limiter |
| 6 | tanh 软饱和 | 奇对称光滑压缩：小信号线性、单调有界，永不硬削波 |
| 7 | 三次软削波 `x-x³/3` | 代数多项式族软饱和：无超越函数、带宽扩展=3（JOS PASP），与 tanh 构成代数 vs 超越对照 |
| 8 | softknee 压缩器 | 软拐点前馈压缩器（JAES 2012 Eq(4)/(15)）：T=-18 dBFS、R=4:1、W=6 dB、10/100 ms，增益只衰减不放大 |
| 9 | truepeak 前瞻限幅 | dBTP 驱动：BS.1770-4 Annex 2 的 4× FIR 检测链看样本间峰，ceiling −1.0 dBTP（EBU R128 §m）；同链路兼作全部算法的 dBTP 指标列 |
| 10 | μ 律对照 | 放大族对照（ADR-0004）：STL 手册连续 μ 律（μ=255），原点斜率 46.0 全程放大、非软削波，与 [11] 构成放大强度 A/B |
| 11 | A 律对照 | 放大族对照：STL 手册连续 A 律（A=87.6），阈下线性段斜率 16.0 仍放大（无透传段），与 [10] 同族对照 |
| 12 | arctan 软削波 | 超越族第三对照面（JOS PASP）：f(x)=(2/π)·arctan((π/2)·x)，α=π/2 原点斜率对齐，C∞ 解析渐近、可逆教学基准，钳位统计恒 0 |
| 13 | 双释放压缩器 | SSL 式程序依赖释放（JAES 2012 Eq(14) decoupled）：τR=100 ms/τA=500 ms，短瞬态后释放快、持续压缩后释放慢，其余沿 [8]。**听感劣于 [8]（票 #27），拒收不入册** |
| 14 | RMS 侧链压缩器 | 检测域 A/B（JAES 2012 Eq(9)）：M=10 ms 滑动平方平均侧链，更接近感知响度、压缩量比峰值侧链略少，其余沿 [8] |
| 15 | 反馈型压缩器 | 拓扑谱系对照（JAES 2012 Eq(18)）：检测器看输出侧，hard knee、attack=0、release 100 ms；反馈型不能做完美限幅（LA-2A 系数学根源）。**听感劣于 [8]（票 #27），拒收不入册** |
| 16 | 侧链 ducking 压缩器 | 混音工艺轴（JAES 2012 §3.1.1 侧链表述）：检测源由 `a+b` 换为 `b`，`out = a·g(b) + b`——只压音乐、人声原样混入；增益只衰减不放大，其余参数沿 [8]。**侧链电平需与阈值匹配**：直插 CC 素材（人声 RMS −23 dBFS）时只闪避 0.19 dB，侧链 +12 dB 后为 −4.63 dB（§6.16 有扫描表） |
| 17 | Upward 压缩器 | 增益方向轴（本仓库构造，ADR-0008）：Eq(4) 镜像形式 `cdB_up(xG) = −cdB_down(2T − xG)`，阈值下提升、阈值上单位增益；不设提升上限，代价以最大提升量（+161.7 dB）呈现；钳位全部来自检测器滞后（§2.8） |

每条链路输出一个 16-bit WAV（响度对齐**只衰减不提升**：高于目标的衰减到 −18 dBFS，两条链都低于目标时保留各自自然电平——需要严格等电平 A/B 时用 `tools/make_listen_package.py` 的 pair-min 拉平），并打印峰值/RMS/波峰因数、钳位样本数、dBTP、波形残差、互调残差等指标。

**还没做的**：17 条链路之外的未覆盖生态位（立体声 / M-S、多频带、LUFS 门控、抗混叠、抖动）、九条轴的覆盖状态与下一批候选排序，见 [`docs/research/next-candidates-survey.md`](docs/research/next-candidates-survey.md)。

## 用法

```
audio_mix                          合成素材，跑全部对比
audio_mix a.wav b.wav              用两路 16-bit PCM WAV 作素材
audio_mix --sec 12 --rate 44100    调整时长与采样率
audio_mix --match -20              响度对齐目标（默认 -18 dBFS）
audio_mix --no-match               关闭响度对齐（听真实电平差）
audio_mix --outdir out             指定输出目录
```

## 编译

```
cmake -S . -B build                 # 配置（有 Ninja 可加 -G Ninja）
cmake --build build                 # release: -O2 -Wall -Wextra -pedantic
cmake --build build --target test   # 四条冒烟：合成素材 + WAV 输入，release/debug 各两条
```

产物都在 `build/`：`build/audio_mix`（release）与 `build/audio_mix_debug`（ASan/UBSan，调试算法问题时用）。删掉 `build/` 即干净重建。构建契约见 `docs/adr/0006-cmake-build-system.md`。

## 指标说明

残差指标：先求 g = argmin ‖y − g·s‖，再取 10·log₁₀(‖y−g·s‖²/‖g·s‖²)，其中 s 是未做任何处理的线性叠加。g 吸收了增益，残差只反映非线性；线性算法残差趋近 −∞。节目素材上还需剥离 10 ms 尺度慢变增益——限幅器改变的是电平（波形局部形状不变），削波改变的是波形，不剥离包络对限幅器不公平。单音双音测试是稳态信号，无需剥离。
