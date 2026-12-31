cmake_minimum_required(VERSION 3.16)
project(tinyexr VERSION 3.5.0 LANGUAGES C)

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

option(EXR_USE_THREADS "Enable the optional pthread/threads multithreaded codec path" OFF)
option(EXR_ENABLE_JXL_DECODE "Enable the in-tree JPEG XL decoder" OFF)
option(EXR_ENABLE_JXL_ENCODE "Enable the in-tree JPEG XL encoder" OFF)
option(EXR_BUILD_TESTS "Build the standalone C unit tests" OFF)
set(EXR_DEFLATE "auto" CACHE STRING "zlib backend: auto, libdeflate, or intree")
set_property(CACHE EXR_DEFLATE PROPERTY STRINGS auto libdeflate intree)
set(EXR_ZSTD "libzstd" CACHE STRING "Zstandard codec: libzstd or nanozstd")
set_property(CACHE EXR_ZSTD PROPERTY STRINGS libzstd nanozstd)

# Explicit source list (keep in sync with src/*.c).
set(EXR_SOURCES
  src/exr_attr.c
  src/exr_b44.c
  src/exr_b44_api.c
  src/exr_codec.c
  src/exr_color.c
  src/exr_color_api.c
  src/exr_context.c
  src/exr_context_api.c
  src/exr_convert.c
  src/exr_convert_api.c
  src/exr_core.c
  src/exr_cpu.c
  src/exr_deep.c
  src/exr_deep_api.c
  src/exr_deflate.c
  src/exr_eb1.c
  src/exr_eb1_exr.c
  src/exr_fpnge.c
  src/exr_freestanding.c
  src/exr_gpu_api.c
  src/exr_gpu_cuda.c
  src/exr_half.c
  src/exr_jph.c
  src/exr_jph_block.c
  src/exr_jph_decode32.c
  src/exr_jph_encode.c
  src/exr_jph_packet_encode.c
  src/exr_jph_pixels.c
  src/exr_jph_platform.c
  src/exr_jph_profile.c
  src/exr_jph_readers.c
  src/exr_jph_scalar.c
  src/exr_jph_simd.c
  src/exr_jph_simd_neon.c
  src/exr_jph_wavelet.c
  src/exr_jph_workspace.c
  src/exr_jph_writer.c
  src/exr_jxl.c
  src/exr_jxl_api.c
  src/exr_libdeflate.c
  src/exr_math.c
  src/exr_mip.c
  src/exr_neon_platform.c
  src/exr_piz.c
  src/exr_pxr24.c
  src/exr_reader.c
  src/exr_reader_api.c
  src/exr_resize.c
  src/exr_resize_api.c
  src/exr_rle.c
  src/exr_simd_neon.c
  src/exr_simd_table.c
  src/exr_simd_x86.c
  src/exr_source.c
  src/exr_source_part.c
  src/exr_spectral.c
  src/exr_spectral_fourier.c
  src/exr_stdio.c
  src/exr_thread.c
  src/exr_thread_platform.c
  src/exr_thread_pool_slot.c
  src/exr_tonemap.c
  src/exr_trust_api.c
  src/exr_util_simd_neon.c
  src/exr_util_simd_x86.c
  src/exr_vk_api.c
  src/exr_vk_vulkan.c
  src/exr_writer.c
  src/exr_writer_api.c
  src/exr_zip.c
  src/exr_zstd.c
  src/exr_zstd_exr.c
)

set(EXR_EXTRA_SOURCES "")
set(EXR_DEFS EXR_JPH_ENABLE_AVX2_FOUR_QUAD16=1)
set(EXR_INCLUDE_DIRS
  ${CMAKE_CURRENT_SOURCE_DIR}/include
  ${CMAKE_CURRENT_SOURCE_DIR}/src
  ${CMAKE_CURRENT_SOURCE_DIR}/deps/zstd
  ${CMAKE_CURRENT_SOURCE_DIR}/deps/math
)
set(EXR_LINK_LIBS "")

# ---- Zstandard codec -------------------------------------------------------
if(EXR_ZSTD STREQUAL "nanozstd")
  list(APPEND EXR_EXTRA_SOURCES deps/nanozstd/tinyexr_nanozstd.c)
  list(APPEND EXR_INCLUDE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/deps/nanozstd)
elseif(EXR_ZSTD STREQUAL "libzstd")
  list(APPEND EXR_EXTRA_SOURCES deps/zstd/tinyexr_zstd.c)
else()
  message(FATAL_ERROR "EXR_ZSTD must be libzstd or nanozstd")
endif()

