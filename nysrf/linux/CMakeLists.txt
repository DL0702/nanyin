cmake_minimum_required(VERSION 3.16)
project(nysrf-linux VERSION 1.0.28 LANGUAGES CXX)

# nysrf 拼音输入法 —— Linux 移植
#   · nysrf-core   : 引擎核心（词库 / 切分 / 打分 / 简繁 / 双拼 / bigram），纯 C++17
#   · nysrf-fcitx5 : fcitx5 输入法引擎插件（.so 装到 fcitx5 的 addon 目录）
#   · nysrf-gtk    : GTK3 候选窗（由 fcitx5 通过 DBus 回调驱动）
#
# Windows 侧的 Win32 依赖（窗口 / 命名管道 / 注册表 / TSF）在 Linux 下全部换成：
#   窗口      -> GTK3 候选窗
#   IPC       -> 进程内直接调用（fcitx5 插件与 core 同进程）
#   注册表    -> ~/.config/nysrf/nysrf.conf (INI)
#   TSF       -> fcitx5 InputMethodEngineV2 接口

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

option(NYSRF_BUILD_FCITX5 "构建 fcitx5 插件" ON)
option(NYSRF_BUILD_GTK    "构建 GTK3 候选窗" ON)

# ---------- 引擎核心 ----------
add_library(nysrf-core STATIC
  src/nysrf_engine.cpp
  src/posix_compat.cpp
  # Windows 侧可复用的纯算法实现，通过 include 复用，不改动原文件
  ${CMAKE_CURRENT_SOURCE_DIR}/../server/engine.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../server/engine_internal.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../server/engine_learn.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../server/engine_segment.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../server/engine_sentence.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../server/engine_cand.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../server/engine_dynamic.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../server/dict.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../server/bigram.cpp
  ${CMAKE_CURRENT_SOURCE_DIR}/../server/shuangpin.cpp
)
target_include_directories(nysrf-core PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/../server
  ${CMAKE_CURRENT_SOURCE_DIR}/../ime
)
target_compile_definitions(nysrf-core PUBLIC NYSRF_LINUX=1)

# ---------- 命令行调试工具（不依赖 fcitx5，方便先验证核心可用）----------
add_executable(nysrf-cli src/nysrf_cli.cpp)
target_link_libraries(nysrf-cli PRIVATE nysrf-core)

# ---------- fcitx5 插件 ----------
if (NYSRF_BUILD_FCITX5)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(FCITX5 REQUIRED IMPORTED_TARGET fcitx5core fcitx5utils)
  add_library(nysrf-fcitx5 MODULE src/fcitx5/nysrf_engine.cpp)
  target_link_libraries(nysrf-fcitx5 PRIVATE nysrf-core PkgConfig::FCITX5)
  set_target_properties(nysrf-fcitx5 PROPERTIES PREFIX "")
  install(TARGETS nysrf-fcitx5
          LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}/fcitx5)
  install(FILES packaging/nysrf.conf packaging/nysrf-addon.conf
          DESTINATION ${CMAKE_INSTALL_DATADIR}/fcitx5/addon)
  install(FILES packaging/nysrf.desktop
          DESTINATION ${CMAKE_INSTALL_DATADIR}/fcitx5/inputmethod)
endif()

# ---------- GTK3 候选窗 ----------
if (NYSRF_BUILD_GTK)
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(GTK3 REQUIRED IMPORTED_TARGET gtk+-3.0)
  add_library(nysrf-gtk SHARED src/gtk/candidate.cpp)
  target_link_libraries(nysrf-gtk PRIVATE nysrf-core PkgConfig::GTK3)
  set_target_properties(nysrf-gtk PROPERTIES
                        LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/gtk)
endif()

# ---------- 数据文件 ----------
install(DIRECTORY ../data/ DESTINATION ${CMAKE_INSTALL_DATADIR}/nysrf
        FILES_MATCHING PATTERN "*.bin" PATTERN "*.txt")

include(GNUInstallDirs)
