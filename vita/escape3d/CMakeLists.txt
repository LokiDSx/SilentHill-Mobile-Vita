cmake_minimum_required(VERSION 3.20)
project(silent_hill_escape3d_vita C CXX)   # vitaGL has C++ inside (its GLSL preprocessor)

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

# The software renderer stays in the binary as a fallback, so its entry points get new names and
# src/be_vita.c (the GPU backend) owns the be_* names: it picks the GPU or the software renderer
# when the game starts.
set(SOFT_BE "${ESC_DIR}/host/be_soft.c")
set_source_files_properties(${SOFT_BE} PROPERTIES COMPILE_DEFINITIONS
  "be_init=be_soft_init;be_clear=be_soft_clear;be_draw=be_soft_draw;be_tri=be_soft_tri;be_tex_upload=be_soft_tex_upload;be_tex_free=be_soft_tex_free;be_frame_begin=be_soft_frame_begin;be_frame_end=be_soft_frame_end;be_game_frame=be_soft_game_frame")

add_executable(silent_hill_escape3d
  src/main_vita.c
  src/be_vita.c
  ${ESC_DIR}/host/rt.c
  ${ESC_DIR}/host/hle.c
  ${ESC_DIR}/host/jni.c
  ${ESC_DIR}/host/gles.c
  ${ESC_DIR}/host/tri.c
  ${SOFT_BE}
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
target_compile_definitions(silent_hill_escape3d PRIVATE PC_BUILD=0 UI_TEXT_SCALE=2)

# Optional: another vitaGL build, for example FluxGL. Point FLUXGL_DIR at the folder with
# libvitaGL.a and source/vitaGL.h. Empty: the vitaGL of the VitaSDK.
set(FLUXGL_DIR "" CACHE PATH "vitaGL fork folder (libvitaGL.a + source/vitaGL.h); empty = VitaSDK vitaGL")
if(FLUXGL_DIR)
  if(NOT EXISTS "${FLUXGL_DIR}/libvitaGL.a" OR NOT EXISTS "${FLUXGL_DIR}/source/vitaGL.h")
    message(FATAL_ERROR "FLUXGL_DIR needs libvitaGL.a and source/vitaGL.h: ${FLUXGL_DIR}")
  endif()
  target_include_directories(silent_hill_escape3d BEFORE PRIVATE "${FLUXGL_DIR}/source")
  set(VITA_GL_LIB "${FLUXGL_DIR}/libvitaGL.a")
  message(STATUS "vitaGL: ${FLUXGL_DIR}")
else()
  set(VITA_GL_LIB vitaGL)
endif()

target_link_libraries(silent_hill_escape3d PRIVATE
  vita2d ${VITA_GL_LIB} vitashark SceShaccCg_stub mathneon
  SceGxm_stub SceDisplay_stub SceCtrl_stub SceAudio_stub ScePower_stub SceMotion_stub
  SceKernelDmacMgr_stub
  SceKernelThreadMgr_stub SceProcessmgr_stub SceIofilemgr_stub
  SceAppMgr_stub SceCommonDialog_stub SceSysmodule_stub SceKernelModulemgr_stub SceRtc_stub stdc++ m
)
set_target_properties(silent_hill_escape3d PROPERTIES LINKER_LANGUAGE CXX)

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
