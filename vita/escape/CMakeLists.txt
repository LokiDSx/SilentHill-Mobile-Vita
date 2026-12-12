cmake_minimum_required(VERSION 3.20)
project(silent_hill_escape_vita C)

if(NOT VITA)
  message(FATAL_ERROR "Build this for the PS Vita, with -DCMAKE_TOOLCHAIN_FILE=${VITASDK}/share/vita.toolchain.cmake")
endif()

include("${VITASDK}/share/vita.cmake")

# esc_text.c is an optional private line table (not part of the repository)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/esc_text.c")
  set(TEXT_SRC src/esc_text.c)
else()
  set(TEXT_SRC src/esc_text_none.c)
endif()

add_executable(silent_hill_escape
  src/main_vita.c
  src/esc_host.c
  src/jvm.c
  src/midp.c
  src/sound.c
  ${TEXT_SRC}
)

target_include_directories(silent_hill_escape PRIVATE src)
target_compile_options(silent_hill_escape PRIVATE
  -O2 -Wall -Wno-misleading-indentation -Wno-unused-function -Wno-unused-variable
  -Wno-unused-but-set-variable -Wno-unused-parameter)
target_link_libraries(silent_hill_escape PRIVATE
  vita2d
  SceGxm_stub SceDisplay_stub SceCtrl_stub SceAudio_stub ScePower_stub
  SceKernelThreadMgr_stub SceProcessmgr_stub SceIofilemgr_stub
  SceAppMgr_stub SceCommonDialog_stub SceSysmodule_stub m
)

set(VITA_TITLE_ID "ESCA00001")
set(VITA_APP_NAME "Silent Hill - The Escape")
set(VITA_ICON "${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/icon0.png")
set(VITA_LIVEAREA "${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/livearea/contents")

vita_create_self(silent_hill_escape_self silent_hill_escape UNCOMPRESSED)
if(EXISTS "${VITA_LIVEAREA}/template.xml")
  vita_create_vpk(silent_hill_escape.vpk ${VITA_TITLE_ID} silent_hill_escape_self
    VERSION 01.00
    NAME ${VITA_APP_NAME}
    FILE "${VITA_ICON}" sce_sys/icon0.png
         "${VITA_LIVEAREA}/template.xml" sce_sys/livearea/contents/template.xml
         "${VITA_LIVEAREA}/bg.png" sce_sys/livearea/contents/bg.png
         "${VITA_LIVEAREA}/startup.png" sce_sys/livearea/contents/startup.png)
elseif(EXISTS "${VITA_ICON}")
  vita_create_vpk(silent_hill_escape.vpk ${VITA_TITLE_ID} silent_hill_escape_self
    VERSION 01.00
    NAME ${VITA_APP_NAME}
    FILE "${VITA_ICON}" sce_sys/icon0.png)
else()
  vita_create_vpk(silent_hill_escape.vpk ${VITA_TITLE_ID} silent_hill_escape_self
    VERSION 01.00
    NAME ${VITA_APP_NAME})
endif()
