# Emscripten build of the TinyEXR v3 browser viewer (web/viewer/).
#
# Configure with emcmake so the toolchain is the Emscripten one:
#
#   emcmake cmake -S . -B build -DCMAKE_BUILD_TYPE=MinSizeRel
#   cmake --build build
#
# Produces two ES6 modules:
#   build/exr_viewer.mjs/.wasm      the viewer (all codecs except JPEG XL)
#   build/exr_transcode.mjs/.wasm   lazily loaded JPEG XL -> ZIP transcoder
# The build.sh wrapper copies both next to index.html.

cmake_minimum_required(VERSION 3.13)
project(exr_viewer C)

if(NOT EMSCRIPTEN)
  message(FATAL_ERROR
    "Configure with emcmake, e.g. `emcmake cmake -S . -B build`. "
    "This target only builds with the Emscripten toolchain.")
endif()

# Default to a small build; -Oz is added explicitly below regardless.
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE MinSizeRel CACHE STRING "" FORCE)
endif()

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(TINYEXR_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../..")

# v3 core sources: all of src/*.c except the stdio + freestanding shims (matches
# the Makefile's V3_CORE_SRC), plus the bundled zstd codec.
file(GLOB V3_SOURCES "${TINYEXR_ROOT}/src/*.c")
list(FILTER V3_SOURCES EXCLUDE REGEX "/exr_stdio\\.c$")
list(FILTER V3_SOURCES EXCLUDE REGEX "/exr_freestanding\\.c$")

set(ZSTD_SOURCE "${TINYEXR_ROOT}/deps/zstd/tinyexr_zstd.c")

set(V3_INCLUDES
  "${TINYEXR_ROOT}/include"
  "${TINYEXR_ROOT}/src"
  "${TINYEXR_ROOT}/deps/zstd"
  "${TINYEXR_ROOT}/deps/math")

# Emscripten module shape shared by both outputs.
set(EM_MODULE_OPTS
  "-sMODULARIZE=1"
  "-sEXPORT_ES6=1"
  "-sENVIRONMENT=web"
  "-sFILESYSTEM=0"
  "-sALLOW_MEMORY_GROWTH=1")

# ---------------------------------------------------------------- viewer ---
add_executable(exr_viewer
  exr_viewer_wasm.c
  ${V3_SOURCES}
  ${ZSTD_SOURCE})

target_include_directories(exr_viewer PRIVATE ${V3_INCLUDES})

# Size-first optimization. -Oz on both compile and link; warnings off (the core
# is exercised by its own test suite, not this example build).
target_compile_options(exr_viewer PRIVATE -Oz -w)

set_target_properties(exr_viewer PROPERTIES SUFFIX ".mjs")

target_link_options(exr_viewer PRIVATE
  -Oz
  ${EM_MODULE_OPTS}
  "-sEXPORTED_FUNCTIONS=['_exrv_open','_exrv_close','_exrv_num_parts','_exrv_header_json','_exrv_select','_exrv_select_channels','_exrv_select_ycc','_exrv_level_width','_exrv_level_height','_exrv_decode_block','_exrv_rgba','_exrv_deep_load','_exrv_deep_points','_exrv_deep_count','_exrv_is_spectral','_exrv_spectral_open','_exrv_spectral_open_part','_exrv_spectral_width','_exrv_spectral_height','_exrv_spectral_wavelengths','_exrv_spectral_show','_exrv_spectral_show_component','_exrv_spectral_num_stokes','_exrv_spectral_can_full','_exrv_spectral_is_full','_exrv_spectral_set_full','_exrv_spectral_composite','_exrv_spectral_pixel','_exrv_spectral_pixel_component','_exrv_spectral_has_preview','_exrv_spectral_show_preview','_exrv_free','_malloc','_free']"
  "-sEXPORTED_RUNTIME_METHODS=['HEAPU8','HEAPF32','HEAP32','HEAPU32','UTF8ToString']")

# ------------------------------------------------- JPEG XL transcoder ---
# Loaded on demand by the viewer when it meets an EXR_COMPRESSION_JXL file:
# decodes it with the JXL-enabled library and re-encodes as ZIP. Same
# nanojpxl source list as the Makefile's NANOJPXL_PARTS.
# Decode-only: the viewer never encodes JPEG XL.
set(NANOJPXL_PARTS bits entropy modular decode lossy vardct dct filter)
set(NANOJPXL_SOURCES "")
foreach(part ${NANOJPXL_PARTS})
  list(APPEND NANOJPXL_SOURCES
    "${TINYEXR_ROOT}/deps/nanojpxl/src/nanojpxl_${part}.c")
endforeach()

add_executable(exr_transcode
  exr_viewer_transcode.c
  ${V3_SOURCES}
  ${ZSTD_SOURCE}
  ${NANOJPXL_SOURCES})

target_include_directories(exr_transcode PRIVATE
  ${V3_INCLUDES}
  "${TINYEXR_ROOT}/deps/nanojpxl")
target_compile_definitions(exr_transcode PRIVATE EXR_ENABLE_JXL_DECODE)
target_compile_options(exr_transcode PRIVATE -Oz -w)

set_target_properties(exr_transcode PROPERTIES SUFFIX ".mjs")

target_link_options(exr_transcode PRIVATE
  -Oz
  ${EM_MODULE_OPTS}
  "-sEXPORTED_FUNCTIONS=['_exrv_transcode','_exrv_transcode_free','_malloc','_free']"
  "-sEXPORTED_RUNTIME_METHODS=['HEAPU8','HEAP32']")
