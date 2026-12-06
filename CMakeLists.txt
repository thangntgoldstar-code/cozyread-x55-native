cmake_minimum_required(VERSION 3.16)
project(CozyReadX55 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)

find_package(PkgConfig REQUIRED)
pkg_check_modules(SDL2 REQUIRED sdl2)

# Third-party paths (populated by GitHub workflow or local third_party/)
set(THIRD_PARTY_DIR "${CMAKE_CURRENT_SOURCE_DIR}/third_party")
set(MUPDF_DIR "${THIRD_PARTY_DIR}/mupdf" CACHE PATH "Path to MuPDF source/build")

add_executable(cozyread
  src/main.cpp
  src/App.cpp
  src/BookStore.cpp
  src/Search.cpp
  src/AudioSfx.cpp
  src/Icons.cpp
  src/Gfx.cpp
  src/LibraryView.cpp
  src/ReaderView.cpp
  src/Modals.cpp
  "${THIRD_PARTY_DIR}/nanovg/src/nanovg.c"
  "${THIRD_PARTY_DIR}/miniz/miniz.c"
)

target_include_directories(cozyread PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
  "${THIRD_PARTY_DIR}/nanovg/src"
  "${THIRD_PARTY_DIR}/stb"
  "${THIRD_PARTY_DIR}/miniz"
  "${THIRD_PARTY_DIR}/json/include"
  "${MUPDF_DIR}/include"
  ${SDL2_INCLUDE_DIRS}
)

target_compile_definitions(cozyread PRIVATE
  _GNU_SOURCE
  MINIZ_NO_ZLIB_COMPATIBLE_NAMES
)

# Link MuPDF static archives + SDL2 + GLESv2 + EGL
target_link_libraries(cozyread PRIVATE
  "${MUPDF_DIR}/build/release/libmupdf.a"
  "${MUPDF_DIR}/build/release/libmupdf-third.a"
  ${SDL2_LIBRARIES}
  GLESv2
  EGL
  pthread
  dl
  m
)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(cozyread PRIVATE -O3 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers)
  target_link_options(cozyread PRIVATE -static-libstdc++ -static-libgcc -Wl,--as-needed)
endif()
