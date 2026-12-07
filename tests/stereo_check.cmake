# 立体声测试信号层回归锁（口径 4/9，票 #52；五批六链后更新，票 #57）。
#
# 锁四件事：
#   ① 节目 L/R 是立体声（2 声道）；旧 17 条 mono 链**仍写单声道文件**
#      —— 这是 #51 点 3 的冻结契约，听感包工具链靠它；
#      五批的 [20]/[21] 是单声道维度的事，也是 1 声道；[18a/b/c]/[19] 才是 2 声道；
#   ② 去相关是活的：默认宽度下，节目文件里有 L ≠ R 的帧；
#   ③ 宽度系数 0 收回单声道：每一帧 L == R（逐字节）。
#
# 只读 WAV 头与数据窗口，不解析整份文件（file(READ ... OFFSET/LIMIT/HEX)）。
#
# 用法：cmake -DEXE=<audio_mix> -DOUT=<工作目录> -P stereo_check.cmake

cmake_policy(VERSION 3.16)

foreach(v EXE OUT)
    if(NOT DEFINED ${v})
        message(FATAL_ERROR "缺少参数 -D${v}=...")
    endif()
endforeach()

set(dir_w1 "${OUT}/w1")
set(dir_w0 "${OUT}/w0")
set(prog "00_src_lr.wav")

# main() 的 MAKE_DIR 只建一层，父目录必须先存在（否则 fopen 失败但退出码仍是 0）
file(MAKE_DIRECTORY "${OUT}" "${dir_w1}" "${dir_w0}")

execute_process(
    COMMAND ${EXE} --stereo --sec 1 --no-match --outdir "${dir_w1}"
    OUTPUT_QUIET ERROR_VARIABLE err
    RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "立体声跑数失败（--stereo，退出码 ${rc}）\n${err}")
endif()

execute_process(
    COMMAND ${EXE} --stereo-width 0 --sec 1 --no-match --outdir "${dir_w0}"
    OUTPUT_QUIET ERROR_VARIABLE err
    RESULT_VARIABLE rc)
if(NOT rc EQUAL 0)
    message(FATAL_ERROR "立体声跑数失败（--stereo-width 0，退出码 ${rc}）\n${err}")
endif()

# ① 声道数：节目 2；旧 17 条（冻结契约）与 [20]/[21] 为 1；[18a/b/c]/[19] 为 2
file(GLOB wavs "${dir_w1}/*.wav")
list(LENGTH wavs nwav)
if(nwav LESS 24)
    message(FATAL_ERROR "产物不全：期望 24 个 WAV（节目 + 23 链），实得 ${nwav}")
endif()

# 第五批里声明 nch_out=2 的四条（pan 三律 + M-S）；其余（含 [20]/[21]）都是 1。
set(stereo_chains
    "18a_pan_linear.wav"
    "18b_pan_equal.wav"
    "18c_pan_compro.wav"
    "19_ms_width.wav")

foreach(w ${wavs})
    get_filename_component(name "${w}" NAME)
    file(READ "${w}" ch OFFSET 22 LIMIT 2 HEX)
    set(want_mono TRUE)
    if(name STREQUAL prog)
        set(want_mono FALSE)          # 节目是立体声
    elseif(name IN_LIST stereo_chains)
        set(want_mono FALSE)          # 立体声链自己产出两声道
    endif()

    if(want_mono)
        if(NOT ch STREQUAL "0100")
            message(FATAL_ERROR "${name} 应为单声道（#51 点 3 的冻结契约，实得 ${ch}）")
        endif()
    else()
        if(NOT ch STREQUAL "0200")
            message(FATAL_ERROR "${name} 应为 2 声道（实得头字节 ${ch}）")
        endif()
    endif()
endforeach()

# ② / ③ 数据窗口逐帧比 L 与 R（16-bit 立体声：每帧 4 字节 = 8 个十六进制字符）
# 窗口取文件中段：素材开头是正弦起点的静音，且 R 声道有延时补零，
# 在那里看 L==R 只能看到「两个零相等」，验不出东西。
set(win_off 96044)   # 44 字节头 + 0.5 s @48 kHz 立体声（48000 帧 × 4 字节）
foreach(tag w1 w0)
    file(READ "${OUT}/${tag}/${prog}" win OFFSET ${win_off} LIMIT 256 HEX)
    string(LENGTH "${win}" wlen)
    if(wlen LESS 8)
        message(FATAL_ERROR "${tag}/${prog} 数据区太短（${wlen} 个十六进制字符）")
    endif()
    math(EXPR frames "${wlen} / 8")

    set(ne 0)
    set(eq 0)
    set(i 0)
    while(i LESS frames)
        math(EXPR off "${i} * 8")
        string(SUBSTRING "${win}" ${off} 4 lch)
        math(EXPR off "${i} * 8 + 4")
        string(SUBSTRING "${win}" ${off} 4 rch)
        if(lch STREQUAL rch)
            math(EXPR eq "${eq} + 1")
        else()
            math(EXPR ne "${ne} + 1")
        endif()
        math(EXPR i "${i} + 1")
    endwhile()

    if(tag STREQUAL "w1" AND ne EQUAL 0)
        message(FATAL_ERROR "默认宽度下前 ${frames} 帧 L 与 R 全相等——去相关没生效")
    endif()
    if(tag STREQUAL "w0" AND ne GREATER 0)
        message(FATAL_ERROR "宽度系数 0 时仍有 ${ne}/${frames} 帧 L != R——收回单声道失败")
    endif()
    message(STATUS "${tag}: 前 ${frames} 帧中 L!=R ${ne} 帧、L==R ${eq} 帧")
endforeach()

message(STATUS "立体声信号层回归通过")
