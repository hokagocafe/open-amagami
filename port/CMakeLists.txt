cmake_minimum_required(VERSION 3.16)
project(open_amagami_port C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# The C runtime is linked into the program, so that nothing has to be installed beside it (docs/DECISIONS.md D-027).
if(MSVC)
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
elseif(MINGW)
  add_link_options(-static -static-libgcc -static-libstdc++)  # the same with MinGW: no libstdc++ or winpthread DLL beside it
endif()

if(ANDROID)
  add_compile_options(-fsigned-char)  # plain char is unsigned on ARM; the code was written where it is signed
  add_link_options(-Wl,-z,max-page-size=16384)
endif()

find_package(Threads REQUIRED)

# Vendored third-party decoder (third_party/clhca/README.md): built as it is, without the project's warnings.
set_source_files_properties(src/third_party/clhca/clhca.c PROPERTIES COMPILE_OPTIONS "$<IF:$<C_COMPILER_ID:MSVC>,/w,-w>")
file(GLOB ATRAC9_SOURCES src/third_party/libatrac9/*.c)  # LibAtrac9 (third_party/libatrac9/README.md), also built as it is
set_source_files_properties(${ATRAC9_SOURCES} PROPERTIES COMPILE_OPTIONS "$<IF:$<C_COMPILER_ID:MSVC>,/w,-w>")

# The script machine: loader, interpreter, built-in classes. No game data in the repository.
add_library(amagami_vm STATIC src/vm.cpp src/loader.cpp src/natives.cpp src/gfx.cpp src/audio.cpp src/cpk.cpp
            src/hca.cpp src/at9.cpp src/skins.cpp src/menu_pointer.cpp src/mouse_menus.cpp src/cursor_art.cpp src/port_settings.cpp src/paths.cpp src/ui_text.cpp src/textwin/text_extract.cpp src/third_party/clhca/clhca.c ${ATRAC9_SOURCES})
target_include_directories(amagami_vm PUBLIC src)
target_link_libraries(amagami_vm PUBLIC Threads::Threads)

set(AMG_FRONT_SOURCES src/sdl_main.cpp src/gl_renderer.cpp src/input.cpp src/dialog_sdl.cpp src/game_import.cpp src/data_check.cpp src/launcher_amagami.cpp
    src/launcher_core.cpp src/dialog.cpp src/launcher_actions.cpp src/launcher_cli.cpp src/launcher_portable.cpp src/launcher_sdl.cpp src/updater.cpp
    src/shortcut.cpp src/update_check.cpp src/net.cpp src/textwin/text_window.cpp src/third_party/imgui/imgui.cpp src/third_party/imgui/imgui_draw.cpp src/third_party/imgui/imgui_tables.cpp
    src/third_party/imgui/imgui_widgets.cpp src/third_party/imgui/backends/imgui_impl_sdl3.cpp src/third_party/imgui/backends/imgui_impl_sdlrenderer3.cpp)

add_executable(amagami_vm_cli src/main.cpp src/route.cpp)
target_link_libraries(amagami_vm_cli PRIVATE amagami_vm)
set_target_properties(amagami_vm_cli PROPERTIES OUTPUT_NAME amagami_vm)
# The port's side of the differential test against the eboot (tools/formula_diff.py); built only when asked for.
# The public tree does not have it.
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/tests/formula_probe.cpp)
  add_executable(formula_probe EXCLUDE_FROM_ALL tests/formula_probe.cpp)
  target_link_libraries(formula_probe PRIVATE amagami_vm)
  if(NOT MSVC)
    target_compile_options(formula_probe PRIVATE -ffp-contract=off)  # as amagami_vm's gfx.cpp
  endif()
endif()
# The OpenGL renderer (D-059) and its headless check against the CPU renderer (AMG_GL_COMPARE=1, gl_compare.hpp), where a
# system SDL3 is found (Linux).
if(NOT WIN32 AND NOT ANDROID)
  find_package(SDL3 CONFIG QUIET)
  if(SDL3_FOUND)
    target_sources(amagami_vm_cli PRIVATE src/gl_renderer.cpp src/gl_compare.cpp)
    target_compile_definitions(amagami_vm_cli PRIVATE AMG_GL=1)
    target_link_libraries(amagami_vm_cli PRIVATE SDL3::SDL3)
    # The playable front end on SDL3 and OpenGL (D-059).
    add_executable(amagami ${AMG_FRONT_SOURCES})
    target_include_directories(amagami PRIVATE src/third_party/imgui)
    target_link_libraries(amagami PRIVATE amagami_vm SDL3::SDL3)
    # The release zip carries libSDL3.so.0 beside the program (tools/package_release.py --os linux); the system's is the fallback.
    set_target_properties(amagami PROPERTIES BUILD_RPATH "\$ORIGIN")
  endif()
endif()
if(ANDROID)
  # The app's native half: SDL's activity loads libmain.so and calls its main (tools/android.sh packs it). AMG_SDL_AAR is
  # SDL's official Android package, unpacked.
  set(AMG_SDL_AAR "" CACHE PATH "SDL3's .aar, unpacked")
  if(AMG_SDL_AAR)
    add_library(amagami SHARED ${AMG_FRONT_SOURCES})
    set_target_properties(amagami PROPERTIES OUTPUT_NAME main)
    target_include_directories(amagami PRIVATE "${AMG_SDL_AAR}/prefab/modules/SDL3-Headers/include")
    target_link_libraries(amagami PRIVATE amagami_vm "${AMG_SDL_AAR}/prefab/modules/SDL3-shared/libs/android.${ANDROID_ABI}/libSDL3.so")
  endif()
endif()
if(WIN32)
  target_link_libraries(amagami_vm_cli PRIVATE winmm)  # MSVC also takes it from a #pragma comment; MinGW needs it named
endif()

if(WIN32)
  # The playable front end: the same SDL3 + OpenGL program as on Linux (D-059); SDL3.dll beside it.
  add_executable(amagami WIN32 ${AMG_FRONT_SOURCES})
  if(MSVC)
    target_link_options(amagami PRIVATE /ENTRY:mainCRTStartup)  # a window program with an ordinary main()
  endif()
  # The program file's icon: our mascot (art/amagami.ico, made by `tools/hokago.py make_ico` from art/icon.svg rendered at
  # 512 pixels). The windows and the shortcuts show the game's own icon instead, taken from the player's copy at run time
  # (shortcut.cpp).
  set(AMG_ICON "${CMAKE_CURRENT_SOURCE_DIR}/art/amagami.ico")
  if(EXISTS "${AMG_ICON}")
    enable_language(RC)
    configure_file(res/amagami.rc.in "${CMAKE_CURRENT_BINARY_DIR}/amagami.rc" @ONLY)
    target_sources(amagami PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/amagami.rc")
    target_compile_definitions(amagami PRIVATE AMG_HAS_ICON=1)
  endif()
  # UTF-8 as the code page and long paths (res/amagami.manifest): folder names with accents or Japanese letters, deep folders.
  if(MSVC)
    target_sources(amagami PRIVATE res/amagami.manifest)
  else()
    enable_language(RC)
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/manifest.rc" "1 24 \"${CMAKE_CURRENT_SOURCE_DIR}/res/amagami.manifest\"\n")
    target_sources(amagami PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/manifest.rc")
  endif()
  target_link_libraries(amagami PRIVATE amagami_vm winmm shell32 ole32 uuid winhttp)
  # SDL3 (src/third_party/sdl3/README.md, D-025, D-059): the library of this build's size (x86 or x64) and its DLL
  # next to the program.
  if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(AMG_ARCH x64)
  else()
    set(AMG_ARCH x86)
  endif()
  if(MSVC)
    set(AMG_SDL "${CMAKE_CURRENT_SOURCE_DIR}/src/third_party/sdl3")
    if(NOT EXISTS "${AMG_SDL}/lib/${AMG_ARCH}/SDL3.lib")
      # The public repository does not carry the library: it is downloaded once, checked against a fixed hash.
      set(AMG_SDL_ZIP "${CMAKE_BINARY_DIR}/SDL3-devel-3.4.18-VC.zip")
      file(DOWNLOAD "https://github.com/libsdl-org/SDL/releases/download/release-3.4.18/SDL3-devel-3.4.18-VC.zip" "${AMG_SDL_ZIP}"
           EXPECTED_HASH SHA256=78d84602ae616cfe26b33a73b7d3b9b6b56e8a6650e53d92c9c6ca938f747acd SHOW_PROGRESS)
      file(ARCHIVE_EXTRACT INPUT "${AMG_SDL_ZIP}" DESTINATION "${CMAKE_BINARY_DIR}/sdl3-download")
      set(AMG_SDL "${CMAKE_BINARY_DIR}/sdl3-download/SDL3-3.4.18")
    endif()
    set(AMG_SDL_INCLUDE "${AMG_SDL}/include")
    set(AMG_SDL_LIB "${AMG_SDL}/lib/${AMG_ARCH}/SDL3.lib")
    set(AMG_SDL_DLL "${AMG_SDL}/lib/${AMG_ARCH}/SDL3.dll")
  else()
    # MinGW, on Windows or cross-built on Linux (cmake/mingw-*.cmake): the official MinGW development package, same release and checks.
    if(AMG_ARCH STREQUAL "x64")
      set(AMG_SDL_TRIPLE x86_64-w64-mingw32)
    else()
      set(AMG_SDL_TRIPLE i686-w64-mingw32)
    endif()
    set(AMG_SDL_TGZ "${CMAKE_BINARY_DIR}/SDL3-devel-3.4.18-mingw.tar.gz")
    if(NOT EXISTS "${CMAKE_BINARY_DIR}/sdl3-download/SDL3-3.4.18/${AMG_SDL_TRIPLE}")
      file(DOWNLOAD "https://github.com/libsdl-org/SDL/releases/download/release-3.4.18/SDL3-devel-3.4.18-mingw.tar.gz" "${AMG_SDL_TGZ}"
           EXPECTED_HASH SHA256=049b9dd711e3fb3f8d84feb998dfec54a75e17cf539c4a80ff4d058d839771cf SHOW_PROGRESS)
      file(ARCHIVE_EXTRACT INPUT "${AMG_SDL_TGZ}" DESTINATION "${CMAKE_BINARY_DIR}/sdl3-download")
    endif()
    set(AMG_SDL "${CMAKE_BINARY_DIR}/sdl3-download/SDL3-3.4.18/${AMG_SDL_TRIPLE}")
    set(AMG_SDL_INCLUDE "${AMG_SDL}/include")
    set(AMG_SDL_LIB "${AMG_SDL}/lib/libSDL3.dll.a")
    set(AMG_SDL_DLL "${AMG_SDL}/bin/SDL3.dll")
  endif()
  target_include_directories(amagami PRIVATE "${AMG_SDL_INCLUDE}")
  target_link_libraries(amagami PRIVATE "${AMG_SDL_LIB}")
  add_custom_command(TARGET amagami POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different "${AMG_SDL_DLL}" "$<TARGET_FILE_DIR:amagami>"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/skins" "$<TARGET_FILE_DIR:amagami>/skins"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/script" "$<TARGET_FILE_DIR:amagami>/script"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/art" "$<TARGET_FILE_DIR:amagami>/art"
    COMMAND ${CMAKE_COMMAND} -E copy_directory "${CMAKE_CURRENT_SOURCE_DIR}/data" "$<TARGET_FILE_DIR:amagami>/data")
endif()

if(TARGET amagami)
  target_include_directories(amagami PRIVATE src/third_party/imgui)
  # The release this build is ("v0.1.3", given by the release workflow); anything else is a development build, which never
  # asks for updates.
  set(AMG_VERSION "dev" CACHE STRING "The release tag this build is")
  target_compile_definitions(amagami PRIVATE AMG_VERSION="${AMG_VERSION}")
endif()

if(MSVC)
  target_compile_options(amagami_vm PRIVATE /W3 /fp:precise)
else()
  # No fused multiply-add: frames are compared pixel by pixel with the reference model.
  target_compile_options(amagami_vm PRIVATE -Wall -Wextra -ffp-contract=off)
endif()
