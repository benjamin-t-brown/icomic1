cmake_minimum_required(VERSION 3.21)
project(ICOMIC1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# --- Fetch quickjs-ng (lightweight C11 ES2023 engine) ---
include(FetchContent)
set(QJS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(QJS_ENABLE_ASAN OFF CACHE BOOL "" FORCE)
set(QJS_ENABLE_UBSAN OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(
  quickjs_ng
  GIT_REPOSITORY https://github.com/quickjs-ng/quickjs.git
  GIT_TAG v0.9.0
  GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(quickjs_ng)
target_compile_options(qjs PRIVATE -Wno-error)
if(VITA)
  get_target_property(_qjs_libs qjs INTERFACE_LINK_LIBRARIES)
  if(_qjs_libs)
    list(REMOVE_ITEM _qjs_libs dl -ldl ${CMAKE_DL_LIBS})
    set_target_properties(qjs PROPERTIES INTERFACE_LINK_LIBRARIES "${_qjs_libs}")
  endif()
endif()

set(ICOMIC1_SOURCES native/main.cpp)
if(WIN32)
  list(APPEND ICOMIC1_SOURCES native/app.rc)
endif()

add_executable(${PROJECT_NAME} ${ICOMIC1_SOURCES})
target_include_directories(${PROJECT_NAME} PRIVATE "${CMAKE_SOURCE_DIR}/native")
target_link_libraries(${PROJECT_NAME} PRIVATE qjs)

if(VITA)
  include("${VITASDK}/share/vita.cmake" REQUIRED)
  set(VITA_APP_NAME "Adalais in the Classroom")
  set(VITA_TITLEID  "ICOMIC001")
  set(VITA_VERSION  "01.00")

  target_compile_options(${PROJECT_NAME} PRIVATE -O2 -Wall -Wno-psabi)
  target_link_libraries(${PROJECT_NAME} PRIVATE
    SDL2_image
    SDL2_ttf
    SDL2_mixer
    SDL2
    freetype
    harfbuzz
    freetype
    png
    jpeg
    webpdemux
    webp
    bz2
    vorbisfile
    vorbis
    ogg
    FLAC
    opusfile
    opus
    modplug
    xmp-lite
    z
    m
    pthread
    SceDisplay_stub
    SceCtrl_stub
    SceAudio_stub
    SceAudioIn_stub
    SceSysmodule_stub
    SceGxm_stub
    SceCommonDialog_stub
    SceAppMgr_stub
    SceTouch_stub
    SceHid_stub
    SceMotion_stub
    ScePower_stub
    SceIofilemgr_stub
  )

  vita_create_self(eboot.bin ${PROJECT_NAME})
  vita_create_vpk(${PROJECT_NAME}.vpk ${VITA_TITLEID} eboot.bin
    VERSION ${VITA_VERSION}
    NAME ${VITA_APP_NAME}
    FILE ${CMAKE_SOURCE_DIR}/comic.js comic.js
    FILE ${CMAKE_SOURCE_DIR}/main.compiled.js main.compiled.js
    FILE ${CMAKE_SOURCE_DIR}/native/shim.js shim.js
    FILE ${CMAKE_SOURCE_DIR}/assets/DejaVuSansMono.ttf assets/DejaVuSansMono.ttf
    FILE ${CMAKE_SOURCE_DIR}/assets/img/Comic1 assets/img/Comic1
    FILE ${CMAKE_SOURCE_DIR}/assets/snd/bgm1.ogg assets/snd/bgm1.ogg
    FILE ${CMAKE_SOURCE_DIR}/assets/snd/bgm2.ogg assets/snd/bgm2.ogg
    FILE ${CMAKE_SOURCE_DIR}/assets/snd/bgm3.ogg assets/snd/bgm3.ogg
    FILE ${CMAKE_SOURCE_DIR}/assets/snd/bwow.ogg assets/snd/bwow.ogg
    FILE ${CMAKE_SOURCE_DIR}/native/sce_sys/icon0.png sce_sys/icon0.png
    FILE ${CMAKE_SOURCE_DIR}/native/sce_sys/pic0.png sce_sys/pic0.png
    FILE ${CMAKE_SOURCE_DIR}/native/sce_sys/livearea/contents/bg.png sce_sys/livearea/contents/bg.png
    FILE ${CMAKE_SOURCE_DIR}/native/sce_sys/livearea/contents/startup.png sce_sys/livearea/contents/startup.png
    FILE ${CMAKE_SOURCE_DIR}/native/sce_sys/livearea/contents/template.xml sce_sys/livearea/contents/template.xml
  )
elseif(WIN32)
  target_compile_options(${PROJECT_NAME} PRIVATE -O2 -Wall)
  target_link_libraries(${PROJECT_NAME} PRIVATE
    mingw32 SDL2main SDL2 SDL2_image SDL2_ttf SDL2_mixer
  )
  target_link_options(${PROJECT_NAME} PRIVATE -mconsole)
  add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "${CMAKE_SOURCE_DIR}/comic.js"
      "$<TARGET_FILE_DIR:${PROJECT_NAME}>/comic.js"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "${CMAKE_SOURCE_DIR}/main.compiled.js"
      "$<TARGET_FILE_DIR:${PROJECT_NAME}>/main.compiled.js"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "${CMAKE_SOURCE_DIR}/native/shim.js"
      "$<TARGET_FILE_DIR:${PROJECT_NAME}>/shim.js"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "${CMAKE_SOURCE_DIR}/native/sce_sys/icon0.png"
      "$<TARGET_FILE_DIR:${PROJECT_NAME}>/icon0.png"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
      "${CMAKE_SOURCE_DIR}/assets"
      "$<TARGET_FILE_DIR:${PROJECT_NAME}>/assets"
  )
else()
  target_compile_options(${PROJECT_NAME} PRIVATE -O2 -Wall)
  target_link_libraries(${PROJECT_NAME} PRIVATE
    SDL2main SDL2 SDL2_image SDL2_ttf SDL2_mixer
  )
  add_custom_command(TARGET ${PROJECT_NAME} POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "${CMAKE_SOURCE_DIR}/comic.js"
      "$<TARGET_FILE_DIR:${PROJECT_NAME}>/comic.js"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "${CMAKE_SOURCE_DIR}/main.compiled.js"
      "$<TARGET_FILE_DIR:${PROJECT_NAME}>/main.compiled.js"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "${CMAKE_SOURCE_DIR}/native/shim.js"
      "$<TARGET_FILE_DIR:${PROJECT_NAME}>/shim.js"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      "${CMAKE_SOURCE_DIR}/native/sce_sys/icon0.png"
      "$<TARGET_FILE_DIR:${PROJECT_NAME}>/icon0.png"
    COMMAND ${CMAKE_COMMAND} -E copy_directory
      "${CMAKE_SOURCE_DIR}/assets"
      "$<TARGET_FILE_DIR:${PROJECT_NAME}>/assets"
  )
endif()
