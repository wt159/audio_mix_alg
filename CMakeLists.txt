# 构建契约见 docs/adr/0006-cmake-build-system.md：
# 下限 3.16、generator 不钉、产物只落 build/、debug 为独立 target。
cmake_minimum_required(VERSION 3.16)

project(audio_mix C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)   # -std=c99，不是 gnu99

# 源清单显式登记，不用 file(GLOB)：沿用 ADR-0001「新文件漏编在链接期报错」。
# ALGO_SRCS = 不含 main() 的算法模块（两个可执行文件与不变量测试共用）。
set(ALGO_SRCS
    src/mix_api.c
    src/mix_algos.c
    src/stereo_algos.c
    src/nway.c
    src/mband.c
    src/limiter.c
    src/comp_soft.c
    src/truepeak.c
    src/comp_variants.c
)
set(SRCS
    src/main.c
    ${ALGO_SRCS}
)

# release：-O2，与 Makefile 时代的产物逐字节一致。
add_executable(audio_mix ${SRCS})
target_compile_options(audio_mix PRIVATE -O2 -Wall -Wextra -pedantic)
target_link_libraries(audio_mix PRIVATE m)

# debug：独立 target，sanitizer 常开；与 release 各编一份对象，互不覆盖。
add_executable(audio_mix_debug ${SRCS})
target_compile_options(audio_mix_debug PRIVATE
    -O0 -g -Wall -Wextra -pedantic -fsanitize=address,undefined)
target_link_options(audio_mix_debug PRIVATE -fsanitize=address,undefined)
target_link_libraries(audio_mix_debug PRIVATE m)

# 冒烟：合成素材 --sec 1 与 WAV 输入路径，release 与 debug 各两条。
# 判据一条命令：cmake --build build --target test
enable_testing()

set(SMOKE_DIR ${CMAKE_BINARY_DIR}/smoke)

add_test(NAME synth-release COMMAND audio_mix --sec 1 --outdir ${SMOKE_DIR})
set_tests_properties(synth-release PROPERTIES FIXTURES_SETUP smoke-release)

add_test(NAME wav-release
         COMMAND audio_mix ${SMOKE_DIR}/00_src_a.wav ${SMOKE_DIR}/00_src_b.wav
                 --outdir ${CMAKE_BINARY_DIR}/smoke-wav)
set_tests_properties(wav-release PROPERTIES FIXTURES_REQUIRED smoke-release)

add_test(NAME synth-debug COMMAND audio_mix_debug --sec 1 --outdir ${SMOKE_DIR}-debug)
set_tests_properties(synth-debug PROPERTIES FIXTURES_SETUP smoke-debug)

add_test(NAME wav-debug
         COMMAND audio_mix_debug ${SMOKE_DIR}-debug/00_src_a.wav
                 ${SMOKE_DIR}-debug/00_src_b.wav
                 --outdir ${CMAKE_BINARY_DIR}/smoke-wav-debug)
set_tests_properties(wav-debug PROPERTIES FIXTURES_REQUIRED smoke-debug)

# 不变量：第四批两链的 §2.8 样本级判据与 ADR-0008 镜像形式（票 #44/#47）。
# 只走公开 API + 直流输入取解析解，不依赖内部静态函数。
add_executable(audio_mix_invariants tests/invariants.c ${ALGO_SRCS})
target_compile_options(audio_mix_invariants PRIVATE -O2 -Wall -Wextra -pedantic)
target_link_libraries(audio_mix_invariants PRIVATE m)

add_test(NAME invariants COMMAND audio_mix_invariants)

# 快照回归锁（口径 10，票 #51）：`--sec 2 --no-match` 跑全表，17 行指标与
# 仓库内基准逐字节比对，容差 0。改算法/缓冲区/指标口径后跑它就知道旧 17 条
# 有没有漂移；基准文件 tests/baseline/snapshot_sec2_nomatch.tsv。
add_test(NAME snapshot
         COMMAND ${CMAKE_COMMAND}
                 -DEXE=$<TARGET_FILE:audio_mix>
                 -DBASE=${CMAKE_SOURCE_DIR}/tests/baseline/snapshot_sec2_nomatch.tsv
                 -DOUT=${CMAKE_BINARY_DIR}/snapshot/snapshot.tsv
                 -P ${CMAKE_SOURCE_DIR}/tests/snapshot_check.cmake)

# 立体声测试信号层（口径 4/9，票 #52）：节目 L/R 是立体声、mono 链仍写单声道、
# 去相关是活的、宽度系数 0 收回单声道。
add_test(NAME stereo
         COMMAND ${CMAKE_COMMAND}
                 -DEXE=$<TARGET_FILE:audio_mix>
                 -DOUT=${CMAKE_BINARY_DIR}/stereo
                 -P ${CMAKE_SOURCE_DIR}/tests/stereo_check.cmake)
