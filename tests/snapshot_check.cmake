# 快照回归锁（口径 10，票 #51）：
#   跑 `--sec 2 --no-match --snapshot`，把落盘的 snapshot.tsv 与仓库内基准逐字节比对。
#   容差 0——17 行指标任何一位漂移都非零退出。
#
# 为什么不用 `cmake -E compare_files`：它 3.17 才有，本仓库下限 3.16（ADR-0006）。
# 为什么不用 diff：要跨平台（Windows 上没有 diff）。
#
# 用法（由 CMakeLists.txt 的 add_test 传入）：
#   cmake -DEXE=<audio_mix> -DBASE=<基准 tsv> -DOUT=<本次产物 tsv> -P snapshot_check.cmake

cmake_policy(VERSION 3.16)

foreach(v EXE BASE OUT)
    if(NOT DEFINED ${v})
        message(FATAL_ERROR "缺少参数 -D${v}=...")
    endif()
endforeach()

get_filename_component(outdir "${OUT}" DIRECTORY)

execute_process(
    COMMAND ${EXE} --sec 2 --no-match --outdir "${outdir}" --snapshot
    OUTPUT_VARIABLE run_log
    ERROR_VARIABLE  run_err
    RESULT_VARIABLE run_rc)
if(NOT run_rc EQUAL 0)
    message(FATAL_ERROR "快照跑数失败（退出码 ${run_rc}）\n${run_err}")
endif()
if(NOT EXISTS "${OUT}")
    message(FATAL_ERROR "跑数完成但没生成快照文件 ${OUT}\n${run_log}")
endif()

# file(STRINGS) 直接按行取列表：不受换行/空行/CMP0007 影响，也不用 string(REPLACE)。
file(STRINGS "${BASE}" elines ENCODING UTF-8)
file(STRINGS "${OUT}"  alines ENCODING UTF-8)

if(elines STREQUAL alines)
    message(STATUS "快照一致（${BASE}）")
    return()
endif()

list(LENGTH elines en)
list(LENGTH alines an)

# 表头列名：第一行以 # 起头，制表符分隔。
list(GET elines 0 hdr)
string(REGEX REPLACE "^# *" "" hdr "${hdr}")
string(REPLACE "\t" ";" cols "${hdr}")
list(LENGTH cols ncol)

# 逐行、逐列报差异（最多报 8 行，够定位；再多说明是整表重排）。
set(diff "")
set(shown 0)
set(i 0)
while(i LESS en OR i LESS an)
    set(el "")
    set(al "")
    if(i LESS en)
        list(GET elines ${i} el)
    endif()
    if(i LESS an)
        list(GET alines ${i} al)
    endif()

    if(NOT el STREQUAL al)
        if(shown LESS 8)
            set(where "第 ${i} 行")
            if(i EQUAL 0)
                set(where "${where}（表头）")
            else()
                # 行首字段是链路名，带上便于人眼定位
                string(REPLACE "\t" ";" ef "${el}")
                if(ef)
                    list(GET ef 0 name)
                    set(where "${where}（${name}）")
                endif()
            endif()

            # 列级差异：两边都有的行才拆字段，缺行只报整行。
            set(coldiff "")
            if(i GREATER_EQUAL en)
                set(coldiff "\n      基准缺这一行（实得多出 ${al}）")
            elseif(i GREATER_EQUAL an)
                set(coldiff "\n      实得缺这一行（基准为 ${el}）")
            else()
                string(REPLACE "\t" ";" ef "${el}")
                string(REPLACE "\t" ";" af "${al}")
                list(LENGTH ef ne)
                list(LENGTH af na)
                set(j 0)
                while(j LESS ne OR j LESS na)
                    set(x "")
                    set(y "")
                    if(j LESS ne)
                        list(GET ef ${j} x)
                    endif()
                    if(j LESS na)
                        list(GET af ${j} y)
                    endif()
                    if(NOT x STREQUAL y)
                        set(cn "列 ${j}")
                        if(j LESS ncol)
                            list(GET cols ${j} cn)
                        endif()
                        string(APPEND coldiff "\n      ${cn}: 基准 ${x} / 实得 ${y}")
                    endif()
                    math(EXPR j "${j} + 1")
                endwhile()
            endif()

            string(APPEND diff "\n  ${where}${coldiff}")
        endif()
        math(EXPR shown "${shown} + 1")
    endif()

    math(EXPR i "${i} + 1")
endwhile()

message(FATAL_ERROR
    "快照漂移（容差 0）：${OUT} 与 ${BASE} 不一致，共 ${shown} 行不同${diff}")
