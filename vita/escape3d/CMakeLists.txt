cmake_minimum_required(VERSION 3.20)
project(silent_hill_escape3d_vita C)

if(NOT VITA)
  message(FATAL_ERROR "Build this for the PS Vita, with -DCMAKE_TOOLCHAIN_FILE=${VITASDK}/share/vita.toolchain.cmake")
endif()

include("${VITASDK}/share/vita.cmake")

# the shared 3D port: the recompiler, the host layer and the PSP build
set(ESC_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../../escape3d")

file(GLOB ESC_GEN "${ESC_DIR}/recomp/gen/sh_code*.c")
list(APPEND ESC_GEN "${ESC_DIR}/recomp/gen/sh_table.c")
if(NOT EXISTS "${ESC_DIR}/recomp/gen/sh_table.c")
  message(FATAL_ERROR
    "The game library is not recompiled yet.\n"
    "Run: python3 tools/recompile.py <your SilentHill.apk>")
endif()

# the text table and the sound table come from your own APK (tools/make_texts.py,
# tools/make_snd_table.py). Without them the build still runs: no in-game text, no sound.
if(EXISTS "${ESC_DIR}/host/texts.c")
  set(TEXT_SRC "${ESC_DIR}/host/texts.c")
else()
  set(TEXT_SRC src/texts_none.c)
endif()
if(EXISTS "${ESC_DIR}/host/snd_table.c")
  set(SND_SRC "${ESC_DIR}/host/snd.c" "${ESC_DIR}/host/snd_table.c")
else()
  set(SND_SRC "${ESC_DIR}/host/snd_stub.c")
endif()

add_executable(silent_hill_escape3d
  src/main_vita.c
  ${ESC_DIR}/host/rt.c
  ${ESC_DIR}/host/hle.c
  ${ESC_DIR}/host/jni.c
  ${ESC_DIR}/host/gles.c
  ${ESC_DIR}/host/tri.c
  ${ESC_DIR}/host/be_soft.c
  ${ESC_DIR}/host/plat.c
  ${ESC_DIR}/host/app.c
  ${ESC_DIR}/host/ui.c
  ${ESC_DIR}/host/ui2d.c
  ${SND_SRC}
  ${TEXT_SRC}
  ${ESC_GEN}
)

target_include_directories(silent_hill_escape3d PRIVATE
  "${ESC_DIR}/host" "${ESC_DIR}/recomp" "${ESC_DIR}/recomp/gen")
target_compile_options(silent_hill_escape3d PRIVATE -O2 -fno-strict-aliasing)
target_compile_definitions(silent_hill_escape3d PRIVATE PC_BUILD=0)
target_link_libraries(silent_hill_escape3d PRIVATE
  vita2d SceGxm_stub SceDisplay_stub SceCtrl_stub SceAudio_stub ScePower_stub
  SceKernelThreadMgr_stub SceProcessmgr_stub SceIofilemgr_stub
  SceAppMgr_stub SceCommonDialog_stub SceSysmodule_stub m
)

set(VITA_TITLE_ID "SH3D00001")
set(VITA_APP_NAME "Silent Hill - The Escape 3D")
set(VITA_ICON "${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/icon0.png")
set(VITA_LIVEAREA "${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/livearea/contents")

vita_create_self(silent_hill_escape3d_self silent_hill_escape3d UNCOMPRESSED)
if(EXISTS "${VITA_LIVEAREA}/template.xml")
  vita_create_vpk(silent_hill_escape3d.vpk ${VITA_TITLE_ID} silent_hill_escape3d_self
    VERSION 01.00
    NAME ${VITA_APP_NAME}
    FILE "${VITA_ICON}" sce_sys/icon0.png
         "${VITA_LIVEAREA}/template.xml" sce_sys/livearea/contents/template.xml
         "${VITA_LIVEAREA}/bg.png" sce_sys/livearea/contents/bg.png
         "${VITA_LIVEAREA}/startup.png" sce_sys/livearea/contents/startup.png)
elseif(EXISTS "${VITA_ICON}")
  vita_create_vpk(silent_hill_escape3d.vpk ${VITA_TITLE_ID} silent_hill_escape3d_self
    VERSION 01.00
    NAME ${VITA_APP_NAME}
    FILE "${VITA_ICON}" sce_sys/icon0.png)
else()
  vita_create_vpk(silent_hill_escape3d.vpk ${VITA_TITLE_ID} silent_hill_escape3d_self
    VERSION 01.00
    NAME ${VITA_APP_NAME})
endif()
