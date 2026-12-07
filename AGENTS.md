# AGENTS.md

C99 离线音频混音算法对比/A-B 试听工具，仅依赖 libm，不是实时混音库。入口 `src/main.c`（指标、WAV I/O、合成素材、表格输出、`main()`）；被测算法在 `src/mix_algos.{c,h}`，前瞻限幅器与 float 参考链路在 `src/limiter.{c,h}`。源码注释、README、CLI 输出均为中文；新增注释和文档用中文，标识符用英文。

## 构建与验证

- `cmake -S . -B build` 配置、`cmake --build build` 构建 `build/audio_mix`（`-O2 -std=c99 -Wall -Wextra -pedantic`，保持零警告）；源文件显式登记在 `CMakeLists.txt` 的 `SRCS`（算法模块另列 `ALGO_SRCS`，不变量测试与两个可执行文件共用），新增 `.c` 要同步登记。构建契约见 `docs/adr/0006-cmake-build-system.md`。
- 同一条 `cmake --build build` 也构建 `build/audio_mix_debug`（`-O0 -g` + ASan/UBSan，独立 target，与 release 对象互不覆盖）；改算法、缓冲区或索引后运行 `build/audio_mix_debug --sec 1 --outdir /tmp/opencode/amix_check_dbg`。
- 冒烟已进 ctest：`cmake --build build --target test` 一条命令跑完七条（合成素材 `--sec 1` 与 WAV 输入路径，release 与 debug 各两条；第五条 `invariants` 是 `tests/invariants.c` 的不变量回归，含 §2.8 判据、ADR-0008 镜像形式与 mono 适配层恒等性；第六条 `snapshot` 是 `--sec 2 --no-match` 全表指标对基准快照的逐字节比对；第七条 `stereo` 是立体声信号层回归，核节目 L/R 为 2 声道、mono 链仍写单声道、去相关是活的、宽度 0 收回单声道），失败非零退出，产物落 `build/smoke*`、`build/snapshot/` 与 `build/stereo/`。仓库仍无 CI。
- **快照锁**（票 #51）：`tests/baseline/snapshot_sec2_nomatch.tsv` 是旧 17 条链路的指标基准，容差 0。改算法、缓冲区或指标口径后如果 snapshot 红了，先确认漂移是故意的；要更新基准就重跑 `build/audio_mix --sec 2 --no-match --outdir /tmp/snap --snapshot` 并把 `/tmp/snap/snapshot.tsv` 拷回去，**在提交信息里说明为什么漂移**。
- 不变量测试（`tests/invariants.c`）只走公开 API + 直流输入取解析解，覆盖：`[17]` 阈值下提升量 = 解析式（−30 dBFS → +9.0 dB）、阈值上单位增益、镜像恒等式 `up(xG) = −down(2T−xG)`；`[16]` 逐样本 `g ≤ 1`、`[17]` 逐样本 `g ≥ 1`。改这两条链路后先跑它。
- **变异验证的坑**：故意改坏源码验测试后，必须确认 `cmake --build build` 真的成功（不要用 `grep -E "error"` 静默掉失败），否则跑的是旧二进制，会得出「测试没抓住」或「数字对不上」的假结论。稳妥做法是改坏后 `rm -rf build` 重建、验完再完整重建一次。
- 输出目录默认 `audio_mix_out/`（手动跑时），`build/` 与输出均被 gitignore。WAV 是生成物，可能残留旧命名文件；当前文件名以 `main()` 的 `algos[]` 为准。

## 代码地图

`src/main.c` 按编号分节：0 工具、3 指标、4 WAV I/O、5 合成素材、6 表格输出、7 `main()`。算法语义和指标定义见 `README.md` 与入口文件头注释：

- `src/mix_algos.c`：逐样本公式（线性硬饱和、平均、防削波、contra、tanh 软饱和、μ/A 律对照），签名统一；
- `src/limiter.c`：前瞻限幅器状态机（`limiter_t`，不对外暴露）+ 参考链路 `mix_float_limiter`。
- `src/mix_api.{c,h}`：统一签名（`mix_fn` typedef）、平面语义与 mono 适配层 `mix_mono_adapt`。签名契约只写在这一处，各链路头文件都 include 它。

- 算法统一签名：`long fn(const int16_t *const *in, int nin, float *const *out, int nch, int n, void *ctx)`（契约见 `src/mix_api.h`）。输入 int16 平面、输出 float `[-1,1]` 平面，均非交错；返回钳位样本数。旧 17 条恒 `nin=2` / `nch_out=1`（单声道冻结），只读 `in[0]`/`in[1]`、只写 `out[0]`。
- 新增逐样本公式：`src/mix_algos.c` 实现 + `src/mix_algos.h` 声明；改限幅器链路则动 `src/limiter.c`。两者都要在 `main()` 的 `algos[]` 登记（名称、输出文件名、函数、ctx、`nin`、`nch_out`），并同步 `nalgo`、数组容量和 README 的算法表。
- 节目素材指标在响度对齐之后计算：`measure()` 的 `resid_db` 吸收整体增益；`resid_shape()` 再剥离 10 ms 慢变增益，用于公平比较限幅器。
- 限幅器统计在双音测试前存入 `lim_hard_prog/lim_avg_gain/lim_min_gain`，因为 `ctx` 会被双音测试复用并覆盖；调整这段顺序会静默改变表格输出。
- WAV 输入仅支持 16-bit PCM 单/双声道（双声道取 L/R 平均），两路必须同采样率，取较短长度。算法返回未量化的 float，最终 16-bit 转换统一走 `to_pcm16()`；逐样本公式内部的钳位是算法语义，并用于统计钳位样本数。
- WAV 输出：链路声道数少于节目声道数（`prog_nch`）时，mono 链路走 `mix_mono_adapt` 扇出；WAV 格式跟**链路**的 `nch_out` 走（mono 链恒写单声道），不跟 `prog_nch` 走。立体声交错由 `wav_write_stereo` 写。
- 立体声主跑：`--stereo`（等价 `prog_nch=2`），两路输入平面变成节目 L/R（L = 两个源的和，R = L 的去相关副本，见 `stereo_pair()`）；`--stereo-width W` 调宽度系数（0 = 收回单声道）。默认 mono 路径与快照基准逐位一致。**限制**：WAV 输入仍走 `wav_read_mono`（立体声原件会被下混），所以 `--stereo a.wav b.wav` 是把两路 mono 当作 L/R；真立体声读取是 #55。

## 约定

- 默认响度对齐到 -18 dBFS 且只衰减不提升；`--no-match` 看真实电平。调算法时避免用对齐增益掩盖电平问题。
- 保持现有风格：C99、4 空格缩进、块首声明、`static` 函数；不引入第三方库或新的运行时依赖，构建入口唯一为 CMake（见 `docs/adr/0006-cmake-build-system.md`）。
- 表格里的 `-inf` 表示完全线性（残差为零），不是错误。

## Agent skills

- **Issue tracker**：GitHub Issues（`wt159/audio_mix_alg`），用 `gh`；见 `docs/agents/issue-tracker.md`。
- **Triage labels**：默认五标签，与 canonical 角色同名；见 `docs/agents/triage-labels.md`。
- **Domain docs**：single-context，根 `GLOSSARY.md` + `docs/adr/`，懒创建；见 `docs/agents/domain.md`。
