cmake_minimum_required(VERSION 3.15)
project(nysrf CXX)

set(CMAKE_CXX_STANDARD 17)
add_compile_options(/utf-8 /W3)
add_definitions(-DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -DNOMINMAX)

add_library(ime SHARED
  ime/dllmain.cpp
  ime/reg.cpp
  ime/service.cpp
  ime/pipe_client.cpp
  ime/coretext_bridge.cpp
  ime/cand_ui.cpp
  ime/search_fn.cpp
  ime/nysrf.rc
  ime/ime.def)
set_target_properties(ime PROPERTIES OUTPUT_NAME "nysrf")
# 静态链接 CRT（/MT）。目的：**免装 VC++ 运行库**，新系统解压即用。
# 原来依赖 MSVCP140/VCRUNTIME140/VCRUNTIME140_1 + UCRT，一台干净的 Windows 上
# 输入法 DLL 会因为缺运行库而加载失败（症状：输入法列表里根本没有它）。
# nysrf.dll 与 nysrf_server.exe 之间只通过命名管道传字节，不跨 CRT 边界传对象，
# 所以各自静态链接互不冲突。
set_property(TARGET ime PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
target_compile_options(ime PRIVATE /MT)
target_link_libraries(ime PRIVATE user32 gdi32 advapi32 ole32 oleaut32 uuid gdiplus)
target_include_directories(ime PRIVATE ${CMAKE_SOURCE_DIR})
add_executable(server WIN32
  server/main.cpp
  server/pipe_server.cpp
  server/engine.cpp
  server/engine_internal.cpp
  server/engine_learn.cpp
  server/engine_segment.cpp
  server/engine_sentence.cpp
  server/engine_cand.cpp
  server/engine_dynamic.cpp
  server/dict.cpp
  server/bigram.cpp
  server/shuangpin.cpp
  server/theme.cpp
  server/nysrf_server.rc
  server/candwindow.cpp
  server/settings.cpp
  server/capture.cpp
  server/update.cpp)
set_target_properties(server PROPERTIES OUTPUT_NAME "nysrf_server")
# UIAccess：清单里声明 uiAccess=true。签名并在 Program Files 下运行时，
# 进程进入最高 z-band ZBID_UIACCESS，候选窗才能盖在开始菜单之上。
target_link_options(server PRIVATE "/MANIFESTUAC:level='asInvoker' uiAccess='true'")
set_property(TARGET server PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
target_compile_options(server PRIVATE /MT)
file(STRINGS "${CMAKE_SOURCE_DIR}/tools/version.txt" NYSRF_VERSION_RAW LIMIT_COUNT 1)
string(STRIP "${NYSRF_VERSION_RAW}" NYSRF_VERSION)
target_compile_definitions(server PRIVATE "NYSRF_VERSION=L\"${NYSRF_VERSION}\"")
target_link_libraries(server PRIVATE d2d1 dwrite windowscodecs user32 gdi32 shell32 advapi32 ole32 winhttp)
target_include_directories(server PRIVATE ${CMAKE_SOURCE_DIR})
# 主题随 exe 分发（server 按 exe 目录查找皮肤）
add_custom_command(TARGET server POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory
          ${CMAKE_SOURCE_DIR}/themes $<TARGET_FILE_DIR:server>/themes
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          ${CMAKE_SOURCE_DIR}/tools/version.txt $<TARGET_FILE_DIR:server>/version.txt)

# 常驻隐藏守护进程：登录启动，每 5 秒检查并拉起 nysrf_server.exe
add_executable(watchdog WIN32 tools/watchdog.cpp)
set_property(TARGET watchdog PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
target_compile_options(watchdog PRIVATE /MT)
target_link_libraries(watchdog PRIVATE user32 shell32)

# 单文件安装器 stub：setup.exe = 本程序 + payload.zip + 尾部索引。
# 不用 IExpress：其 WEXTRACT 在本机会报"不支持此系统的簇大小"（CAB 本身完好）。
add_executable(setup_stub WIN32 tools/setup_stub.cpp tools/setup_stub.rc)
set_property(TARGET setup_stub PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
target_compile_options(setup_stub PRIVATE /MT)
target_link_libraries(setup_stub PRIVATE user32 shell32 advapi32)

add_executable(installer_ui WIN32 tools/installer_ui.cpp tools/installer_ui.rc)
set_property(TARGET installer_ui PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
target_compile_options(installer_ui PRIVATE /MT)
target_link_libraries(installer_ui PRIVATE user32 gdi32 comctl32 comdlg32 shell32 ole32 advapi32)

add_executable(enum_tips tests/enum_tips.cpp)
set_target_properties(enum_tips PROPERTIES WIN32_EXECUTABLE OFF)
target_link_libraries(enum_tips PRIVATE ole32 uuid)

add_executable(e2e_tsf tests/e2e_tsf.cpp)
set_target_properties(e2e_tsf PROPERTIES WIN32_EXECUTABLE OFF)
target_include_directories(e2e_tsf PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(e2e_tsf PRIVATE ole32 uuid user32 gdi32)

add_executable(activate_ime tools/activate_ime.cpp)
set_target_properties(activate_ime PROPERTIES WIN32_EXECUTABLE OFF)
target_include_directories(activate_ime PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(activate_ime PRIVATE ole32 uuid)

add_executable(update_check tests/update_check.cpp server/update.cpp)
set_target_properties(update_check PROPERTIES WIN32_EXECUTABLE OFF)
target_compile_definitions(update_check PRIVATE "NYSRF_VERSION=L\"${NYSRF_VERSION}\"")
target_include_directories(update_check PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(update_check PRIVATE winhttp shell32 advapi32)

add_executable(klprobe tools/klprobe.cpp)
set_target_properties(klprobe PROPERTIES WIN32_EXECUTABLE OFF)
target_link_libraries(klprobe PRIVATE user32)

# IMM32 通道（nysrf.ime）。conhost 等传统控制台原生走 IMM32 收键，
# 绕开 TSF 组合首键穿透（cmd 敲 ipconfig 出 iipconfig 的根治）。
# 部署到 System32（x64）/ SysWOW64（x86），键盘布局 E0200804 指向它；
# 候选窗仍由 nysrf_server 绘制。
#
# 注意：**两个架构的构建产物必须用不同的文件名**。以前两个目标都叫 nysrf.ime 且都落在
# 同一个 build\Release 目录里，谁后构建谁覆盖（实测 17304 -> 15872 字节），产物不确定；
# 而且在 x64 树里"ime32"目标其实也是 x64（没有指定 /MACHINE），纯属重复构建。
# 现在按架构只建一个，产物名区分，部署脚本再改成统一的目标名。
if(CMAKE_SIZEOF_VOID_P EQUAL 8)
  add_library(ime_arch SHARED
    ime32/nysrf_ime.cpp
    ime32/nysrf_ime.def
    ime32/nysrf_ime.rc)
  set_target_properties(ime_arch PROPERTIES OUTPUT_NAME "nysrf64" SUFFIX ".ime")
  set_property(TARGET ime_arch PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
  target_compile_options(ime_arch PRIVATE /MT)
  target_link_options(ime_arch PRIVATE /SUBSYSTEM:WINDOWS)
  target_link_libraries(ime_arch PRIVATE user32 imm32)
  target_include_directories(ime_arch PRIVATE ${CMAKE_SOURCE_DIR})
  add_library(ime64 ALIAS ime_arch) # 兼容旧目标名
else()
  add_library(ime_arch SHARED
    ime32/nysrf_ime.cpp
    ime32/nysrf_ime.def
    ime32/nysrf_ime.rc)
  set_target_properties(ime_arch PROPERTIES OUTPUT_NAME "nysrf32" SUFFIX ".ime")
  set_property(TARGET ime_arch PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
  target_compile_options(ime_arch PRIVATE /MT)
  target_link_options(ime_arch PRIVATE /SUBSYSTEM:WINDOWS)
  target_link_libraries(ime_arch PRIVATE user32 imm32)
  target_include_directories(ime_arch PRIVATE ${CMAKE_SOURCE_DIR})
  add_library(ime32 ALIAS ime_arch) # 兼容旧目标名
endif()

# 词库与字频随 exe 分发
add_custom_command(TARGET server POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          ${CMAKE_SOURCE_DIR}/data/dict.bin $<TARGET_FILE_DIR:server>/dict.bin
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          ${CMAKE_SOURCE_DIR}/data/charfreq.txt $<TARGET_FILE_DIR:server>/charfreq.txt
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          ${CMAKE_SOURCE_DIR}/data/enwords.txt $<TARGET_FILE_DIR:server>/enwords.txt
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          ${CMAKE_SOURCE_DIR}/data/t2s.txt $<TARGET_FILE_DIR:server>/t2s.txt
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          ${CMAKE_SOURCE_DIR}/data/t2s_phrases.txt $<TARGET_FILE_DIR:server>/t2s_phrases.txt
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          ${CMAKE_SOURCE_DIR}/data/extra.txt $<TARGET_FILE_DIR:server>/extra.txt
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          ${CMAKE_SOURCE_DIR}/data/s2t.txt $<TARGET_FILE_DIR:server>/s2t.txt
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          ${CMAKE_SOURCE_DIR}/data/s2t_phrases.txt $<TARGET_FILE_DIR:server>/s2t_phrases.txt
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
          ${CMAKE_SOURCE_DIR}/data/bigram.bin $<TARGET_FILE_DIR:server>/bigram.bin)