# ---- zlib (DEFLATE) backend ------------------------------------------------
if(NOT EXR_DEFLATE STREQUAL "intree")
  list(APPEND EXR_EXTRA_SOURCES
    deps/libdeflate/lib/adler32.c
    deps/libdeflate/lib/deflate_compress.c
    deps/libdeflate/lib/deflate_decompress.c
    deps/libdeflate/lib/zlib_compress.c
    deps/libdeflate/lib/zlib_decompress.c
    deps/libdeflate/lib/utils.c
    deps/libdeflate/lib/x86/cpu_features.c
    deps/libdeflate/lib/arm/cpu_features.c
  )
  list(APPEND EXR_INCLUDE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/deps/libdeflate)
  list(APPEND EXR_DEFS EXR_USE_LIBDEFLATE EXR_ZLIB_DEFAULT_LIBDEFLATE=1)
endif()

# ---- optional JPEG XL codec (nanojpxl) -------------------------------------
if(EXR_ENABLE_JXL_DECODE OR EXR_ENABLE_JXL_ENCODE)
  foreach(part bits entropy modular decode encode lossy vardct dct filter)
    list(APPEND EXR_EXTRA_SOURCES deps/nanojpxl/src/nanojpxl_${part}.c)
  endforeach()
  list(APPEND EXR_INCLUDE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/deps/nanojpxl)
endif()
if(EXR_ENABLE_JXL_DECODE)
  list(APPEND EXR_DEFS EXR_ENABLE_JXL_DECODE)
endif()
if(EXR_ENABLE_JXL_ENCODE)
  list(APPEND EXR_DEFS EXR_ENABLE_JXL_ENCODE)
endif()

# ---- optional multithreading ----------------------------------------------
if(EXR_USE_THREADS)
  find_package(Threads REQUIRED)
  list(APPEND EXR_DEFS EXR_USE_THREADS)
  if(APPLE)
    list(APPEND EXR_DEFS EXR_THREADS_PTHREAD)
  endif()
  list(APPEND EXR_LINK_LIBS Threads::Threads)
endif()

add_library(tinyexr ${EXR_SOURCES} ${EXR_EXTRA_SOURCES})
add_library(tinyexr::tinyexr ALIAS tinyexr)

target_compile_features(tinyexr PUBLIC c_std_11)
target_compile_definitions(tinyexr PRIVATE ${EXR_DEFS})
target_include_directories(tinyexr PUBLIC
  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>
)
target_include_directories(tinyexr PRIVATE ${EXR_INCLUDE_DIRS})
if(EXR_LINK_LIBS)
  target_link_libraries(tinyexr PUBLIC ${EXR_LINK_LIBS})
endif()
if(NOT MSVC)
  target_link_libraries(tinyexr PUBLIC m)
endif()
set_target_properties(tinyexr PROPERTIES
  OUTPUT_NAME tinyexr3
  VERSION ${PROJECT_VERSION}
  SOVERSION 3
)

# ---- tests ----------------------------------------------------------------
if(EXR_BUILD_TESTS)
  enable_testing()
  foreach(t test_exr_prop test_exr_oom)
    add_executable(${t} test/unit/${t}.c)
    target_link_libraries(${t} PRIVATE tinyexr)
    target_include_directories(${t} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/include)
    add_test(NAME ${t} COMMAND ${t} WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR})
  endforeach()
endif()

# ---- install / package ----------------------------------------------------
install(TARGETS tinyexr
  EXPORT tinyexrTargets
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
)
install(FILES include/exr.h include/exr_gpu.h include/exr_vk.h
  DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

install(EXPORT tinyexrTargets
  FILE tinyexrTargets.cmake
  NAMESPACE tinyexr::
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/tinyexr
)

configure_package_config_file(
  ${CMAKE_CURRENT_SOURCE_DIR}/cmake/tinyexrConfig.cmake.in
  ${CMAKE_CURRENT_BINARY_DIR}/tinyexrConfig.cmake
  INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/tinyexr
)
write_basic_package_version_file(
  ${CMAKE_CURRENT_BINARY_DIR}/tinyexrConfigVersion.cmake
  VERSION ${PROJECT_VERSION}
  COMPATIBILITY SameMajorVersion
)
install(FILES
  ${CMAKE_CURRENT_BINARY_DIR}/tinyexrConfig.cmake
  ${CMAKE_CURRENT_BINARY_DIR}/tinyexrConfigVersion.cmake
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/tinyexr
)

configure_file(${CMAKE_CURRENT_SOURCE_DIR}/cmake/tinyexr.pc.in
  ${CMAKE_CURRENT_BINARY_DIR}/tinyexr.pc @ONLY)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/tinyexr.pc
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/pkgconfig)
