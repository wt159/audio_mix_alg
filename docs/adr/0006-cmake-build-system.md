# 0006 — 构建系统换 CMake：唯一入口、out-of-tree 产物、ctest 冒烟

地图 #28「仓库结构与构建卫生」开图时已裁「换 CMake、删 Makefile」。本 ADR 记录该裁定的论证，并钉死随之生效的六条构建契约，正面回应 `AGENTS.md` L31「不引入新依赖或构建系统」。

**现状（Makefile，22 行）与它买不到的东西。** 六个 `.c`（根 `audio_mix.c` 945 行 + `src/` 五个模块，合计 2104 行）由手写 `SRCS` 六条登记；头文件依赖靠一行穷举五个 `.h`；debug 与 release 对象靠 `.dbg.o` 后缀区分；产物与对象落在源码树，由 `.gitignore` 兜。全量重编实测 **1.15 秒**（三次取中位；首次 5.0 秒含冷缓存）——所以本 ADR 不以速度论证，痛点全在卫生：

1. **新增 `.h` 忘记加进那行穷举 → 增量构建静默复用陈旧对象。** 这是唯一真正危险的一条：链接期不报错，跑出来的指标是旧代码的，而验收看的正是指标表。
2. 新增 `.c` 忘记进 `SRCS` → 链接期 `undefined reference`（ADR-0001 有意如此，可接受，但仍是手工步骤）。
3. 产物、对象、输出混在源码树，靠 `.gitignore` 的六条目兜底。
4. `clean` 要把 release 与 `.dbg.o` 两套对象各列一遍。

**三判据测试（沿用 ADR-0004/0005 体例）：**

1. **难以逆转？** 是，程度要说清：构建入口被 8 处文档引用（`AGENTS.md` L7–L9/L13/L31、`README.md` 编译节、`docs/spec/algo-registry.md` §2.1 与三处「Makefile SRCS 已登记」）与 2 个脚本依赖（`tools/make_listen_package.py:95`、`tools/verify_listen_package.py:56` 硬编码 `REPO/audio_mix`）；换回去要同步改这些，并重新裁定产物路径与 `.gitignore` 口径。改动面大于改动本身。
2. **无上下文费解？** 是，且是决定性的一条：`AGENTS.md` L31 白纸黑字写着「不引入新依赖或构建系统」。没有本 ADR，后来者看到 `CMakeLists.txt` 只能判定有人违规，也无从判断该不该改回去。
3. **真实取舍？** 是。Makefile 零额外依赖、1.15 秒已够快；CMake 用「构建期多一个工具（下限 3.16）」换三样东西：编译器 depfile 自动推导头文件依赖（第 1 条失败模式消失）、out-of-tree 的单一 `build/` 目录、`ctest` 把冒烟变成一条带非零退出码的命令。取舍实质是「构建期依赖」换「不再手写对象图」。

**裁定：六条构建契约。**

1. **`cmake_minimum_required(VERSION 3.16)`**。本工程只用 `add_executable` / `target_link_libraries` / `enable_testing` / `add_test` 这类老语法，3.16 零代价；不为用不上的新语法把下限抬到本机 3.28.3。
2. **generator 不钉**。README 只教 `cmake -S . -B build`，由 CMake 自选（本机落到 Unix Makefiles）；有 Ninja 的人自加 `-G Ninja`。1.15 秒的全量重编不值得为 generator 增加文档面与机器依赖。
3. **目标名沿用 `audio_mix` / `audio_mix_debug`**（不改 `audio_mix_asan`）。名字已被 8 处文档与 2 个脚本引用，改名只赚一个更准的语义，成本是全仓替换。
4. **产物只落 `build/`，不拷回仓库根。** 仓库根不再躺二进制，正是本图要治的卫生问题；代价明确：两个 `tools/*.py` 的 `REPO/audio_mix` 改为 `build/audio_mix`，找不到时的提示从「先 make」改为「先 cmake --build build」。
5. **debug = 独立 target，sanitizer 常开**，不用 `option(ENABLE_SANITIZERS)` + `CMAKE_BUILD_TYPE=Debug`。两个 target 各编一份对象，与现状 `.dbg.o` 独立等价；文档里已有的 `./audio_mix_debug ...` 只需换路径前缀，不必教用户维护第二个构建目录。
6. **冒烟 = `enable_testing()` + `add_test`**，覆盖 release 与 debug 两个 target 的合成素材 `--sec 1` 与 WAV 输入路径，冒烟 WAV 落 `build/smoke/`，不污染仓库根；判据一条命令 `cmake --build build --target test` 全绿。不取 `ctest --test-dir`：它是 3.20 才有的选项（本机 `Help/release/3.20.rst:220` 实查），与第 1 条下限冲突；cmake ≥ 3.20 可直接用，但判据取版本无关写法。源清单**显式 `target_sources` 登记，不用 `file(GLOB ...)`**——沿用 ADR-0001「显式登记、新文件漏编在链接期报错」的裁定，GLOB 正是当时拒绝的 wildcard 的 CMake 等价物。

**与 `AGENTS.md` L31 的正面回应。** 那句话实际想禁的是第三方库与运行时依赖（本工具「仅依赖 libm」的定位），不是构建期工具；写成连构建系统一起禁，就使本次改动字面违规。裁定把 L31 收窄为「不引入第三方库或新的运行时依赖，构建入口唯一为 CMake（见 ADR-0006）」：禁的那条约束一字不减，只把「构建系统」从被禁项里划出去，并补「唯一入口」——防止出现 Makefile 与 CMakeLists.txt 并存的中间态。

**随之作废/改写的既有约定**（口径在此定死，由 CMake 落地票执行）：

- `AGENTS.md` L7–L9「构建与验证」整节 → CMake 命令；「源文件显式列在 Makefile 的 `SRCS`」→「显式登记在 `CMakeLists.txt` 的 `target_sources`」。
- `AGENTS.md` L13「二进制、`*.o` 和输出均被 gitignore」→ `build/` 被 gitignore。
- `AGENTS.md` L31 → 收窄版（见上）。
- `README.md` 编译节（含「或手动：`gcc ...`」那行）→ CMake 等价写法。
- `docs/spec/algo-registry.md` §2.1 判据：「`make` 零警告」→「`cmake --build build` 零警告」；「debug 构建（ASan/UBSan）干净跑完 `--sec 1` 与 WAV 输入路径冒烟」→「`cmake --build build --target test` 全绿」；三处「Makefile SRCS 已登记」→「`CMakeLists.txt` 源清单已登记」。
- `.gitignore`：删 `audio_mix` / `audio_mix_debug` / `*.o`（对象只在 `build/` 内生成），保留 `audio_mix_out/`（手动跑时的默认输出目录），增 `build/`。

**不变的部分**：`docs/research/cc-program-material.md:75` 的 `$ make` 与 ADR-0001 里「Makefile 显式登记 `SRCS`」都是历史叙述，不改；ADR-0001 的裁定由本 ADR 承接（显式登记的原则不变，载体从 `SRCS` 换成 `target_sources`）。
