# TinyEXR Makefile
#
#   make            - build the pure-C11 v3 library (build/libtinyexr3.a)
#   make lib        - build the pure-C11 v3 library (build/libtinyexr3.a)
#   make test-c     - build + run the pure-C11 v3 reader unit test (ASan+UBSan)
#   make c11-gate   - compile every src/*.c as strict C11 -Werror (no C++)
#   make fuzz-corpus - replay regression corpus under ASan+UBSan+LSan
#   make fuzz-corpus-asan - same replay with LSan disabled for ptrace sandboxes
#   make clean

CC  ?= gcc
CXX ?= g++
EMCC ?= emcc
EMAR ?= emar
NODE ?= node

CFLAGS   ?= -O2

.PHONY: all test clean help lib test-c test-oom test-prop test-errcode test-eb1 test-c-threads test-c-tsan perf-gate rocq-check rocq-mip-diff rocq-tile-diff rocq-budget-diff math-test math-ulp-full math-accurate-ulp math-pow-one-ulp math-diff libm-free-gate c11-gate lean-check lean-diff lean-gen lean-gen-update lean-gen-check codec-diff jph-diff deflate-diff header-validate-diff reader-state-diff image-budget-diff tile-geometry-diff spectral-diff tocio-model-diff tocio-codegen-semantics-diff tocio-bounds-diff texcomp-web texcomp-bc6h-diff texcomp-bc7-diff texcomp-bc135-diff texcomp-etc2-diff texcomp-astc-diff texcomp-astc-ldr-diff texcomp-astc-uastc-diff texcomp-astc-hdrenc-diff texcomp-astc-quant-diff texcomp-astc-hdrimg-diff texcomp-astc-ldrimg-diff texcomp-astc-ldrdec-diff texcomp-uni-diff texcomp-uni-transcode-diff texcomp-etc2-enc-diff texcomp-bc-img-diff texcomp-bc5-enc-img-diff texcomp-float-dec-diff b44-table-diff tocio-diff tocio-yaml-diff tocio-config-diff tocio-proc-diff tocio-codegen-diff tocio-glsl-diff fuzz fuzz-threads tocio-fuzz fuzz-jph fuzz-libdeflate fuzz-corpus fuzz-corpus-asan parse-test wasm viewer-build viewer-smoke freestanding-gate freestanding-zstd-gate examples-c bench bench-compare bench-htj2k arm-smoke host-smoke gpu-test vk-test jph-gpu-test bench-gpu-jph texcomp texcomp-arm texcomp-c11-gate texcomp-test texcomp-bench texcomp-astc-psnr texcomp-astc-arm-smoke texcomp-astc-arm-gate texcomp-astc-hdr-gate texcomp-uni-gate texcomp-bc6h-gate texcomp-wasm texcomp-wasm-simd wasm-texcomp wasm-texcomp-simd ptexatlas-c11-gate

all: lib

test: test-c

# ---- aggregate: all self-contained tool gates -----------------------------
# CI entry point for tools/ (texcomp, resize/tir, texpipe, envmap). `tools-test`
# runs the pure-C11 gates only (no C++ / no astcenc); `tools-test-all` also runs
# the astcenc conformance cross-checks (astcenc is vendored in deps/, but the
# gate compiles its C++ so it needs a C++ toolchain).
.PHONY: tools-test tools-test-all
tools-test: texcomp-c11-gate texcomp-test texcomp-uni-gate texcomp-xbc7-gate \
            texcomp-bc6h-gate \
            resize-c11-gate resize-test \
            texpipe-c11-gate texpipe-test \
            envmap-c11-gate envmap-test envmap-pbr-test ptexatlas-c11-gate \
            ptex-c11-gate ptex-test
	@echo "tools-test: all self-contained tool gates passed"

tools-test-all: tools-test texcomp-astc-hdr-gate texcomp-astc-arm-gate
	@echo "tools-test-all: all tool gates (incl. astcenc cross-checks) passed"

# TinyEXR/TinyUSDZ shared Ptex reader + coarse atlas packer.  Keep this gate
# independent of the C++ legacy library so it remains usable in freestanding
# and WASM-oriented builds.
ptexatlas-c11-gate:
	$(CC) -std=c11 -Wall -Wextra -Werror -Itools/ptexatlas -Ideps/miniz \
	  -fsyntax-only tools/ptexatlas/ptex.c tools/ptexatlas/texatlas.c

# tptex: pure-C11 port of Ptex (tools/ptex); rules live in tools/ptex/ptex.mk.
-include tools/ptex/ptex.mk

# ---- pure-C11 v3 library + tests ------------------------------------------
V3_INC   = -Iinclude -Isrc -Ideps/zstd -Ideps/math
V3_CSTD  = -std=c11
V3_WARN  = -Wall -Wextra -Werror
# Enable the validated AVX2 four-quad HALF cleanup kernel on x86. The source
# keeps the scalar path and runtime capability check for baseline portability.
V3_DEFS  = -DEXR_JPH_ENABLE_AVX2_FOUR_QUAD16=1
V3_OPT   ?= -O3
V3_ARCH  ?=
# Opt-in Ryzen/AVX2 tuning for the HTJ2K translation unit.  The portable
# default remains baseline code with runtime CPU dispatch; this mode produces
# a host-specific object and therefore requires an AVX2-capable x86 CPU.
EXR_JPH_HOST_AVX2 ?= 0
JPH_HOST_OPT =
ifeq ($(EXR_JPH_HOST_AVX2),1)
  V3_DEFS += -DEXR_JPH_HOST_AVX2=1
  JPH_HOST_OPT = -O3 -mavx2 -mfma -mbmi2 -mtune=znver1
endif
# Opt-in Apple Silicon tuning for the NEON HTJ2K translation unit.  Clang's
# generic arm64 scheduler leaves a measurable amount of throughput on the
# table in the entropy cleanup loop; this mode is intended for binaries built
# specifically for an Apple M-series host, not portable distribution builds.
EXR_JPH_HOST_NEON ?= 0
ifeq ($(EXR_JPH_HOST_NEON),1)
  JPH_HOST_OPT += -O3 -mcpu=apple-m1
endif
V3_SRC   = $(wildcard src/*.c)
# Private headers (and the generated .inc tables): every object depends on
# all of them, so a header change rebuilds what includes it.
V3_PRIV_HDR = $(wildcard src/*.h) include/exr.h
V3_OBJ   = $(patsubst src/%.c,build/%.o,$(V3_SRC))
# Core shared by hosted and freestanding builds. File paths and GPU loaders
# live in optional hosted adapters.
V3_CORE_SRC = $(filter-out src/exr_stdio.c src/exr_freestanding.c src/exr_gpu_cuda.c src/exr_vk_vulkan.c \
    src/exr_gpu_api.c src/exr_vk_api.c,$(V3_SRC))
# EXR_ZSTD=nanozstd builds the small codec of deps/nanozstd in place of the
# vendored libzstd: same frames to read, somewhat larger ones to write.
EXR_ZSTD ?= libzstd
ifeq ($(EXR_ZSTD),nanozstd)
  ZSTD_NAME = tinyexr_nanozstd
  ZSTD_SRC  = deps/nanozstd/tinyexr_nanozstd.c
  ZSTD_DEPS = deps/nanozstd/nanozstd.h $(wildcard deps/nanozstd/src/nanozstd_*.c) \
              deps/nanozstd/src/nanozstd_internal.h deps/nanozstd/src/nanozstd_safec.h
  V3_INC   += -Ideps/nanozstd
else ifeq ($(EXR_ZSTD),libzstd)
  ZSTD_NAME = tinyexr_zstd
  ZSTD_SRC  = deps/zstd/tinyexr_zstd.c
  ZSTD_DEPS =
  # On x86-64 (GCC/Clang, not Windows) the library object also takes zstd's
  # amd64 Huffman loops; builds that compile ZSTD_SRC directly stay C-only.
  # ZSTD_ASM=0 turns it off.
  ZSTD_ASM ?= $(if $(filter x86_64 amd64,$(shell $(CC) -dumpmachine 2>/dev/null | cut -d- -f1)),$(if $(findstring mingw,$(shell $(CC) -dumpmachine 2>/dev/null)),0,1),0)
  ifeq ($(ZSTD_ASM),1)
    ZSTD_ASM_OBJ   = build/tinyexr_huf_decompress_amd64.o
    ZSTD_ASM_FLAGS = -DTINYEXR_ZSTD_ASM
  endif
else
  $(error EXR_ZSTD must be libzstd or nanozstd)
endif
ZSTD_OBJ      = build/$(ZSTD_NAME).o $(ZSTD_ASM_OBJ)
ZSTD_TEST_OBJ = build/test-$(ZSTD_NAME).o
V3_TEST_OBJ = $(patsubst src/%.c,build/test-%.o,$(V3_SRC))
# float-cast-overflow is spelled out: GCC's "undefined" group omits it, so
# out-of-range float->int casts (e.g. NaN pixels indexing a table) went unseen.
SAN      = -fsanitize=address,undefined,float-cast-overflow -fno-sanitize-recover=all

# ---- zlib (DEFLATE) backend for ZIP/ZIPS/PXR24 ----------------------------
# DEFLATE = auto | libdeflate | intree    (default: auto)
#   auto / libdeflate : compile the vendored libdeflate (deps/libdeflate, MIT -
#                       see deps/libdeflate/COPYING) AND make it the runtime
#                       default - it is faster on natural-image data. Both
#                       codecs are linked; switch at runtime with the public
#                       exr_zlib_set_backend(). EXR_ZLIB_DEFAULT_LIBDEFLATE=1
#                       seeds the static default (see src/exr_codec.c).
#   intree            : in-tree pure-C codec only, no external dependency.
# The freestanding and wasm targets never define EXR_USE_LIBDEFLATE (their flag
# sets / V3_CORE_SRC omit it), so they always use the in-tree codec regardless.
# Legacy: LIBDEFLATE=1 is kept as an alias for DEFLATE=libdeflate.
# NOTE: run `make clean` when changing DEFLATE (object flags are not tracked).
DEFLATE ?= auto
ifeq ($(LIBDEFLATE),1)
  DEFLATE = libdeflate
endif
LD_OBJ =
LD_TEST_OBJ =
ifneq ($(DEFLATE),intree)
  V3_DEFS += -DEXR_USE_LIBDEFLATE -DEXR_ZLIB_DEFAULT_LIBDEFLATE=1
  V3_INC  += -Ideps/libdeflate
  # Just the zlib (DEFLATE) path: no crc32/gzip. The x86/arm cpu_features files
  # self-guard by arch, so compiling both is safe everywhere.
  LD_SRC = deps/libdeflate/lib/adler32.c \
           deps/libdeflate/lib/deflate_compress.c \
           deps/libdeflate/lib/deflate_decompress.c \
           deps/libdeflate/lib/zlib_compress.c \
           deps/libdeflate/lib/zlib_decompress.c \
           deps/libdeflate/lib/utils.c \
           deps/libdeflate/lib/x86/cpu_features.c \
           deps/libdeflate/lib/arm/cpu_features.c
  LD_OBJ      = $(patsubst deps/libdeflate/%.c,build/libdeflate/%.o,$(LD_SRC))
  LD_TEST_OBJ = $(patsubst deps/libdeflate/%.c,build/test-libdeflate/%.o,$(LD_SRC))
endif

# ---- optional C11-threads multithreading (default OFF; serial is the default)
# Build any target with THREADS=1 to enable per-block parallel encode/decode
# (src/exr_thread.c, uses <threads.h>). Default and freestanding builds stay
# single-threaded. NOTE: run `make clean` when toggling THREADS.
THREADS ?= 0
THREAD_LIBS =
ifeq ($(THREADS),1)
  V3_DEFS    += -DEXR_USE_THREADS
  # macOS libc has no C11 threads; the pthread backend (GCD workers on
  # Apple) is the only option there.
  ifeq ($(shell uname -s),Darwin)
    V3_DEFS += -DEXR_THREADS_PTHREAD
  endif
  THREAD_LIBS = -pthread          # C11 threads need pthreads on glibc < 2.34
endif

# ---- optional lossless JPEG XL compression (default OFF) --------------------
# EXR_ENABLE_JXL_DECODE=1 and EXR_ENABLE_JXL_ENCODE=1 build the plain-C codec
# in deps/nanojpxl; EXR_JXL_ENCODER=libjxl writes with the system libjxl
# instead. Without the flags EXR_COMPRESSION_JXL reports "unsupported".
EXR_ENABLE_JXL_DECODE ?= 0
EXR_ENABLE_JXL_ENCODE ?= 0
EXR_JXL_ENCODER ?= nanojpxl
NANOJPXL_PARTS = bits entropy modular decode encode lossy vardct dct filter
NANOJPXL_SRC = $(NANOJPXL_PARTS:%=deps/nanojpxl/src/nanojpxl_%.c)
NANOJPXL_HDR = deps/nanojpxl/nanojpxl.h deps/nanojpxl/src/nanojpxl_internal.h \
               deps/nanojpxl/src/nanojpxl_vardct.h deps/nanojpxl/src/nanojpxl_math.h \
               deps/nanojpxl/src/nanojpxl_safec.h
ifneq (,$(filter 1,$(EXR_ENABLE_JXL_DECODE) $(EXR_ENABLE_JXL_ENCODE)))
  V3_INC      += -Ideps/nanojpxl
  LD_OBJ      += $(NANOJPXL_PARTS:%=build/nanojpxl_%.o)
  LD_TEST_OBJ += $(NANOJPXL_PARTS:%=build/test-nanojpxl_%.o)
endif
ifeq ($(EXR_ENABLE_JXL_DECODE),1)
  V3_DEFS     += -DEXR_ENABLE_JXL_DECODE
endif
ifeq ($(EXR_ENABLE_JXL_ENCODE),1)
  V3_DEFS     += -DEXR_ENABLE_JXL_ENCODE
  ifeq ($(EXR_JXL_ENCODER),libjxl)
    V3_DEFS     += -DEXR_JXL_ENCODE_LIBJXL
    THREAD_LIBS += -ljxl            # appended here: every link line has it
  else ifneq ($(EXR_JXL_ENCODER),nanojpxl)
    $(error EXR_JXL_ENCODER must be nanojpxl or libjxl)
  endif
endif

# ---- optional CUDA GPU backend (default OFF; runtime dlopen via cuew) -------
# Build any target with CUDA=1 to compile the GPU backend (src/exr_gpu_cuda.c +
# third_party/cuew). The CUDA driver and NVRTC are resolved at runtime via cuew
# (dlopen) so NO CUDA SDK is needed at build time and we link only -ldl (never
# -lcuda/-lnvrtc). Without CUDA=1 the backend compiles as inert stubs.
# NOTE: run `make clean` when toggling CUDA (object flags are not tracked).
CUDA ?= 0
CUEW_OBJ =
CUDA_LIBS =
ifeq ($(CUDA),1)
  V3_DEFS += -DEXR_USE_CUDA
  V3_INC  += -Ithird_party/cuew
  CUEW_OBJ  = build/cuew.o
  CUDA_LIBS = -ldl
endif

# ---- optional Vulkan GPU backend (default OFF; runtime dlopen via vkew) -----
# Build any target with VULKAN=1 to compile the Vulkan compute backend
# (src/exr_vk_vulkan.c + third_party/vkew). libvulkan is resolved at runtime via
# vkew (dlopen) so NO Vulkan SDK is needed at build time and we link only -ldl
# (never -lvulkan). Compute shaders are precompiled SPIR-V embedded in
# src/exr_vk_shaders.spv.inc. Without VULKAN=1 the backend compiles as inert
# stubs. NOTE: run `make clean` when toggling VULKAN (object flags not tracked).
VULKAN ?= 0
VKEW_OBJ =
VULKAN_LIBS =
ifeq ($(VULKAN),1)
  V3_DEFS += -DEXR_USE_VULKAN
  V3_INC  += -Ithird_party/vkew
  VKEW_OBJ    = build/vkew.o
  VULKAN_LIBS = -ldl
endif

build:
	@mkdir -p build

# cuew (Apache-2.0, third-party: warnings off).
build/cuew.o: third_party/cuew/cuew.c third_party/cuew/cuew.h | build
	$(CC) -Ithird_party/cuew -O2 -g -w -c $< -o $@

# vkew (Vulkan loader, third-party style: warnings off).
build/vkew.o: third_party/vkew/vkew.c third_party/vkew/vkew.h | build
	$(CC) -Ithird_party/vkew -O2 -g -w -c $< -o $@

# GPU backend TU: extra prereqs (public header, kernels, cuew) so edits rebuild.
build/exr_gpu_cuda.o: src/exr_gpu_cuda.c include/exr_gpu.h include/exr.h \
                      src/exr_internal.h src/exr_gpu_kernels.cuh.inc \
                      src/exr_gpu_jph_kernels.cuh.inc | build
	$(CC) $(V3_CSTD) $(V3_WARN) $(V3_DEFS) $(V3_INC) $(V3_OPT) $(V3_ARCH) -g -c $< -o $@

# Vulkan backend TU: extra prereqs (public header, embedded SPIR-V, vkew).
build/exr_vk_vulkan.o: src/exr_vk_vulkan.c include/exr_vk.h include/exr.h \
                       src/exr_internal.h src/exr_vk_shaders.spv.inc | build
	$(CC) $(V3_CSTD) $(V3_WARN) $(V3_DEFS) $(V3_INC) -O2 -g -c $< -o $@

# Keep the host-tuned JPH build isolated to the front end and entropy traversal.
# EXR_JPH_HOST_AVX2=1 is intentionally a host-only
# build mode and must not be used for baseline-distributed binaries.
build/exr_jph.o: src/exr_jph.c src/exr_jph_readers.h \
                 src/exr_jph_profile.h src/exr_jph_scalar.h src/exr_jph_workspace.h \
                 src/exr_jph_writer.h src/exr_jph_entropy_writer.h src/exr_jph_entropy_reader.h \
                 src/exr_jph_block.h src/exr_jph_packet_encode.h src/exr_jph_plan.h \
                 src/exr_safec_helpers.h include/exr.h \
                 src/exr_internal.h deps/zstd/tinyexr_zstd.h | build
	$(CC) $(V3_CSTD) $(V3_WARN) $(V3_DEFS) $(V3_INC) $(V3_OPT) $(V3_ARCH) $(JPH_HOST_OPT) -g -c $< -o $@

# The shared math TU must keep its exact f32 op sequence (Lean mirrors it).
build/exr_math.o: src/exr_math.c deps/math/exr_math.h deps/math/exr_math_impl.h \
                  src/exr_internal.h include/exr.h | build
	$(CC) $(V3_CSTD) $(V3_WARN) $(V3_DEFS) $(V3_INC) $(V3_OPT) -ffp-contract=off -g -c $< -o $@

build/%.o: src/%.c $(V3_PRIV_HDR) deps/zstd/tinyexr_zstd.h | build
	$(CC) $(V3_CSTD) $(V3_WARN) $(V3_DEFS) $(V3_INC) $(V3_OPT) $(V3_ARCH) -g -c $< -o $@

build/exr_jph_profile.o build/test-exr_jph_profile.o: src/exr_jph_profile.h src/exr_safec_helpers.h
build/exr_jph_readers.o build/test-exr_jph_readers.o: src/exr_jph_readers.h src/exr_safec_helpers.h
build/exr_jph_readers.o build/test-exr_jph_readers.o build/exr_jph_simd.o build/test-exr_jph_simd.o: src/exr_jph_entropy_reader.h
build/exr_jph_simd.o build/test-exr_jph_simd.o: src/exr_jph_x86_targets.h
build/exr_util_simd_x86.o build/test-exr_util_simd_x86.o: src/exr_util_x86_targets.h
build/exr_simd_x86.o build/test-exr_simd_x86.o: src/exr_simd_x86_targets.h
build/exr_convert.o build/test-exr_convert.o build/exr_spectral.o build/test-exr_spectral.o build/exr_mip.o build/test-exr_mip.o build/exr_color.o build/test-exr_color.o build/exr_core.o build/test-exr_core.o build/exr_source_part.o build/test-exr_source_part.o build/exr_deep.o build/test-exr_deep.o: src/exr_safec_part.h src/exr_safec_helpers.h
build/exr_resize.o build/test-exr_resize.o build/exr_fpnge.o build/test-exr_fpnge.o: src/exr_safec_helpers.h
build/exr_jph_scalar.o build/test-exr_jph_scalar.o: src/exr_jph_scalar.h
build/exr_jph_block.o build/test-exr_jph_block.o: src/exr_jph_block.h src/exr_jph_workspace.h src/exr_jph_readers.h src/exr_jph_entropy_reader.h src/exr_safec_helpers.h
build/exr_jph_decode32.o build/test-exr_jph_decode32.o: src/exr_jph_block.h src/exr_jph_workspace.h src/exr_jph_readers.h src/exr_jph_entropy_reader.h src/exr_safec_helpers.h
build/exr_jph_encode.o build/test-exr_jph_encode.o: src/exr_jph_block.h src/exr_jph_workspace.h src/exr_jph_entropy_writer.h
build/exr_jph_packet_encode.o build/test-exr_jph_packet_encode.o: src/exr_jph_packet_encode.h src/exr_jph_block.h src/exr_jph_writer.h src/exr_safec_helpers.h
build/exr_jph_decode32.o build/exr_jph_encode.o: V3_ARCH += $(JPH_HOST_OPT)
build/exr_jph_workspace.o build/test-exr_jph_workspace.o: src/exr_jph_workspace.h src/exr_jph_plan.h src/exr_safec_helpers.h
build/exr_jph_wavelet.o build/test-exr_jph_wavelet.o: src/exr_jph_workspace.h src/exr_jph_profile.h src/exr_jph_scalar.h src/exr_safec_helpers.h
build/exr_jph_pixels.o build/test-exr_jph_pixels.o: src/exr_jph_workspace.h src/exr_jph_scalar.h src/exr_safec_helpers.h
build/exr_jph_writer.o build/test-exr_jph_writer.o: src/exr_jph_writer.h src/exr_jph_readers.h src/exr_jph_entropy_writer.h
build/test-exr_jph.o: src/exr_jph_profile.h src/exr_jph_readers.h src/exr_jph_scalar.h \
                       src/exr_jph_workspace.h src/exr_jph_writer.h src/exr_jph_entropy_writer.h \
                       src/exr_jph_entropy_reader.h src/exr_jph_block.h src/exr_jph_packet_encode.h \
                       src/exr_jph_plan.h src/exr_safec_helpers.h
build/exr_gpu_cuda.o build/test-exr_gpu_cuda.o: src/exr_jph_block.h src/exr_jph_plan.h
$(V3_OBJ) $(V3_TEST_OBJ): src/exr_jph_plan.h

build/$(ZSTD_NAME).o: $(ZSTD_SRC) $(ZSTD_DEPS) deps/zstd/tinyexr_zstd.h build/.zstd-flags | build
	$(CC) $(V3_CSTD) $(V3_INC) $(ZSTD_ASM_FLAGS) -O2 -g -w -c $< -o $@

build/tinyexr_huf_decompress_amd64.o: deps/zstd/tinyexr_huf_decompress_amd64.S | build
	$(CC) -c $< -o $@

# nanojpxl, the JPEG XL codec.
build/nanojpxl_%.o: deps/nanojpxl/src/nanojpxl_%.c $(NANOJPXL_HDR) | build
	$(CC) $(V3_CSTD) $(V3_WARN) -Ideps/nanojpxl -O2 -g -c $< -o $@

build/test-nanojpxl_%.o: deps/nanojpxl/src/nanojpxl_%.c $(NANOJPXL_HDR) build/.v3-test-flags | build
	$(CC) $(V3_CSTD) $(V3_WARN) -Ideps/nanojpxl -O1 -g $(SAN) -c $< -o $@

# The only object whose code depends on the JPEG XL flags.
build/exr_jxl_api.o: build/.jxl-flags
build/.jxl-flags: FORCE | build
	@echo '$(EXR_ENABLE_JXL_DECODE) $(EXR_ENABLE_JXL_ENCODE) $(EXR_JXL_ENCODER)' > $@.tmp
	@cmp -s $@.tmp $@ || mv $@.tmp $@
	@rm -f $@.tmp

# Vendored libdeflate (third-party: warnings off). Release + sanitized variants.
build/libdeflate/%.o: deps/libdeflate/%.c | build
	@mkdir -p $(dir $@)
	$(CC) -Ideps/libdeflate -O3 -g -w -c $< -o $@

build/test-libdeflate/%.o: deps/libdeflate/%.c build/.v3-test-flags | build
	@mkdir -p $(dir $@)
	$(CC) -Ideps/libdeflate -O1 -g $(SAN) -w -c $< -o $@

lib: build/libtinyexr3.a

build/.zstd-flags: FORCE | build
	@echo '$(EXR_ZSTD) $(ZSTD_ASM)' > $@.tmp
	@cmp -s $@.tmp $@ || mv $@.tmp $@
	@rm -f $@.tmp

build/libtinyexr3.a: $(V3_OBJ) $(ZSTD_OBJ) $(LD_OBJ) $(CUEW_OBJ) $(VKEW_OBJ) build/.zstd-flags | build
	rm -f $@
	$(AR) rcs $@ $(V3_OBJ) $(ZSTD_OBJ) $(LD_OBJ) $(CUEW_OBJ) $(VKEW_OBJ)

# GPU backend test (requires CUDA=1; skips at runtime with exit 77 if no device).
EXR_IMAGES ?= $(HOME)/work/openexr-images
gpu-test:
	$(MAKE) clean            # CUDA flag is not object-tracked; rebuild from clean
	$(MAKE) CUDA=1 lib
	$(CC) $(V3_CSTD) -Wall -Wextra -DEXR_USE_CUDA -Iinclude -Ithird_party/cuew \
	  -O2 -g test/gpu/test_exr_gpu.c build/libtinyexr3.a -ldl -lm \
	  -o build/test_exr_gpu
	./build/test_exr_gpu "$(EXR_IMAGES)"; rc=$$?; \
	  if [ $$rc -eq 77 ]; then echo "gpu-test: SKIPPED (no CUDA device)"; exit 0; \
	  else exit $$rc; fi

# HTJ2K GPU block-coder bit-exactness test (CUDA=1; exit 77 = skip, no device).
jph-gpu-test:
	$(MAKE) clean
	$(MAKE) CUDA=1 lib
	$(CC) $(V3_CSTD) -Wall -Wextra -DEXR_USE_CUDA -Iinclude -Isrc -Ideps/zstd \
	  -Ithird_party/cuew -O2 -g test/gpu/test_exr_jph_gpu.c build/libtinyexr3.a \
	  -ldl -lm -o build/test_exr_jph_gpu
	./build/test_exr_jph_gpu "$(EXR_IMAGES)"; rc=$$?; \
	  if [ $$rc -eq 77 ]; then echo "jph-gpu-test: SKIPPED (no CUDA device)"; exit 0; \
	  else exit $$rc; fi

# Vulkan backend test (requires VULKAN=1; skips at runtime with exit 77 if no device).
vk-test:
	$(MAKE) clean            # VULKAN flag is not object-tracked; rebuild from clean
	$(MAKE) VULKAN=1 lib
	$(CC) $(V3_CSTD) -Wall -Wextra -DEXR_USE_VULKAN -Iinclude -Ithird_party/vkew \
	  -O2 -g test/vk/test_exr_vk.c build/libtinyexr3.a -ldl -lm \
	  -o build/test_exr_vk
	./build/test_exr_vk "$(EXR_IMAGES)"; rc=$$?; \
	  if [ $$rc -eq 77 ]; then echo "vk-test: SKIPPED (no Vulkan device)"; exit 0; \
	  else exit $$rc; fi

# Strict pure-C11 gate: the rewrite must never require a C++ compiler.
c11-gate: | build
	@for f in $(V3_SRC); do \
	  echo "  C11  $$f"; \
	  $(CC) $(V3_CSTD) $(V3_WARN) -Wswitch-enum $(V3_INC) -O1 -fsyntax-only $$f || exit 1; \
	done
	@echo "pure-C11 gate: OK"

# ---- Safe C (safe-c-project/safe-c) compile path ---------------------------
# Optional build/check path with the Safe C compiler. Point SAFE_C_DIR at a
# safe-c release tree (bin/safecc, bin/clang, lib/clang, share/safe-c-*); the
# default is the pinned local toolchain. Two tiers:
#
#   Tier A (safe-c TOOLCHAIN, no source changes, always available):
#     make safe-c-clang-gate         strict C11 -Werror with safe-c clang
#     make safe-c-clang-lib          build libtinyexr3.a with safe-c clang
#   Tier B (strict Safe C, -fsafe-c, per-file ratchet; needs ported sources):
#     make safe-c-check              safecc -fsyntax-only on $(SAFE_C_FILES_V3)
#     (tocio-safe-c-lib / texcomp-safe-c-lib build first-party *-safec.a)
#   (tocio-safe-c-* / texcomp-safe-c-* mirror this for sandbox/tocio, tools/texcomp)
#
# Safe C can also be driven with no new targets: `make c11-gate CC=$(SAFECLANG)`.
SAFE_C_DIR ?= /mnt/data/local/safe-c-linux-x86_64
SAFECC    ?= $(SAFE_C_DIR)/bin/safecc      # clang -fsafe-c
SAFECLANG ?= $(SAFE_C_DIR)/bin/clang       # safe-c toolchain clang, plain C
# Ownership checker (Safe C _Owned/_Take): 1=on (default), 0=off for porting.
SAFE_CFLAGS =
# Vendored Safe C headers ship safec.h; -isystem keeps vendored deps trusted.
SAFE_C_INC = -isystem deps/zstd -isystem deps/math -isystem deps/libdeflate \
             -isystem third_party/cuew -isystem third_party/vkew
# Per-file ratchet lists for Tier B. Grow these as files reach level 2/3.
SAFE_C_FILES_JPH   := $(filter-out src/exr_jph_platform.c,$(wildcard src/exr_jph*.c))
SAFE_C_FILES_V3     ?= src/exr_math.c src/exr_freestanding.c \
    src/exr_libdeflate.c src/exr_simd_neon.c src/exr_util_simd_neon.c \
    src/exr_thread.c src/exr_tonemap.c src/exr_half.c \
    src/exr_rle.c src/exr_zip.c src/exr_zstd.c src/exr_zstd_exr.c src/exr_jxl.c src/exr_pxr24.c src/exr_source.c \
    src/exr_attr.c src/exr_context.c src/exr_stdio.c src/exr_codec.c src/exr_b44.c src/exr_piz.c \
    src/exr_gpu_cuda.c src/exr_vk_vulkan.c src/exr_util_simd_x86.c \
    src/exr_resize.c src/exr_spectral.c src/exr_spectral_fourier.c src/exr_fpnge.c src/exr_convert.c \
    src/exr_cpu.c src/exr_mip.c src/exr_color.c src/exr_simd_x86.c src/exr_core.c \
    src/exr_source_part.c src/exr_deep.c src/exr_deflate.c src/exr_reader.c src/exr_writer.c \
    $(SAFE_C_FILES_JPH)
SAFE_C_FILES_TOCIO  ?= sandbox/tocio/src/toc_strbuf.c sandbox/tocio/src/toc_string.c \
    sandbox/tocio/src/toc_math.c sandbox/tocio/src/toc_core.c sandbox/tocio/src/toc_freestanding.c \
    sandbox/tocio/src/toc_builtins.c sandbox/tocio/src/toc_aces2.c \
    sandbox/tocio/src/toc_lutfile.c sandbox/tocio/src/toc_clf.c sandbox/tocio/src/toc_csp.c \
    sandbox/tocio/src/toc_lut.c sandbox/tocio/src/toc_interp.c sandbox/tocio/src/toc_interp_simd_x86.c \
    sandbox/tocio/src/toc_interp_simd_neon.c \
    sandbox/tocio/src/toc_jit.c sandbox/tocio/src/toc_jit_x86.c sandbox/tocio/src/toc_jit_arm64.c \
    sandbox/tocio/src/toc_processor.c sandbox/tocio/src/toc_codegen_c.c \
    sandbox/tocio/src/toc_codegen_common.c sandbox/tocio/src/toc_grading.c \
    sandbox/tocio/src/toc_codegen_glsl.c sandbox/tocio/src/toc_codegen_metal.c \
    sandbox/tocio/src/toc_yaml.c sandbox/tocio/src/toc_config.c sandbox/tocio/src/toc_stdio.c
SAFE_C_FILES_TEXCOMP ?= tools/texcomp/src/texcomp_math.c tools/texcomp/src/texcomp_uni.c \
    tools/texcomp/src/texcomp_bc1.c tools/texcomp/src/texcomp_bc3.c tools/texcomp/src/texcomp_bc5.c \
    tools/texcomp/src/texcomp_etc2.c tools/texcomp/src/texcomp_eac.c tools/texcomp/src/texcomp_etc2_decode.c \
    tools/texcomp/src/texcomp_bc6h_decode.c tools/texcomp/src/texcomp_astc_hdr.c \
    tools/texcomp/src/texcomp_bc6h.c tools/texcomp/src/texcomp_bc7.c \
    tools/texcomp/src/texcomp.c tools/texcomp/src/texcomp_astc_decode.c \
    tools/texcomp/src/texcomp_astc.c
# tir: every library source except the plain-C forwarder that hands
# tir_sampler back through a `tir_sampler **` (rejected by -fsafe-c).
SAFE_C_FILES_TIR ?= $(filter-out tools/resize/src/tir_core_api.c \
    tools/resize/src/tir_platform.c tools/resize/src/tir_neon_platform.c,\
    $(wildcard tools/resize/src/*.c))

.PHONY: safe-c safe-c-clang-gate safe-c-clang-lib safe-c-check safe-c-neon-check safe-c-check-threads safe-c-report \
        safe-c-abi-check safe-c-abi-check-v3 safe-c-abi-check-v3-threads safe-c-abi-check-tocio safe-c-abi-check-tir safe-c-abi-check-texcomp \
        safe-c-lib safe-c-lib-test \
        tocio-safe-c-clang-gate tocio-safe-c-clang-lib tocio-safe-c-check tocio-safe-c-lib tocio-safe-c-test \
        tocio-neon-safe-c-check \
        texcomp-safe-c-clang-gate texcomp-safe-c-clang-lib texcomp-safe-c-check texcomp-safe-c-lib texcomp-safe-c-test \
        texcomp-neon-safe-c-check \
        tir-safe-c-clang-gate tir-safe-c-clang-lib tir-safe-c-check tir-safe-c-lib tir-safe-c-test tir-neon-safe-c-check

# ---- Tier A: safe-c toolchain, plain C11 (no Safe C checking) --------------
safe-c-clang-gate: | build
	$(MAKE) c11-gate CC=$(SAFECLANG)

tocio-safe-c-clang-gate: | build
	$(MAKE) tocio-c11-gate CC=$(SAFECLANG)

texcomp-safe-c-clang-gate: | build
	$(MAKE) texcomp-c11-gate CC=$(SAFECLANG)

tir-safe-c-clang-gate: | build
	$(MAKE) resize-c11-gate CC=$(SAFECLANG)

safe-c-clang-lib:
	$(MAKE) -B lib CC=$(SAFECLANG)

tocio-safe-c-clang-lib:
	$(MAKE) -B tocio-lib CC=$(SAFECLANG)

texcomp-safe-c-clang-lib:
	$(MAKE) -B texcomp CC=$(SAFECLANG)

tir-safe-c-clang-lib:
	$(MAKE) -B resize-lib CC=$(SAFECLANG)

# ---- Tier B: strict Safe C (safecc -fsafe-c), check-only + full build ------
safe-c-check: | build
	@for f in $(SAFE_C_FILES_V3); do \
	  echo "  SAFE-C $$f"; \
	  $(SAFECC) $(V3_CSTD) $(V3_WARN) $(V3_DEFS) $(V3_INC) $(SAFE_C_INC) $(SAFE_CFLAGS) \
	    -ferror-limit=0 -fsyntax-only $$f || exit 1; \
	done
	@echo "safe-c check: OK"

# exr_simd_neon.c / exr_util_simd_neon.c / exr_jph_simd_neon.c are empty on
# x86 (NEON undefined), so safe-c-check never checks them there; cross-check
# with safecc --target like tir-neon-safe-c-check.
safe-c-neon-check: | build
	@for f in src/exr_simd_neon.c src/exr_util_simd_neon.c src/exr_jph_simd_neon.c; do \
	  for m in "-fsyntax-only" "-O1 -c -o /dev/null"; do \
	    $(SAFECC) --target=aarch64-linux-gnu $(V3_CSTD) $(V3_WARN) $(V3_DEFS) $(V3_INC) \
	      $(SAFE_C_INC) $(SAFE_CFLAGS) -ferror-limit=0 $$m $$f || exit 1; \
	  done; \
	done
	@echo "v3 NEON safe-c cross-check: OK"

# The ratchet as a THREADS=1 build sees it, with each thread back end (C11
# <threads.h>, pthreads). Compiles rather than -fsyntax-only: some Safe C
# checks run only during code generation, and code under EXR_USE_THREADS is
# invisible to safe-c-check.
# macOS libc has no C11 threads (__STDC_NO_THREADS__=1); only the
# pthread backend exists there (the GCD path is compiled instead).
ifeq ($(shell uname -s),Darwin)
SAFE_C_THREAD_DEFS = -DEXR_THREADS_PTHREAD
else
SAFE_C_THREAD_DEFS = -DEXR_THREADS_C11 -DEXR_THREADS_PTHREAD
endif

safe-c-check-threads: | build
	@for d in $(SAFE_C_THREAD_DEFS); do 	  for f in $(SAFE_C_FILES_V3); do 	    echo "  SAFE-C (threads $$d) $$f"; 	    $(SAFECC) $(V3_CSTD) $(V3_WARN) $(V3_DEFS) -DEXR_USE_THREADS $$d $(V3_INC) 	      $(SAFE_C_INC) $(SAFE_CFLAGS) -ferror-limit=0 -O1 -c $$f -o /dev/null || exit 1; \
	  done; \
	done
	@echo "safe-c check (threads): OK"

tocio-safe-c-check: | build
	@for f in $(SAFE_C_FILES_TOCIO); do \
	  echo "  SAFE-C $$f"; \
	  $(SAFECC) $(V3_CSTD) $(V3_WARN) $(TOC_INC) $(SAFE_CFLAGS) \
	    -ffp-contract=off -ferror-limit=0 -fsyntax-only $$f || exit 1; \
	done
	@echo "tocio safe-c check: OK"

# toc_interp_simd_neon.c and toc_jit_arm64.c are empty on x86 (NEON/arm64
# undefined), so the ratchet above never checks their bodies; cross-check them
# with safecc --target like tir-neon-safe-c-check.
tocio-neon-safe-c-check: | build
	@for f in sandbox/tocio/src/toc_interp_simd_neon.c sandbox/tocio/src/toc_jit_arm64.c; do \
	  for m in "-fsyntax-only" "-O1 -c -o /dev/null"; do \
	    $(SAFECC) --target=aarch64-linux-gnu $(V3_CSTD) $(V3_WARN) $(TOC_INC) \
	      $(SAFE_CFLAGS) -ffp-contract=off -ferror-limit=0 $$m $$f || exit 1; \
	  done; \
	done
	@echo "tocio NEON safe-c cross-check: OK"

# The NEON sections of the texcomp ratchet are inactive on x86; cross-check the
# same files with safecc --target so they stay strict-clean.
texcomp-neon-safe-c-check: | build
	@for f in $(SAFE_C_FILES_TEXCOMP); do \
	  $(SAFECC) --target=aarch64-linux-gnu $(V3_CSTD) $(V3_WARN) $(TEXCOMP_INC) \
	    $(SAFE_CFLAGS) -ffp-contract=off -ferror-limit=0 -fsyntax-only $$f || exit 1; \
	done
	@echo "texcomp NEON safe-c cross-check: OK"

texcomp-safe-c-check: | build
	@for f in $(SAFE_C_FILES_TEXCOMP); do \
	  echo "  SAFE-C $$f"; \
	  $(SAFECC) $(V3_CSTD) $(V3_WARN) $(TEXCOMP_INC) $(SAFE_CFLAGS) \
	    -ferror-limit=0 -fsyntax-only $$f || exit 1; \
	done
	@echo "texcomp safe-c check: OK"

tir-safe-c-check: | build
	@for f in $(SAFE_C_FILES_TIR); do \
	  echo "  SAFE-C $$f"; \
	  $(SAFECC) $(V3_CSTD) $(V3_WARN) $(TIR_INC) $(SAFE_CFLAGS) \
	    -ffp-contract=off -ferror-limit=0 -fsyntax-only $$f || exit 1; \
	done
	@echo "tir safe-c check: OK"

# tir_kernels_neon.c is empty on x86 (TIR_NEON undefined), so the ratchet
# above never checks it; cross-check it with safecc --target. The SVE
# translation unit stays out: Safe C 0.5.14's ClangIR pass has no SVE
# builtin support at all (its signatures still match tir_kernels.h).
tir-neon-safe-c-check: | build
	@for m in "-fsyntax-only" "-O1 -c -o /dev/null"; do \
	  $(SAFECC) --target=aarch64-linux-gnu $(V3_CSTD) $(V3_WARN) $(TIR_INC) \
	    $(SAFE_CFLAGS) -ffp-contract=off -ferror-limit=0 $$m \
	    tools/resize/src/tir_kernels_neon.c || exit 1; \
	done
	@echo "tir NEON safe-c cross-check: OK"

# Strict and plain-C objects of each library must agree on struct layouts and
# prototypes (a __bidi_indexable pointer is three words only in strict code).
SAFEC_ABI = python3 test/v3/safec_abi_check.py --strict-cc $(strip $(SAFECC)) \
            --plain-cc $(strip $(SAFECLANG))
safe-c-abi-check: safe-c-abi-check-v3 safe-c-abi-check-v3-threads \
                  safe-c-abi-check-tocio safe-c-abi-check-tir safe-c-abi-check-texcomp
safe-c-abi-check-v3:
	@$(SAFEC_ABI) --name v3 --strict "$(SAFEC_V3_SRC)" --plain "$(SAFEC_V3_PLAIN)" \
	  --headers "$(wildcard src/*.h)" -- $(V3_CSTD) $(V3_DEFS) $(V3_INC) $(SAFE_C_INC)
safe-c-abi-check-v3-threads:
	@$(SAFEC_ABI) --name v3-threads --strict "$(SAFEC_V3_SRC)" --plain "$(SAFEC_V3_PLAIN)" \
	  --headers "$(wildcard src/*.h)" -- $(V3_CSTD) $(V3_DEFS) $(V3_INC) $(SAFE_C_INC) \
	  -DEXR_USE_THREADS -DEXR_THREADS_PTHREAD
safe-c-abi-check-tocio:
	@$(SAFEC_ABI) --name tocio --strict "$(TOC_SAFEC_SRC)" --plain "$(TOC_PLAINC_SRC)" \
	  --headers "$(wildcard sandbox/tocio/src/*.h)" -- $(V3_CSTD) $(TOC_INC)
safe-c-abi-check-tir:
	@$(SAFEC_ABI) --name tir --strict "$(TIR_SAFEC_SRC)" \
	  --plain "$(filter-out $(SAFE_C_FILES_TIR),$(TIR_SRC))" \
	  --headers "$(wildcard tools/resize/src/*.h)" -- $(V3_CSTD) $(TIR_INC)
safe-c-abi-check-texcomp:
	@$(SAFEC_ABI) --name texcomp --strict "$(TEXCOMP_SAFEC_SRC)" \
	  --plain "$(filter-out $(TEXCOMP_SAFEC_SRC),$(TEXCOMP_SRC))" \
	  --headers "$(wildcard tools/texcomp/src/*.h tools/texcomp/src/safe_c_types/*.h)" \
	  -- $(V3_CSTD) $(TEXCOMP_INC)

# Non-gating report over ALL sources; seeds the SAFE_C_FILES_* ratchet lists.
safe-c-report: | build
	@for f in $(V3_SRC); do \
	  n=`$(SAFECC) $(V3_CSTD) $(V3_DEFS) $(V3_INC) $(SAFE_C_INC) $(SAFE_CFLAGS) \
	    -ferror-limit=0 -fsyntax-only $$f 2>&1 | grep -c 'error:' || true`; \
	  echo "$$n $$f"; \
	done | sort -rn

safe-c: safe-c-clang-gate safe-c-clang-lib safe-c-check

# ---- v3 mixed Safe C archive ----------------------------------------------
# Ratchet sources are compiled with strict safecc; the remaining first-party
# sources and vendored deps use the Safe C toolchain's plain clang.
SAFEC_V3_DIR = build/safec-v3
SAFEC_V3_SRC = $(filter $(SAFE_C_FILES_V3),$(V3_SRC))
SAFEC_V3_PLAIN = $(filter-out $(SAFE_C_FILES_V3),$(V3_SRC))
SAFEC_V3_OBJ = $(patsubst src/%.c,$(SAFEC_V3_DIR)/%.o,$(SAFEC_V3_SRC))
SAFEC_V3_PLAIN_OBJ = $(patsubst src/%.c,$(SAFEC_V3_DIR)/plain-%.o,$(SAFEC_V3_PLAIN))

$(SAFEC_V3_DIR):
	@mkdir -p $@

$(SAFEC_V3_DIR)/%.o: src/%.c $(V3_PRIV_HDR) | $(SAFEC_V3_DIR)
	$(SAFECC) $(V3_CSTD) $(V3_WARN) $(V3_DEFS) $(V3_INC) $(SAFE_C_INC) $(SAFE_CFLAGS) \
	  -O2 -g -c $< -o $@

$(SAFEC_V3_DIR)/plain-%.o: src/%.c $(V3_PRIV_HDR) | $(SAFEC_V3_DIR)
	$(SAFECLANG) $(V3_CSTD) $(V3_WARN) $(V3_DEFS) $(V3_INC) $(SAFE_C_INC) \
	  -O2 -g -c $< -o $@

# as for the plain library: the JPEG XL object follows its flags, and the
# archive keeps no member from another choice of codec
$(SAFEC_V3_DIR)/plain-exr_jxl_api.o: build/.jxl-flags

# nanozstd's codec is strict Safe C too: its two sources as their own objects,
# and the TinyEXR adapter (void * casts) in plain C without them.
NANOZSTD_SAFEC_SRC = deps/nanozstd/src/nanozstd_decode.c deps/nanozstd/src/nanozstd_encode.c
ifeq ($(EXR_ZSTD),nanozstd)
  SAFEC_ZSTD_OBJ = $(patsubst deps/nanozstd/src/%.c,$(SAFEC_V3_DIR)/%.o,$(NANOZSTD_SAFEC_SRC)) \
                   $(SAFEC_V3_DIR)/plain-tinyexr_nanozstd.o
else
  SAFEC_ZSTD_OBJ = $(ZSTD_OBJ)
endif

$(patsubst deps/nanozstd/src/%.c,$(SAFEC_V3_DIR)/%.o,$(NANOZSTD_SAFEC_SRC)): \
    $(SAFEC_V3_DIR)/%.o: deps/nanozstd/src/%.c $(ZSTD_DEPS) | $(SAFEC_V3_DIR)
	$(SAFECC) $(V3_CSTD) $(V3_WARN) -Ideps/nanozstd -Ideps/nanozstd/src $(SAFE_CFLAGS) \
	  -O2 -g -c $< -o $@

$(SAFEC_V3_DIR)/plain-tinyexr_nanozstd.o: $(ZSTD_SRC) $(ZSTD_DEPS) deps/zstd/tinyexr_zstd.h build/.zstd-flags | $(SAFEC_V3_DIR)
	$(SAFECLANG) $(V3_CSTD) $(V3_INC) -DTINYEXR_NANOZSTD_LINKED -O2 -g -w -c $< -o $@

# So is nanojpxl's, when a JPEG XL flag builds it in.
NANOJPXL_SAFEC_OBJ = $(NANOJPXL_PARTS:%=$(SAFEC_V3_DIR)/nanojpxl_%.o)
SAFEC_LD_OBJ = $(filter-out build/nanojpxl_%.o,$(LD_OBJ)) \
               $(if $(filter build/nanojpxl_%.o,$(LD_OBJ)),$(NANOJPXL_SAFEC_OBJ))

$(NANOJPXL_SAFEC_OBJ): $(SAFEC_V3_DIR)/nanojpxl_%.o: deps/nanojpxl/src/nanojpxl_%.c $(NANOJPXL_HDR) | $(SAFEC_V3_DIR)
	$(SAFECC) $(V3_CSTD) $(V3_WARN) -Ideps/nanojpxl -Ideps/nanojpxl/src $(SAFE_CFLAGS) \
	  -O2 -g -c $< -o $@

build/libtinyexr3-safec.a: $(SAFEC_V3_OBJ) $(SAFEC_V3_PLAIN_OBJ) $(SAFEC_ZSTD_OBJ) $(SAFEC_LD_OBJ) $(CUEW_OBJ) $(VKEW_OBJ) build/.zstd-flags build/.jxl-flags | build
	rm -f $@
	$(AR) rcs $@ $(filter %.o,$^)

safe-c-lib: build/libtinyexr3-safec.a
	@echo "built build/libtinyexr3-safec.a"

# Link and run the v3 unit suite against the mixed Safe C archive.
safe-c-lib-test: build/libtinyexr3-safec.a test/unit/test_exr_v3.c \
                 test/unit/test_exr_streaming.c web/viewer/exr_viewer_wasm.c | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(V3_DEFS) $(V3_INC) -O1 -g \
	  -ffp-contract=off test/unit/test_exr_v3.c build/libtinyexr3-safec.a $(THREAD_LIBS) -lm \
	  -o build/test_exr_v3_safec
	./build/test_exr_v3_safec
	$(CC) $(V3_CSTD) -Wall -Wextra $(V3_DEFS) $(V3_INC) -O1 -g \
	  -ffp-contract=off -DEXR_TEST_VIEWER test/unit/test_exr_streaming.c web/viewer/exr_viewer_wasm.c \
	  build/libtinyexr3-safec.a $(THREAD_LIBS) -lm -o build/test_exr_streaming_safec
	./build/test_exr_streaming_safec


# ---- libm-free math validation ---------------------------------------------
# Hosted-only ULP harness: the implementation under test is libm-free, libm is
# only the oracle. `make math-test` is the structured CI slice; `math-ulp-full`
# runs the exhaustive sweeps (several minutes, opt-in). `math-accurate-ulp`
# exhausts the accurate `log2f`/`exp2f` domains plus `powf(x,1)` (~5 minutes);
# `math-pow-one-ulp` exhausts only positive-normal `powf(x,1)` (~1 minute).
math-test: build/exr_math.o test/v3/math_ulp.c | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(V3_INC) -O2 -ffp-contract=off \
	  test/v3/math_ulp.c build/exr_math.o -lm -o build/math_ulp
	./build/math_ulp

math-ulp-full: build/exr_math.o test/v3/math_ulp.c | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(V3_INC) -O2 -ffp-contract=off \
	  test/v3/math_ulp.c build/exr_math.o -lm -o build/math_ulp
	./build/math_ulp --full

math-accurate-ulp: build/exr_math.o test/v3/math_ulp.c | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(V3_INC) -O2 -ffp-contract=off \
	  test/v3/math_ulp.c build/exr_math.o -lm -o build/math_ulp
	./build/math_ulp --accurate

math-pow-one-ulp: build/exr_math.o test/v3/math_ulp.c | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(V3_INC) -O2 -ffp-contract=off \
	  test/v3/math_ulp.c build/exr_math.o -lm -o build/math_ulp
	./build/math_ulp --pow-one

build/math_vectors: test/v3/math_vectors.c build/exr_math.o deps/math/exr_math.h | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(V3_INC) -O2 -ffp-contract=off \
	  $< build/exr_math.o -o $@

math-diff: build/math_vectors
	cd lean && $(LAKE) build mathcheck
	./build/math_vectors > build/math_vectors.txt
	./lean/.lake/build/bin/mathcheck build/math_vectors.txt
	@echo "math-diff: OK"

# Every libm entry point, single and float suffixed. Hosted tools may link -lm;
# the four shipped libraries must not reference any of these symbols.
LIBM_FORBIDDEN = log|logf|log10|log10f|log2|log2f|exp|expf|exp2|exp2f|exp10|exp10f|pow|powf|sqrt|sqrtf|cbrt|cbrtf|sin|sinf|cos|cosf|tan|tanf|asin|asinf|acos|acosf|atan|atanf|atan2|atan2f|sinh|sinhf|cosh|coshf|tanh|tanhf|asinh|asinhf|acosh|acoshf|atanh|atanhf|floor|floorf|ceil|ceilf|trunc|truncf|round|roundf|lround|lroundf|nearbyint|nearbyintf|rint|rintf|fabs|fabsf|fmod|fmodf|hypot|hypotf|ldexp|ldexpf|frexp|frexpf|scalbn|scalbnf|modf|modff|copysign|copysignf|nextafter|nextafterf|fmax|fmaxf|fmin|fminf|fma|fmaf|isnan|isinf|isfinite|signbit

libm-free-gate: lib resize-lib texcomp tocio-lib test/v3/libm_free_smoke.c | build
	@echo "  scan: shipped libraries reference no libm symbols"
	@for o in $(V3_OBJ) $(TIR_OBJ) $(TEXCOMP_OBJ) $(TOC_OBJ); do \
	  hit=`nm -u $$o 2>/dev/null | awk '{print $$NF}' | grep -wE '$(LIBM_FORBIDDEN)' || true`; \
	  if [ -n "$$hit" ]; then echo "  FAIL: $$o references:" $$hit; exit 1; fi; \
	done
	@echo "  link: smoke test against the four libs, no -lm"
	$(CC) $(V3_CSTD) -Wall -Wextra -Iinclude -O2 $(SAN) test/v3/libm_free_smoke.c \
	  build/libtinyexr3.a build/libtir.a build/libtexcomp.a build/libtocio.a \
	  -pthread -ldl -o build/libm_free_smoke
	ASAN_OPTIONS=detect_leaks=0 ./build/libm_free_smoke
	@echo "libm-free gate: OK"

# Lean formalization. Hydrate the pinned dependency cache with make lean-cache.
LEAN ?= lean
LAKE ?= lake
.PHONY: lean-cache
lean-cache:
	cd lean && $(LAKE) exe cache get

lean-check: lean-tools
	@echo "lean-check: OK"

.PHONY: texcomp-lean-check
texcomp-lean-check:
	cd lean && $(LAKE) build Texcomp.Bc5Decode Texcomp.Bc3Decode Texcomp.Bc1Decode Texcomp.Bc4Decode Texcomp.Bc6hFull Texcomp.Bc7AllModes Texcomp.Bc1Bc3Bc5 Texcomp.Etc2AllModes Texcomp.AstcDecode
	@echo "texcomp-lean-check: OK"

.PHONY: tocio-bounds-diff
tocio-bounds-diff:
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Isandbox/tocio/include -Isandbox/tocio/src \
	  test/v3/tocio_bounds_vectors.c sandbox/tocio/src/*.c -lm -ldl \
	  -o build/tocio_bounds_vectors
	./build/tocio_bounds_vectors > build/lean-gen/tocio_bounds_vectors.txt
	cd lean && $(LAKE) build tocioboundscheck
	./lean/.lake/build/bin/tocioboundscheck build/lean-gen/tocio_bounds_vectors.txt
	@echo "tocio-bounds-diff: OK"

.PHONY: tocio-codegen-semantics-diff
tocio-codegen-semantics-diff:
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Isandbox/tocio/include -Isandbox/tocio/src \
	  -O1 -ffp-contract=off test/v3/tocio_model_vectors.c sandbox/tocio/src/*.c \
	  -lm -ldl -o build/tocio_model_vectors
	./build/tocio_model_vectors > build/lean-gen/tocio_model_vectors.txt
	cd lean && $(LAKE) build tociocgsemcheck
	./lean/.lake/build/bin/tociocgsemcheck build/lean-gen/tocio_model_vectors.txt
	@echo "tocio-codegen-semantics-diff: OK"

.PHONY: tocio-model-diff
tocio-model-diff:
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Isandbox/tocio/include -Isandbox/tocio/src \
	  -O1 -ffp-contract=off test/v3/tocio_model_vectors.c sandbox/tocio/src/*.c \
	  -lm -ldl -o build/tocio_model_vectors
	./build/tocio_model_vectors > build/lean-gen/tocio_model_vectors.txt
	cd lean && $(LAKE) build tociomodelcheck
	./lean/.lake/build/bin/tociomodelcheck build/lean-gen/tocio_model_vectors.txt
	@echo "tocio-model-diff: OK"

.PHONY: tile-geometry-diff
tile-geometry-diff:
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) $(V3_WARN) -Iinclude -Isrc test/v3/tile_geom_vectors.c \
	  -o build/tile_geom_vectors
	./build/tile_geom_vectors > build/lean-gen/tile_geom_vectors.txt
	cd lean && $(LAKE) build tilegeomcheck
	./lean/.lake/build/bin/tilegeomcheck build/lean-gen/tile_geom_vectors.txt
	@echo "tile-geometry-diff: OK"

.PHONY: mip-diff
mip-diff: lib
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) $(V3_WARN) $(V3_DEFS) $(V3_INC) test/v3/mip_vectors.c \
	  build/libtinyexr3.a $(THREAD_LIBS) -lm -o build/mip_vectors
	./build/mip_vectors > build/lean-gen/mip_vectors.txt
	cd lean && $(LAKE) build mipcheck
	./lean/.lake/build/bin/mipcheck build/lean-gen/mip_vectors.txt
	@echo "mip-diff: OK"

SPECTRAL_DIFF_FILES = $(sort $(wildcard data/colorchecker_spectral/[0-9]*.exr)) \
  data/colorchecker_spectral/colorchecker_320x224.exr

# Spectral-EXR layout (afichet/spectral-exr): C reader/writer vs lean/Exr/Spectral.lean.
.PHONY: spectral-diff
spectral-diff: lib
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) $(V3_WARN) -Iinclude -Isrc test/v3/spectral_vectors.c \
	  build/libtinyexr3.a -lm -pthread -o build/spectral_vectors
	./build/spectral_vectors build/lean-gen $(SPECTRAL_DIFF_FILES) \
	  > build/lean-gen/spectral_vectors.txt
	cd lean && $(LAKE) build spectralcheck
	./lean/.lake/build/bin/spectralcheck build/lean-gen/spectral_vectors.txt
	@echo "spectral-diff: OK"

.PHONY: zstd-diff
zstd-diff: lib
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) $(V3_WARN) -Iinclude -Isrc -Ideps/zstd -Ideps/math -Ideps/libdeflate \
	  test/v3/zstd_vectors.c build/libtinyexr3.a -lm -pthread -o build/zstd_vectors
	./build/zstd_vectors > build/lean-gen/zstd_vectors.txt
	cd lean && $(LAKE) build zstdcheck
	./lean/.lake/build/bin/zstdcheck build/lean-gen/zstd_vectors.txt
	@echo "zstd-diff: OK"

.PHONY: zstd-layout-diff
zstd-layout-diff: lib
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) $(V3_WARN) -Iinclude -Isrc -Ideps/zstd -Ideps/math -Ideps/libdeflate \
	  test/v3/zstd_layout_vectors.c build/libtinyexr3.a -lm -pthread -o build/zstd_layout_vectors
	./build/zstd_layout_vectors > build/lean-gen/zstd_layout_vectors.txt
	cd lean && $(LAKE) build zstdlayoutcheck
	./lean/.lake/build/bin/zstdlayoutcheck build/lean-gen/zstd_layout_vectors.txt
	@echo "zstd-layout-diff: OK"

# ZSTD payload-internal frame-header/raw-RLE block framing differential gate.
# Needs system libzstd; skipped cleanly when pkg-config cannot find it.
.PHONY: zstd-payload-diff
zstd-payload-diff: | build
	mkdir -p build/lean-gen
	@if ! pkg-config --exists libzstd; then echo "zstd-payload-diff: skip (libzstd not installed)"; exit 0; fi
	$(CC) $(V3_CSTD) $(V3_WARN) -O2 -ffp-contract=off -DZSTD_STATIC_LINKING_ONLY \
	  $$(pkg-config --cflags libzstd) test/v3/zstd_payload_vectors.c \
	  $$(pkg-config --libs libzstd) -o build/zstd_payload_vectors
	./build/zstd_payload_vectors > build/lean-gen/zstd_payload_vectors.txt
	cd lean && $(LAKE) build zstdpayloadcheck
	./lean/.lake/build/bin/zstdpayloadcheck build/lean-gen/zstd_payload_vectors.txt
	@echo "zstd-payload-diff: OK"

# ZSTD Huffman direct-weight tree description + canonical table builder.
.PHONY: zstd-huff-diff
zstd-huff-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -Wall -Wextra -Werror -O2 -Ideps/nanozstd -Ideps/nanozstd/src \
	  test/v3/zstd_huff_vectors.c -lm -o build/zstd_huff_vectors
	./build/zstd_huff_vectors > build/lean-gen/zstd_huff_vectors.txt
	cd lean && $(LAKE) build zstdhuffcheck
	./lean/.lake/build/bin/zstdhuffcheck build/lean-gen/zstd_huff_vectors.txt
	@echo "zstd-huff-diff: OK"

# ZSTD FSE normalized counts + decoding table construction.
.PHONY: zstd-fse-diff
zstd-fse-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -Wall -Wextra -Werror -O2 -Ideps/nanozstd -Ideps/nanozstd/src \
	  test/v3/zstd_fse_vectors.c -lm -o build/zstd_fse_vectors
	./build/zstd_fse_vectors > build/lean-gen/zstd_fse_vectors.txt
	cd lean && $(LAKE) build zstdfsecheck
	./lean/.lake/build/bin/zstdfsecheck build/lean-gen/zstd_fse_vectors.txt
	@echo "zstd-fse-diff: OK"

# ZSTD Huffman single-stream literal decoding (reverse bitstream + table).
.PHONY: zstd-huf-stream-diff
zstd-huf-stream-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -Wall -Wextra -Werror -O2 -Ideps/nanozstd -Ideps/nanozstd/src \
	  test/v3/zstd_huf_stream_vectors.c -lm -o build/zstd_huf_stream_vectors
	./build/zstd_huf_stream_vectors > build/lean-gen/zstd_huf_stream_vectors.txt
	cd lean && $(LAKE) build zstdhufstreamcheck
	./lean/.lake/build/bin/zstdhufstreamcheck build/lean-gen/zstd_huf_stream_vectors.txt
	@echo "zstd-huf-stream-diff: OK"

# ZSTD compressed blocks with single-/four-stream Huffman literals + zero seq.
.PHONY: zstd-huf-frame-diff
zstd-huf-frame-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -Wall -Wextra -Werror -O2 -Ideps/nanozstd -Ideps/nanozstd/src \
	  test/v3/zstd_huf_frame_vectors.c -lm -o build/zstd_huf_frame_vectors
	./build/zstd_huf_frame_vectors > build/lean-gen/zstd_huf_frame_vectors.txt
	cd lean && $(LAKE) build zstdpayloadcheck
	./lean/.lake/build/bin/zstdpayloadcheck build/lean-gen/zstd_huf_frame_vectors.txt
	@echo "zstd-huf-frame-diff: OK"

# ZSTD compressed blocks with nonzero sequences and full frame execution.
.PHONY: zstd-seq-diff
zstd-seq-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -Wall -Wextra -Werror -O2 -Ideps/nanozstd -Ideps/nanozstd/src \
	  test/v3/zstd_seq_vectors.c -lm -o build/zstd_seq_vectors
	./build/zstd_seq_vectors > build/lean-gen/zstd_seq_vectors.txt
	cd lean && $(LAKE) build zstdseqcheck
	./lean/.lake/build/bin/zstdseqcheck build/lean-gen/zstd_seq_vectors.txt
	@echo "zstd-seq-diff: OK"

# PIZ 14-bit fast Huffman table vs canonical-tree model. Compiles exr_piz.c
# with the test-only table oracle macro.
.PHONY: piz-fast-diff
piz-fast-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) $(V3_WARN) -Iinclude -Isrc -Ideps/zstd -Ideps/math -Ideps/libdeflate \
	  -DEXR_TEST_PIZ_FAST -c src/exr_piz.c -o build/exr_piz_test.o
	$(CC) $(V3_CSTD) $(V3_WARN) -Iinclude test/v3/piz_fast_vectors.c \
	  build/exr_piz_test.o build/libtinyexr3.a -lm -pthread -o build/piz_fast_vectors
	./build/piz_fast_vectors > build/lean-gen/piz_fast_vectors.txt
	cd lean && $(LAKE) build pizfastcheck
	./lean/.lake/build/bin/pizfastcheck build/lean-gen/piz_fast_vectors.txt
	@echo "piz-fast-diff: OK"

.PHONY: spectral-fourier-diff
spectral-fourier-diff: lib
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) $(V3_WARN) -Iinclude -Isrc test/v3/spectral_fourier_vectors.c \
	  build/libtinyexr3.a -lm -pthread -o build/spectral_fourier_vectors
	./build/spectral_fourier_vectors > build/lean-gen/spectral_fourier_vectors.txt
	cd lean && $(LAKE) build spectralfouriercheck
	./lean/.lake/build/bin/spectralfouriercheck build/lean-gen/spectral_fourier_vectors.txt
	@echo "spectral-fourier-diff: OK"

# Lossless JPEG XL EXR framing + mantissa-rounding vectors. Builds a temporary
# JXL-enabled oracle executable directly from the sources (default builds omit
# JPEG XL).
.PHONY: jxl-diff
jxl-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -w -DEXR_ENABLE_JXL_ENCODE -DEXR_ENABLE_JXL_DECODE \
	  -Iinclude -Isrc -Ideps/zstd -Ideps/math -Ideps/libdeflate -Ideps/nanojpxl \
	  test/v3/jxl_vectors.c $(V3_SRC) $(ZSTD_SRC) $(NANOJPXL_SRC) \
	  -lm -pthread -o build/jxl_vectors
	./build/jxl_vectors > build/lean-gen/jxl_vectors.txt
	cd lean && $(LAKE) build jxlcheck
	./lean/.lake/build/bin/jxlcheck build/lean-gen/jxl_vectors.txt
	@echo "jxl-diff: OK"

# JPEG XL container (jxlc/jxlp box) codestream extraction: nanojpxl C vs Lean.
.PHONY: jxl-codestream-diff
jxl-codestream-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -O2 -w -Ideps/nanojpxl -Ideps/nanojpxl/src \
	  test/v3/jxl_container_vectors.c $(NANOJPXL_SRC) -lm \
	  -o build/jxl_container_vectors
	./build/jxl_container_vectors > build/lean-gen/jxl_container_vectors.txt
	cd lean && $(LAKE) build jxlcontainercheck
	./lean/.lake/build/bin/jxlcontainercheck build/lean-gen/jxl_container_vectors.txt
	@echo "jxl-codestream-diff: OK"

# JPEG XL codestream bit reader / U32 / U64 / size header: nanojpxl C vs Lean.
.PHONY: jxl-bits-diff
jxl-bits-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -O2 -w -Ideps/nanojpxl -Ideps/nanojpxl/src \
	  test/v3/jxl_bits_vectors.c $(NANOJPXL_SRC) -lm \
	  -o build/jxl_bits_vectors
	./build/jxl_bits_vectors > build/lean-gen/jxl_bits_vectors.txt
	cd lean && $(LAKE) build jxlbitscheck
	./lean/.lake/build/bin/jxlbitscheck build/lean-gen/jxl_bits_vectors.txt
	@echo "jxl-bits-diff: OK"

.PHONY: jxl-entropy-diff
jxl-entropy-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -O2 -w -Ideps/nanojpxl -Ideps/nanojpxl/src \
	  test/v3/jxl_entropy_vectors.c deps/nanojpxl/src/nanojpxl_bits.c -lm \
	  -o build/jxl_entropy_vectors
	./build/jxl_entropy_vectors > build/lean-gen/jxl_entropy_vectors.txt
	cd lean && $(LAKE) build jxlentropycheck
	./lean/.lake/build/bin/jxlentropycheck build/lean-gen/jxl_entropy_vectors.txt
	@echo "jxl-entropy-diff: OK"

.PHONY: jxl-modular-diff
jxl-modular-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -O2 -w -Ideps/nanojpxl -Ideps/nanojpxl/src \
	  test/v3/jxl_modular_vectors.c deps/nanojpxl/src/nanojpxl_bits.c \
	  deps/nanojpxl/src/nanojpxl_entropy.c -lm -o build/jxl_modular_vectors
	./build/jxl_modular_vectors > build/lean-gen/jxl_modular_vectors.txt
	cd lean && $(LAKE) build jxlmodularcheck
	./lean/.lake/build/bin/jxlmodularcheck build/lean-gen/jxl_modular_vectors.txt
	@echo "jxl-modular-diff: OK"

.PHONY: jxl-stream-diff
jxl-stream-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -O2 -w -Ideps/nanojpxl -Ideps/nanojpxl/src \
	  test/v3/jxl_stream_vectors.c deps/nanojpxl/src/nanojpxl_bits.c \
	  deps/nanojpxl/src/nanojpxl_entropy.c -lm -o build/jxl_stream_vectors
	./build/jxl_stream_vectors > build/lean-gen/jxl_stream_vectors.txt
	cd lean && $(LAKE) build jxlstreamcheck
	./lean/.lake/build/bin/jxlstreamcheck build/lean-gen/jxl_stream_vectors.txt
	@echo "jxl-stream-diff: OK"

.PHONY: jxl-image-diff
jxl-image-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -O2 -w -Ideps/nanojpxl -Ideps/nanojpxl/src \
	  test/v3/jxl_image_vectors.c deps/nanojpxl/src/nanojpxl_bits.c \
	  deps/nanojpxl/src/nanojpxl_entropy.c deps/nanojpxl/src/nanojpxl_modular.c \
	  deps/nanojpxl/src/nanojpxl_encode.c deps/nanojpxl/src/nanojpxl_lossy.c \
	  deps/nanojpxl/src/nanojpxl_vardct.c deps/nanojpxl/src/nanojpxl_dct.c \
	  deps/nanojpxl/src/nanojpxl_filter.c -lm -o build/jxl_image_vectors
	./build/jxl_image_vectors > build/lean-gen/jxl_image_vectors.txt
	cd lean && $(LAKE) build jxlimagecheck
	./lean/.lake/build/bin/jxlimagecheck build/lean-gen/jxl_image_vectors.txt
	@echo "jxl-image-diff: OK"

.PHONY: jxl-toc-diff
jxl-toc-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -O2 -w -Ideps/nanojpxl -Ideps/nanojpxl/src \
	  test/v3/jxl_toc_vectors.c deps/nanojpxl/src/nanojpxl_bits.c \
	  deps/nanojpxl/src/nanojpxl_entropy.c deps/nanojpxl/src/nanojpxl_modular.c \
	  deps/nanojpxl/src/nanojpxl_encode.c deps/nanojpxl/src/nanojpxl_lossy.c \
	  deps/nanojpxl/src/nanojpxl_vardct.c deps/nanojpxl/src/nanojpxl_dct.c \
	  deps/nanojpxl/src/nanojpxl_filter.c -lm -o build/jxl_toc_vectors
	./build/jxl_toc_vectors > build/lean-gen/jxl_toc_vectors.txt
	cd lean && $(LAKE) build jxltoccheck
	./lean/.lake/build/bin/jxltoccheck build/lean-gen/jxl_toc_vectors.txt
	@echo "jxl-toc-diff: OK"

.PHONY: jxl-decode-diff
jxl-decode-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -O2 -w -Ideps/nanojpxl -Ideps/nanojpxl/src \
	  test/v3/jxl_decode_vectors.c deps/nanojpxl/src/nanojpxl_bits.c \
	  deps/nanojpxl/src/nanojpxl_entropy.c -lm -o build/jxl_decode_vectors
	./build/jxl_decode_vectors > build/lean-gen/jxl_decode_vectors.txt
	cd lean && $(LAKE) build jxldecodecheck
	./lean/.lake/build/bin/jxldecodecheck build/lean-gen/jxl_decode_vectors.txt
	@echo "jxl-decode-diff: OK"

.PHONY: jxl-ma-diff
jxl-ma-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -O2 -w -Ideps/nanojpxl -Ideps/nanojpxl/src \
	  test/v3/jxl_ma_vectors.c deps/nanojpxl/src/nanojpxl_bits.c \
	  deps/nanojpxl/src/nanojpxl_entropy.c deps/nanojpxl/src/nanojpxl_dct.c \
	  deps/nanojpxl/src/nanojpxl_filter.c -lm \
	  -o build/jxl_ma_vectors
	./build/jxl_ma_vectors > build/lean-gen/jxl_ma_vectors.txt
	cd lean && $(LAKE) build jxlmatreecheck
	./lean/.lake/build/bin/jxlmatreecheck build/lean-gen/jxl_ma_vectors.txt
	@echo "jxl-ma-diff: OK"

.PHONY: jxl-predict-diff
jxl-predict-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -O2 -w -Ideps/nanojpxl -Ideps/nanojpxl/src \
	  test/v3/jxl_predict_vectors.c deps/nanojpxl/src/nanojpxl_bits.c \
	  deps/nanojpxl/src/nanojpxl_entropy.c deps/nanojpxl/src/nanojpxl_dct.c \
	  deps/nanojpxl/src/nanojpxl_filter.c -lm -o build/jxl_predict_vectors
	./build/jxl_predict_vectors > build/lean-gen/jxl_predict_vectors.txt
	cd lean && $(LAKE) build jxlpredictcheck
	./lean/.lake/build/bin/jxlpredictcheck build/lean-gen/jxl_predict_vectors.txt
	@echo "jxl-predict-diff: OK"

.PHONY: jxl-palette-diff
jxl-palette-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -O2 -w -Ideps/nanojpxl -Ideps/nanojpxl/src \
	  test/v3/jxl_palette_vectors.c deps/nanojpxl/src/nanojpxl_bits.c \
	  deps/nanojpxl/src/nanojpxl_entropy.c deps/nanojpxl/src/nanojpxl_dct.c \
	  deps/nanojpxl/src/nanojpxl_filter.c -lm -o build/jxl_palette_vectors
	./build/jxl_palette_vectors > build/lean-gen/jxl_palette_vectors.txt
	cd lean && $(LAKE) build jxlpalettecheck
	./lean/.lake/build/bin/jxlpalettecheck build/lean-gen/jxl_palette_vectors.txt
	@echo "jxl-palette-diff: OK"

.PHONY: jxl-weight-diff
jxl-weight-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -O2 -w -Ideps/nanojpxl -Ideps/nanojpxl/src \
	  test/v3/jxl_weight_vectors.c deps/nanojpxl/src/nanojpxl_bits.c \
	  deps/nanojpxl/src/nanojpxl_entropy.c deps/nanojpxl/src/nanojpxl_dct.c \
	  deps/nanojpxl/src/nanojpxl_filter.c -lm -o build/jxl_weight_vectors
	./build/jxl_weight_vectors > build/lean-gen/jxl_weight_vectors.txt
	cd lean && $(LAKE) build jxlweightcheck
	./lean/.lake/build/bin/jxlweightcheck build/lean-gen/jxl_weight_vectors.txt
	@echo "jxl-weight-diff: OK"

.PHONY: jxl-props-diff
jxl-props-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -O2 -w -Ideps/nanojpxl -Ideps/nanojpxl/src \
	  test/v3/jxl_props_vectors.c deps/nanojpxl/src/nanojpxl_bits.c \
	  deps/nanojpxl/src/nanojpxl_entropy.c deps/nanojpxl/src/nanojpxl_dct.c \
	  deps/nanojpxl/src/nanojpxl_filter.c -lm -o build/jxl_props_vectors
	./build/jxl_props_vectors > build/lean-gen/jxl_props_vectors.txt
	cd lean && $(LAKE) build jxlpropscheck
	./lean/.lake/build/bin/jxlpropscheck build/lean-gen/jxl_props_vectors.txt
	@echo "jxl-props-diff: OK"

.PHONY: jxl-channel-diff
jxl-channel-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -O2 -w -Ideps/nanojpxl -Ideps/nanojpxl/src \
	  test/v3/jxl_channel_vectors.c deps/nanojpxl/src/nanojpxl_bits.c \
	  deps/nanojpxl/src/nanojpxl_entropy.c deps/nanojpxl/src/nanojpxl_dct.c \
	  deps/nanojpxl/src/nanojpxl_filter.c -lm -o build/jxl_channel_vectors
	./build/jxl_channel_vectors > build/lean-gen/jxl_channel_vectors.txt
	cd lean && $(LAKE) build jxlchannelcheck
	./lean/.lake/build/bin/jxlchannelcheck build/lean-gen/jxl_channel_vectors.txt
	@echo "jxl-channel-diff: OK"

.PHONY: jxl-transforms-diff
jxl-transforms-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -O2 -w -Ideps/nanojpxl -Ideps/nanojpxl/src \
	  test/v3/jxl_transforms_vectors.c deps/nanojpxl/src/nanojpxl_bits.c \
	  deps/nanojpxl/src/nanojpxl_entropy.c deps/nanojpxl/src/nanojpxl_dct.c \
	  deps/nanojpxl/src/nanojpxl_filter.c -lm -o build/jxl_transforms_vectors
	./build/jxl_transforms_vectors > build/lean-gen/jxl_transforms_vectors.txt
	cd lean && $(LAKE) build jxltransformscheck
	./lean/.lake/build/bin/jxltransformscheck build/lean-gen/jxl_transforms_vectors.txt
	@echo "jxl-transforms-diff: OK"

.PHONY: jxl-rle-diff
jxl-rle-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -O2 -w -Ideps/nanojpxl -Ideps/nanojpxl/src \
	  test/v3/jxl_rle_vectors.c deps/nanojpxl/src/nanojpxl_bits.c \
	  deps/nanojpxl/src/nanojpxl_entropy.c deps/nanojpxl/src/nanojpxl_dct.c \
	  deps/nanojpxl/src/nanojpxl_filter.c -lm -o build/jxl_rle_vectors
	./build/jxl_rle_vectors > build/lean-gen/jxl_rle_vectors.txt
	cd lean && $(LAKE) build jxlrlecheck
	./lean/.lake/build/bin/jxlrlecheck build/lean-gen/jxl_rle_vectors.txt
	@echo "jxl-rle-diff: OK"

.PHONY: jxl-wpfast-diff
jxl-wpfast-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -O2 -w -Ideps/nanojpxl -Ideps/nanojpxl/src \
	  test/v3/jxl_wpfast_vectors.c deps/nanojpxl/src/nanojpxl_bits.c \
	  deps/nanojpxl/src/nanojpxl_entropy.c deps/nanojpxl/src/nanojpxl_dct.c \
	  deps/nanojpxl/src/nanojpxl_filter.c -lm -o build/jxl_wpfast_vectors
	./build/jxl_wpfast_vectors > build/lean-gen/jxl_wpfast_vectors.txt
	cd lean && $(LAKE) build jxlwpfastcheck
	./lean/.lake/build/bin/jxlwpfastcheck build/lean-gen/jxl_wpfast_vectors.txt
	@echo "jxl-wpfast-diff: OK"

.PHONY: jxl-channels-full-diff
jxl-channels-full-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -O2 -w -Ideps/nanojpxl -Ideps/nanojpxl/src \
	  test/v3/jxl_channels_full_vectors.c deps/nanojpxl/src/nanojpxl_bits.c \
	  deps/nanojpxl/src/nanojpxl_entropy.c deps/nanojpxl/src/nanojpxl_dct.c \
	  deps/nanojpxl/src/nanojpxl_filter.c -lm -o build/jxl_channels_full_vectors
	./build/jxl_channels_full_vectors > build/lean-gen/jxl_channels_full_vectors.txt
	cd lean && $(LAKE) build jxlchannelfullcheck
	./lean/.lake/build/bin/jxlchannelfullcheck build/lean-gen/jxl_channels_full_vectors.txt
	@echo "jxl-channels-full-diff: OK"

.PHONY: jxl-plain-diff
jxl-plain-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -O2 -w -Ideps/nanojpxl -Ideps/nanojpxl/src \
	  test/v3/jxl_plain_vectors.c deps/nanojpxl/src/nanojpxl_bits.c \
	  deps/nanojpxl/src/nanojpxl_entropy.c deps/nanojpxl/src/nanojpxl_dct.c \
	  deps/nanojpxl/src/nanojpxl_filter.c -lm -o build/jxl_plain_vectors
	./build/jxl_plain_vectors > build/lean-gen/jxl_plain_vectors.txt
	cd lean && $(LAKE) build jxlplaincheck
	./lean/.lake/build/bin/jxlplaincheck build/lean-gen/jxl_plain_vectors.txt
	@echo "jxl-plain-diff: OK"

.PHONY: jxl-stream-setup-diff
jxl-stream-setup-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -O2 -w -Ideps/nanojpxl -Ideps/nanojpxl/src \
	  test/v3/jxl_stream_setup_vectors.c deps/nanojpxl/src/nanojpxl_bits.c \
	  deps/nanojpxl/src/nanojpxl_entropy.c deps/nanojpxl/src/nanojpxl_dct.c \
	  deps/nanojpxl/src/nanojpxl_filter.c -lm -o build/jxl_stream_setup_vectors
	./build/jxl_stream_setup_vectors > build/lean-gen/jxl_stream_setup_vectors.txt
	cd lean && $(LAKE) build jxlstreamsetupcheck
	./lean/.lake/build/bin/jxlstreamsetupcheck build/lean-gen/jxl_stream_setup_vectors.txt
	@echo "jxl-stream-setup-diff: OK"

.PHONY: spectral-round-diff
spectral-round-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -O2 -w test/v3/spectral_round_vectors.c -o build/spectral_round_vectors
	./build/spectral_round_vectors > build/lean-gen/spectral_round_vectors.txt
	cd lean && $(LAKE) build spectralroundcheck
	./lean/.lake/build/bin/spectralroundcheck build/lean-gen/spectral_round_vectors.txt
	@echo "spectral-round-diff: OK"

.PHONY: spectral-fourier-transform-diff
spectral-fourier-transform-diff: lib
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) $(V3_WARN) -Iinclude -Isrc test/v3/spectral_fourier_transform_vectors.c \
	  build/libtinyexr3.a -lm -pthread -o build/spectral_fourier_transform_vectors
	./build/spectral_fourier_transform_vectors > build/lean-gen/spectral_fourier_transform_vectors.txt
	cd lean && $(LAKE) build spectralfouriertransformcheck
	./lean/.lake/build/bin/spectralfouriertransformcheck build/lean-gen/spectral_fourier_transform_vectors.txt
	@echo "spectral-fourier-transform-diff: OK"

.PHONY: spectral-transcend-diff
spectral-transcend-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) $(V3_WARN) -O2 -ffp-contract=off -Ideps/math \
	  test/v3/spectral_transcend_vectors.c -o build/spectral_transcend_vectors
	./build/spectral_transcend_vectors > build/lean-gen/spectral_transcend_vectors.txt
	cd lean && $(LAKE) build spectraltranscendcheck
	./lean/.lake/build/bin/spectraltranscendcheck build/lean-gen/spectral_transcend_vectors.txt
	@echo "spectral-transcend-diff: OK"

# Lossy JPEG XL v3 framing/selection vectors. Needs libjxl for the encoder;
# skipped cleanly when the system library is unavailable.
.PHONY: jxl-lossy-diff
jxl-lossy-diff: | build
	mkdir -p build/lean-gen
	@if pkg-config --exists libjxl; then \
	  $(CC) $(V3_CSTD) -w -DEXR_ENABLE_JXL_ENCODE -DEXR_ENABLE_JXL_DECODE -DEXR_JXL_ENCODE_LIBJXL \
	    -Iinclude -Isrc -Ideps/zstd -Ideps/math -Ideps/libdeflate -Ideps/nanojpxl \
	    $$(pkg-config --cflags libjxl) \
	    test/v3/jxl_lossy_vectors.c $(V3_SRC) $(ZSTD_SRC) $(NANOJPXL_SRC) \
	    $$(pkg-config --libs libjxl) -lm -pthread -o build/jxl_lossy_vectors && \
	  ./build/jxl_lossy_vectors > build/lean-gen/jxl_lossy_vectors.txt && \
	  (cd lean && $(LAKE) build jxllossycheck) && \
	  ./lean/.lake/build/bin/jxllossycheck build/lean-gen/jxl_lossy_vectors.txt && \
	  echo "jxl-lossy-diff: OK"; \
	else echo "jxl-lossy-diff: skip (libjxl not installed)"; fi

.PHONY: jxl-vardct-diff
jxl-vardct-diff: | build
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) -O2 -w -Ideps/nanojpxl -Ideps/nanojpxl/src \
	  test/v3/jxl_vardct_vectors.c deps/nanojpxl/src/nanojpxl_bits.c \
	  deps/nanojpxl/src/nanojpxl_entropy.c deps/nanojpxl/src/nanojpxl_modular.c \
	  deps/nanojpxl/src/nanojpxl_decode.c \
	  -lm -o build/jxl_vardct_vectors
	./build/jxl_vardct_vectors > build/lean-gen/jxl_vardct_vectors.txt
	cd lean && $(LAKE) build jxlvardctcheck
	./lean/.lake/build/bin/jxlvardctcheck build/lean-gen/jxl_vardct_vectors.txt
	@echo "jxl-vardct-diff: OK"

# JPEG XL lossless measurement (sandbox; needs system libjxl).
.PHONY: jxl-bench
build/jxl_bench: sandbox/jxl/jxl_bench.c lib | build
ifneq ($(JXLDEC_DIR),)
	$(CC) -std=c11 -O2 -g -c $(JXLDEC_DIR)/jxl.c -o build/jxldec.o
endif
	$(CC) $(V3_CSTD) -Wall -Wextra -Werror -Iinclude -O2 -g \
	  $(if $(JXLDEC_DIR),-DBENCH_JXLDEC -isystem $(JXLDEC_DIR)) sandbox/jxl/jxl_bench.c \
	  build/libtinyexr3.a $(if $(JXLDEC_DIR),build/jxldec.o) -ljxl \
	  $(THREAD_LIBS) -lm -o $@

# Sandbox experiment: lossless JPEG (tinydng LJ92) for spectral data.
.PHONY: spectral-lj92-bench
spectral-lj92-bench: lib
	$(CC) $(V3_CSTD) -O2 -Wall -Wextra -Werror -Iinclude -Isandbox/spectral_lj92 \
	  sandbox/spectral_lj92/lj92_spectral_bench.c sandbox/spectral_lj92/tiny_dng_ljpeg92_v2.c \
	  build/libtinyexr3.a -lm -pthread -o build/lj92_spectral_bench
	./build/lj92_spectral_bench
	./build/lj92_spectral_bench data/colorchecker_spectral/colorchecker_320x224.exr

.PHONY: image-budget-diff
image-budget-diff: lib
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) $(V3_WARN) -Iinclude -Isrc test/v3/image_budget_vectors.c \
	  build/libtinyexr3.a -lm -pthread -o build/image_budget_vectors
	./build/image_budget_vectors > build/lean-gen/image_budget_vectors.txt
	cd lean && $(LAKE) build imagebudgetcheck
	./lean/.lake/build/bin/imagebudgetcheck build/lean-gen/image_budget_vectors.txt
	@echo "image-budget-diff: OK"

.PHONY: reader-state-diff
reader-state-diff: lib
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) $(V3_WARN) -Iinclude -Isrc test/v3/reader_state_vectors.c \
	  build/libtinyexr3.a -lm -pthread -o build/reader_state_vectors
	./build/reader_state_vectors > build/lean-gen/reader_state_vectors.txt
	cd lean && $(LAKE) build readerstatecheck
	./lean/.lake/build/bin/readerstatecheck build/lean-gen/reader_state_vectors.txt
	@echo "reader-state-diff: OK"

.PHONY: header-validate-diff
header-validate-diff: lib
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) $(V3_WARN) -Iinclude -Isrc test/v3/header_validate_vectors.c \
	  build/libtinyexr3.a -lm -pthread -o build/header_validate_vectors
	./build/header_validate_vectors > build/lean-gen/header_validate_vectors.txt
	cd lean && $(LAKE) build headervalidatecheck
	./lean/.lake/build/bin/headervalidatecheck build/lean-gen/header_validate_vectors.txt
	@echo "header-validate-diff: OK"

.PHONY: deflate-diff
deflate-diff: lib
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) $(V3_WARN) -Iinclude -Isrc test/v3/deflate_vectors.c \
	  build/libtinyexr3.a -lm -pthread -o build/deflate_vectors
	./build/deflate_vectors > build/lean-gen/deflate_vectors.txt
	cd lean && $(LAKE) build deflatecheck
	./lean/.lake/build/bin/deflatecheck build/lean-gen/deflate_vectors.txt
	@echo "deflate-diff: OK"

# DEFLATE 14/11/8-bit fast decode tables, fast-loop and physical bit-buffer
# model. Compiles exr_deflate.c with the test-only oracle macros; streams
# exceed the fast-loop input/output margins.
.PHONY: deflate-fast-diff
deflate-fast-diff: lib
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) $(V3_WARN) -Iinclude -Isrc -Ideps/zstd -Ideps/math -Ideps/libdeflate \
	  -DEXR_TEST_DEFLATE_FAST -c src/exr_deflate.c -o build/exr_deflate_test.o
	$(CC) $(V3_CSTD) $(V3_WARN) -Iinclude -Isrc test/v3/deflate_fast_vectors.c \
	  build/exr_deflate_test.o build/libtinyexr3.a -lm -pthread -o build/deflate_fast_vectors
	./build/deflate_fast_vectors > build/lean-gen/deflate_fast_vectors.txt
	cd lean && $(LAKE) build deflatefastcheck
	./lean/.lake/build/bin/deflatefastcheck build/lean-gen/deflate_fast_vectors.txt
	@echo "deflate-fast-diff: OK"

.PHONY: deflate-enc-diff
deflate-enc-diff: lib
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) $(V3_WARN) -Iinclude -Isrc test/v3/deflate_enc_vectors.c \
	  build/libtinyexr3.a -lm -pthread -o build/deflate_enc_vectors
	./build/deflate_enc_vectors > build/lean-gen/deflate_enc_vectors.txt
	cd lean && $(LAKE) build deflateenccheck
	./lean/.lake/build/bin/deflateenccheck build/lean-gen/deflate_enc_vectors.txt
	@echo "deflate-enc-diff: OK"

.PHONY: jph-diff
jph-diff:
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Werror test/v3/jph_vectors.c -o build/jph_vectors
	./build/jph_vectors \
	  test/unit/regression/2by2_htj2k32.exr \
	  test/unit/regression/tiled_htj2k256.exr \
	  test/fuzzer/corpus_jph/2by2_htj2k32.exr \
	  test/fuzzer/corpus_jph/tiled_htj2k256.exr > build/lean-gen/jph_vectors.txt
	cd lean && $(LAKE) build jphcheck
	./lean/.lake/build/bin/jphcheck build/lean-gen/jph_vectors.txt
	@echo "jph-diff: OK"

.PHONY: texcomp-bc5-enc-img-diff
texcomp-bc5-enc-img-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc \
	  -Iexamples/common test/v3/tc_bc5_enc_img_vectors.c \
	  build/libtexcomp.a build/libtinyexr3.a -lm -pthread -o build/tc_bc5_enc_img_vectors
	./build/tc_bc5_enc_img_vectors > build/lean-gen/tc_bc5_enc_img_vectors.txt
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc \
	  -Iexamples/common test/v3/tc_bc6h_enc_img_vectors.c \
	  build/libtexcomp.a build/libtinyexr3.a -lm -pthread -o build/tc_bc6h_enc_img_vectors
	./build/tc_bc6h_enc_img_vectors > build/lean-gen/tc_bc6h_enc_img_vectors.txt
	cd lean && $(LAKE) build tcbc5encimgcheck
	./lean/.lake/build/bin/tcbc5encimgcheck build/lean-gen/tc_bc5_enc_img_vectors.txt
	./lean/.lake/build/bin/tcbc5encimgcheck build/lean-gen/tc_bc6h_enc_img_vectors.txt
	@echo "texcomp-bc5-enc-img-diff: OK"

.PHONY: texcomp-bc-img-diff
.PHONY: b44-table-diff
b44-table-diff: lib
	mkdir -p build/lean-gen
	cd lean && $(LAKE) build b44tablecheck
	$(CC) $(V3_CSTD) $(V3_WARN) -Iinclude -Isrc test/v3/b44_table_vectors.c \
	  build/libtinyexr3.a -lm -pthread -o build/b44_table_vectors
	./build/b44_table_vectors > build/lean-gen/b44_table_vectors.txt
	./lean/.lake/build/bin/b44tablecheck build/lean-gen/b44_table_vectors.txt
	@echo "b44-table-diff: OK"

.PHONY: b44-interior-diff
b44-interior-diff: lib
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) $(V3_WARN) -Iinclude -Isrc test/v3/b44_interior_vectors.c \
	  build/libtinyexr3.a -lm -pthread -o build/b44_interior_vectors
	./build/b44_interior_vectors > build/lean-gen/b44_interior_vectors.txt
	cd lean && $(LAKE) build b44interiorcheck
	./lean/.lake/build/bin/b44interiorcheck build/lean-gen/b44_interior_vectors.txt
	@echo "b44-interior-diff: OK"

.PHONY: texcomp-float-dec-diff
texcomp-float-dec-diff: $(TEXCOMP_OBJ)
	mkdir -p build/lean-gen
	cd lean && $(LAKE) build tcfloatdeccheck
	$(CC) $(V3_CSTD) -Wall -Wextra $(TEXCOMP_INC) -O2 -g \
	  test/v3/tc_float_dec_vectors.c $(TEXCOMP_OBJ) -lm -pthread -o build/tc_float_dec_vectors
	./build/tc_float_dec_vectors > build/lean-gen/tc_float_dec_vectors.txt
	./lean/.lake/build/bin/tcfloatdeccheck build/lean-gen/tc_float_dec_vectors.txt
	@echo "texcomp-float-dec-diff: OK"

texcomp-bc-img-diff: texcomp texcomp-bc135-diff
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc \
	  -Iexamples/common -Itools/texcomp/src test/v3/tc_bc_img_vectors.c \
	  build/libtexcomp.a build/libtinyexr3.a -lm -pthread -o build/tc_bc_img_vectors
	./build/tc_bc_img_vectors > build/lean-gen/tc_bc_img_vectors.txt
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc \
	  -Iexamples/common test/v3/tc_etc2_img_vectors.c \
	  build/libtexcomp.a build/libtinyexr3.a -lm -pthread -o build/tc_etc2_img_vectors
	./build/tc_etc2_img_vectors > build/lean-gen/tc_etc2_img_vectors.txt
	cd lean && $(LAKE) build tcbcimgcheck
	./lean/.lake/build/bin/tcbcimgcheck build/lean-gen/tc_bc_img_vectors.txt
	./lean/.lake/build/bin/tcbcimgcheck build/lean-gen/tc_etc2_img_vectors.txt
	@echo "texcomp-bc-img-diff: OK"

.PHONY: texcomp-bc6h-diff
texcomp-bc6h-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  test/v3/bc6h_vectors.c build/libtexcomp.a build/libtinyexr3.a -lm -pthread \
	  -o build/bc6h_gen
	./build/bc6h_gen build/lean-gen/bc6h_vectors.txt
	cd lean && $(LAKE) build bc6hcheck
	./lean/.lake/build/bin/bc6hcheck build/lean-gen/bc6h_vectors.txt

.PHONY: texcomp-bc7-diff
texcomp-bc7-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  test/v3/bc7_vectors.c build/libtexcomp.a build/libtinyexr3.a -lm -pthread \
	  -o build/bc7_gen
	./build/bc7_gen build/lean-gen/bc7_vectors.txt
	cd lean && $(LAKE) build bc7check
	./lean/.lake/build/bin/bc7check build/lean-gen/bc7_vectors.txt

.PHONY: texcomp-bc135-diff
texcomp-bc135-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  test/v3/bc135_vectors.c build/libtexcomp.a build/libtinyexr3.a -lm -pthread \
	  -o build/bc135_gen
	./build/bc135_gen build/lean-gen/bc135_vectors.txt
	cd lean && $(LAKE) build bc135check
	./lean/.lake/build/bin/bc135check build/lean-gen/bc135_vectors.txt

.PHONY: texcomp-etc2-diff
texcomp-etc2-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  test/v3/etc2_vectors.c build/libtexcomp.a build/libtinyexr3.a -lm -pthread \
	  -o build/etc2_gen
	./build/etc2_gen build/lean-gen/etc2_vectors.txt
	cd lean && $(LAKE) build etc2check
	./lean/.lake/build/bin/etc2check build/lean-gen/etc2_vectors.txt

.PHONY: texcomp-astc-diff
texcomp-astc-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  test/v3/astc_vectors.c build/libtexcomp.a build/libtinyexr3.a -lm -pthread \
	  -o build/astc_gen
	./build/astc_gen build/lean-gen/astc_vectors.txt
	cd lean && $(LAKE) build astccheck
	./lean/.lake/build/bin/astccheck build/lean-gen/astc_vectors.txt

.PHONY: texcomp-astc-hdr-diff
texcomp-astc-hdr-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  test/v3/astc_hdr_vectors.c build/libtexcomp.a build/libtinyexr3.a -lm -pthread \
	  -o build/astc_hdr_gen
	./build/astc_hdr_gen build/lean-gen/astc_hdr_vectors.txt
	cd lean && $(LAKE) build astchdrcheck
	./lean/.lake/build/bin/astchdrcheck build/lean-gen/astc_hdr_vectors.txt

.PHONY: texcomp-astc-pack-diff
texcomp-astc-pack-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  -Itools/texcomp/src test/v3/astc_pack_vectors.c build/libtexcomp.a build/libtinyexr3.a -lm -pthread \
	  -o build/astc_pack_gen
	./build/astc_pack_gen build/lean-gen/astc_pack_vectors.txt
	cd lean && $(LAKE) build astcpackcheck
	./lean/.lake/build/bin/astcpackcheck build/lean-gen/astc_pack_vectors.txt

.PHONY: texcomp-container-diff
texcomp-container-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  test/v3/dds_ktx_vectors.c build/libtexcomp.a build/libtinyexr3.a -lm -pthread \
	  -o build/dds_ktx_gen
	./build/dds_ktx_gen build/lean-gen/dds_ktx_vectors.txt
	cd lean && $(LAKE) build ddsktxcheck
	./lean/.lake/build/bin/ddsktxcheck build/lean-gen/dds_ktx_vectors.txt

.PHONY: texcomp-bc1-enc-diff
texcomp-bc1-enc-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  test/v3/bc1_enc_vectors.c build/libtexcomp.a build/libtinyexr3.a -lm -pthread \
	  -o build/bc1_enc_gen
	./build/bc1_enc_gen build/lean-gen/bc1_enc_vectors.txt
	cd lean && $(LAKE) build bc1enccheck
	./lean/.lake/build/bin/bc1enccheck build/lean-gen/bc1_enc_vectors.txt

.PHONY: texcomp-bc4-enc-diff
texcomp-bc4-enc-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  test/v3/bc4_enc_vectors.c build/libtexcomp.a build/libtinyexr3.a -lm -pthread \
	  -o build/bc4_enc_gen
	./build/bc4_enc_gen build/lean-gen/bc4_enc_vectors.txt
	cd lean && $(LAKE) build bc4enccheck
	./lean/.lake/build/bin/bc4enccheck build/lean-gen/bc4_enc_vectors.txt

.PHONY: texcomp-astc-quant-diff
texcomp-astc-quant-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  test/v3/astc_quant_vectors.c build/libtexcomp.a build/libtinyexr3.a -lm -pthread \
	  -o build/astc_quant_gen
	./build/astc_quant_gen build/lean-gen/astc_quant_vectors.txt
	cd lean && $(LAKE) build astcquantcheck
	./lean/.lake/build/bin/astcquantcheck build/lean-gen/astc_quant_vectors.txt

.PHONY: texcomp-bc7-pack-diff
texcomp-bc7-pack-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  test/v3/bc7_pack_vectors.c build/libtexcomp.a build/libtinyexr3.a -lm -pthread \
	  -o build/bc7_pack_gen
	./build/bc7_pack_gen build/lean-gen/bc7_pack_vectors.txt
	cd lean && $(LAKE) build bc7packcheck
	./lean/.lake/build/bin/bc7packcheck build/lean-gen/bc7_pack_vectors.txt

.PHONY: texcomp-bc7-m6-diff
texcomp-bc7-m6-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  test/v3/bc7_mode6_vectors.c build/libtexcomp.a build/libtinyexr3.a -lm -pthread \
	  -o build/bc7_m6_gen
	./build/bc7_m6_gen build/lean-gen/bc7_mode6_vectors.txt
	cd lean && $(LAKE) build bc7m6check
	./lean/.lake/build/bin/bc7m6check build/lean-gen/bc7_mode6_vectors.txt

.PHONY: texcomp-bc7-seed-diff
texcomp-bc7-seed-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  test/v3/bc7_seed_vectors.c build/libtexcomp.a build/libtinyexr3.a -lm -pthread \
	  -o build/bc7_seed_gen
	./build/bc7_seed_gen build/lean-gen/bc7_seed_vectors.txt
	cd lean && $(LAKE) build bc7seedcheck
	./lean/.lake/build/bin/bc7seedcheck build/lean-gen/bc7_seed_vectors.txt

.PHONY: texcomp-bc7-enc-diff
texcomp-bc7-enc-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  test/v3/bc7_enc_vectors.c build/libtexcomp.a build/libtinyexr3.a -lm -pthread \
	  -o build/bc7_enc_gen
	./build/bc7_enc_gen build/lean-gen/bc7_enc_vectors.txt
	cd lean && $(LAKE) build bc7enccheck2
	./lean/.lake/build/bin/bc7enccheck2 build/lean-gen/bc7_enc_vectors.txt

.PHONY: texcomp-bc6h-kern-diff
texcomp-bc6h-kern-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  test/v3/bc6h_kernel_vectors.c build/libtexcomp.a build/libtinyexr3.a -lm -pthread \
	  -o build/bc6h_kern_gen
	./build/bc6h_kern_gen build/lean-gen/bc6h_kernel_vectors.txt
	cd lean && $(LAKE) build bc6hkerncheck
	./lean/.lake/build/bin/bc6hkerncheck build/lean-gen/bc6h_kernel_vectors.txt

.PHONY: texcomp-bc6h-m0-diff
texcomp-bc6h-m0-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  test/v3/bc6h_mode0_vectors.c build/libtexcomp.a build/libtinyexr3.a -lm -pthread \
	  -o build/bc6h_m0_gen
	./build/bc6h_m0_gen build/lean-gen/bc6h_mode0_vectors.txt
	cd lean && $(LAKE) build bc6hm0check
	./lean/.lake/build/bin/bc6hm0check build/lean-gen/bc6h_mode0_vectors.txt

.PHONY: tocio-sqrt-diff
tocio-sqrt-diff: tocio-lib
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Isandbox/tocio/include -Isandbox/tocio/src \
	  test/v3/sqrt_vectors.c sandbox/tocio/src/toc_math.c -lm \
	  -o build/sqrt_gen
	./build/sqrt_gen build/lean-gen/sqrt_vectors.txt
	cd lean && $(LAKE) build sqrtcheck
	./lean/.lake/build/bin/sqrtcheck build/lean-gen/sqrt_vectors.txt

.PHONY: texcomp-bc6h-m1213-diff
texcomp-bc6h-m1213-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  test/v3/bc6h_mode1213_vectors.c build/libtexcomp.a build/libtinyexr3.a -lm -pthread \
	  -o build/bc6h_m1213_gen
	./build/bc6h_m1213_gen build/lean-gen/bc6h_mode1213_vectors.txt
	cd lean && $(LAKE) build bc6hm1213check
	./lean/.lake/build/bin/bc6hm1213check build/lean-gen/bc6h_mode1213_vectors.txt

.PHONY: texcomp-bc6h-m234-diff
texcomp-bc6h-m234-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  test/v3/bc6h_mode234_vectors.c build/libtexcomp.a build/libtinyexr3.a -lm -pthread \
	  -o build/bc6h_m234_gen
	./build/bc6h_m234_gen build/lean-gen/bc6h_mode234_vectors.txt
	cd lean && $(LAKE) build bc6hm234check
	./lean/.lake/build/bin/bc6hm234check build/lean-gen/bc6h_mode234_vectors.txt

.PHONY: texcomp-bc6h-m678-diff
texcomp-bc6h-m678-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  test/v3/bc6h_mode678_vectors.c build/libtexcomp.a build/libtinyexr3.a -lm -pthread \
	  -o build/bc6h_m678_gen
	./build/bc6h_m678_gen build/lean-gen/bc6h_mode678_vectors.txt
	cd lean && $(LAKE) build bc6hm678check
	./lean/.lake/build/bin/bc6hm678check build/lean-gen/bc6h_mode678_vectors.txt

.PHONY: texcomp-bc6h-m19-diff
texcomp-bc6h-m19-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  test/v3/bc6h_mode19_vectors.c build/libtexcomp.a build/libtinyexr3.a -lm -pthread \
	  -o build/bc6h_m19_gen
	./build/bc6h_m19_gen build/lean-gen/bc6h_mode19_vectors.txt
	cd lean && $(LAKE) build bc6hm19check
	./lean/.lake/build/bin/bc6hm19check build/lean-gen/bc6h_mode19_vectors.txt

.PHONY: texcomp-bc6h-sf16-diff
texcomp-bc6h-sf16-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  test/v3/bc6h_sf16_vectors.c build/libtexcomp.a build/libtinyexr3.a -lm -pthread \
	  -o build/bc6h_sf16_gen
	./build/bc6h_sf16_gen build/lean-gen/bc6h_sf16_vectors.txt
	cd lean && $(LAKE) build bc6hsf16check
	./lean/.lake/build/bin/bc6hsf16check build/lean-gen/bc6h_sf16_vectors.txt

.PHONY: texcomp-bc6h-block-diff
texcomp-bc6h-block-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  test/v3/bc6h_block_vectors.c build/libtexcomp.a build/libtinyexr3.a -lm -pthread \
	  -o build/bc6h_block_gen
	./build/bc6h_block_gen build/lean-gen/bc6h_block_vectors.txt
	cd lean && $(LAKE) build bc6hblockcheck
	./lean/.lake/build/bin/bc6hblockcheck build/lean-gen/bc6h_block_vectors.txt

.PHONY: texcomp-bc7-rdo-diff
texcomp-bc7-rdo-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  test/v3/bc7_rdo_vectors.c build/libtexcomp.a build/libtinyexr3.a -lm -pthread \
	  -o build/bc7_rdo_gen
	./build/bc7_rdo_gen build/lean-gen/bc7_rdo_vectors.txt
	cd lean && $(LAKE) build bc7rdocheck
	./lean/.lake/build/bin/bc7rdocheck build/lean-gen/bc7_rdo_vectors.txt

.PHONY: texcomp-astc-decim-diff
texcomp-astc-decim-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  -Itools/texcomp/src test/v3/astc_decim_vectors.c build/libtexcomp.a build/libtinyexr3.a \
	  -lm -pthread -o build/astc_decim_gen
	./build/astc_decim_gen build/lean-gen/astc_decim_vectors.txt
	cd lean && $(LAKE) build astcdecimcheck
	./lean/.lake/build/bin/astcdecimcheck build/lean-gen/astc_decim_vectors.txt

.PHONY: texcomp-astc-infill-diff
texcomp-astc-infill-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  -Itools/texcomp/src test/v3/astc_infill_vectors.c build/libtexcomp.a build/libtinyexr3.a \
	  -lm -pthread -o build/astc_infill_gen
	./build/astc_infill_gen build/lean-gen/astc_infill_vectors.txt
	cd lean && $(LAKE) build astcinfillcheck
	./lean/.lake/build/bin/astcinfillcheck build/lean-gen/astc_infill_vectors.txt

.PHONY: texcomp-astc-blockmode-diff
texcomp-astc-blockmode-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  -Itools/texcomp/src test/v3/astc_blockmode_vectors.c build/libtexcomp.a \
	  build/libtinyexr3.a -lm -pthread -o build/astc_blockmode_gen
	./build/astc_blockmode_gen build/lean-gen/astc_blockmode_vectors.txt
	cd lean && $(LAKE) build astcblockmodecheck
	./lean/.lake/build/bin/astcblockmodecheck build/lean-gen/astc_blockmode_vectors.txt

.PHONY: texcomp-astc-partition-diff
texcomp-astc-partition-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  -Itools/texcomp/src test/v3/astc_partition_vectors.c build/libtexcomp.a \
	  build/libtinyexr3.a -lm -pthread -o build/astc_partition_gen
	./build/astc_partition_gen build/lean-gen/astc_partition_vectors.txt
	cd lean && $(LAKE) build astcpartitioncheck
	./lean/.lake/build/bin/astcpartitioncheck build/lean-gen/astc_partition_vectors.txt

.PHONY: texcomp-astc-candidates-diff
texcomp-astc-candidates-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  -Itools/texcomp/src test/v3/astc_candidates_vectors.c build/libtexcomp.a \
	  build/libtinyexr3.a -lm -pthread -o build/astc_candidates_gen
	./build/astc_candidates_gen build/lean-gen/astc_candidates_vectors.txt
	cd lean && $(LAKE) build astccandidatescheck
	./lean/.lake/build/bin/astccandidatescheck build/lean-gen/astc_candidates_vectors.txt

.PHONY: texcomp-astc-endpoints-diff
texcomp-astc-endpoints-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  -Itools/texcomp/src test/v3/astc_endpoints_vectors.c build/libtexcomp.a \
	  build/libtinyexr3.a -lm -pthread -o build/astc_endpoints_gen
	./build/astc_endpoints_gen build/lean-gen/astc_endpoints_vectors.txt
	cd lean && $(LAKE) build astcendpointscheck
	./lean/.lake/build/bin/astcendpointscheck build/lean-gen/astc_endpoints_vectors.txt

.PHONY: texcomp-astc-fits-diff
texcomp-astc-fits-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  -Itools/texcomp/src test/v3/astc_fits_vectors.c build/libtexcomp.a \
	  build/libtinyexr3.a -lm -pthread -o build/astc_fits_gen
	./build/astc_fits_gen build/lean-gen/astc_fits_vectors.txt
	cd lean && $(LAKE) build astcfitscheck
	./lean/.lake/build/bin/astcfitscheck build/lean-gen/astc_fits_vectors.txt

.PHONY: texcomp-astc-lsq-diff
texcomp-astc-lsq-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  -Itools/texcomp/src test/v3/astc_lsq_vectors.c build/libtexcomp.a \
	  build/libtinyexr3.a -lm -pthread -o build/astc_lsq_gen
	./build/astc_lsq_gen build/lean-gen/astc_lsq_vectors.txt
	cd lean && $(LAKE) build astclsqcheck
	./lean/.lake/build/bin/astclsqcheck build/lean-gen/astc_lsq_vectors.txt

.PHONY: texcomp-astc-partsel-diff
texcomp-astc-partsel-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  -Itools/texcomp/src test/v3/astc_partsel_vectors.c build/libtexcomp.a \
	  build/libtinyexr3.a -lm -pthread -o build/astc_partsel_gen
	./build/astc_partsel_gen build/lean-gen/astc_partsel_vectors.txt
	cd lean && $(LAKE) build astcpartselcheck
	./lean/.lake/build/bin/astcpartselcheck build/lean-gen/astc_partsel_vectors.txt

.PHONY: texcomp-astc-score-diff
texcomp-astc-score-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  -Itools/texcomp/src test/v3/astc_score_vectors.c build/libtexcomp.a \
	  build/libtinyexr3.a -lm -pthread -o build/astc_score_gen
	./build/astc_score_gen build/lean-gen/astc_score_vectors.txt
	cd lean && $(LAKE) build astcscorecheck
	./lean/.lake/build/bin/astcscorecheck build/lean-gen/astc_score_vectors.txt

.PHONY: texcomp-astc-ise-diff
texcomp-astc-ise-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  -Itools/texcomp/src test/v3/astc_ise_vectors.c build/libtexcomp.a \
	  build/libtinyexr3.a -lm -pthread -o build/astc_ise_gen
	./build/astc_ise_gen build/lean-gen/astc_ise_vectors.txt
	cd lean && $(LAKE) build astcisecheck
	./lean/.lake/build/bin/astcisecheck build/lean-gen/astc_ise_vectors.txt

.PHONY: texcomp-astc-partenc-diff
texcomp-astc-partenc-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  -Itools/texcomp/src test/v3/astc_partenc_vectors.c build/libtexcomp.a \
	  build/libtinyexr3.a -lm -pthread -o build/astc_partenc_gen
	./build/astc_partenc_gen build/lean-gen/astc_partenc_vectors.txt
	cd lean && $(LAKE) build astcpartenccheck
	./lean/.lake/build/bin/astcpartenccheck build/lean-gen/astc_partenc_vectors.txt

.PHONY: texcomp-astc-dual-diff
texcomp-astc-dual-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  -Itools/texcomp/src test/v3/astc_dual_vectors.c build/libtexcomp.a \
	  build/libtinyexr3.a -lm -pthread -o build/astc_dual_gen
	./build/astc_dual_gen build/lean-gen/astc_dual_vectors.txt
	cd lean && $(LAKE) build astcdualcheck
	./lean/.lake/build/bin/astcdualcheck build/lean-gen/astc_dual_vectors.txt

.PHONY: texcomp-astc-ldr-diff
texcomp-astc-ldr-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  -Itools/texcomp/src test/v3/astc_ldr_vectors.c build/libtexcomp.a \
	  build/libtinyexr3.a -lm -pthread -o build/astc_ldr_gen
	./build/astc_ldr_gen build/lean-gen/astc_ldr_vectors.txt
	cd lean && $(LAKE) build astcldrcheck
	./lean/.lake/build/bin/astcldrcheck build/lean-gen/astc_ldr_vectors.txt

.PHONY: texcomp-astc-uastc-diff
texcomp-astc-uastc-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  -Itools/texcomp/src test/v3/astc_uastc_vectors.c build/libtexcomp.a \
	  build/libtinyexr3.a -lm -pthread -o build/astc_uastc_gen
	./build/astc_uastc_gen build/lean-gen/astc_uastc_vectors.txt
	cd lean && $(LAKE) build astcuastccheck
	./lean/.lake/build/bin/astcuastccheck build/lean-gen/astc_uastc_vectors.txt

.PHONY: texcomp-astc-hdrimg-diff
texcomp-astc-hdrimg-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  -Itools/texcomp/src test/v3/astc_hdrimg_vectors.c build/libtexcomp.a \
	  build/libtinyexr3.a -lm -pthread -o build/astc_hdrimg_gen
	./build/astc_hdrimg_gen build/lean-gen/astc_hdrimg_vectors.txt
	cd lean && $(LAKE) build astchdrimgcheck
	./lean/.lake/build/bin/astchdrimgcheck build/lean-gen/astc_hdrimg_vectors.txt

.PHONY: texcomp-astc-ldrimg-diff
texcomp-astc-ldrimg-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  -Itools/texcomp/src test/v3/astc_ldrimg_vectors.c build/libtexcomp.a \
	  build/libtinyexr3.a -lm -pthread -o build/astc_ldrimg_gen
	./build/astc_ldrimg_gen build/lean-gen/astc_ldrimg_vectors.txt
	cd lean && $(LAKE) build astcldrimgcheck
	./lean/.lake/build/bin/astcldrimgcheck build/lean-gen/astc_ldrimg_vectors.txt

.PHONY: texcomp-astc-ldrdec-diff
texcomp-astc-ldrdec-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  -Itools/texcomp/src test/v3/astc_ldrdec_vectors.c build/libtexcomp.a \
	  build/libtinyexr3.a -lm -pthread -o build/astc_ldrdec_gen
	./build/astc_ldrdec_gen build/lean-gen/astc_ldrdec_vectors.txt
	cd lean && $(LAKE) build astcldrdeccheck
	./lean/.lake/build/bin/astcldrdeccheck build/lean-gen/astc_ldrdec_vectors.txt

.PHONY: texcomp-uni-diff
texcomp-uni-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include test/v3/astc_uni_vectors.c \
	  build/libtexcomp.a -lm -pthread -o build/astc_uni_gen
	./build/astc_uni_gen build/lean-gen/astc_uni_vectors.txt
	cd lean && $(LAKE) build unicheck
	./lean/.lake/build/bin/unicheck build/lean-gen/astc_uni_vectors.txt

.PHONY: texcomp-uni-transcode-diff
texcomp-uni-transcode-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include test/v3/astc_uni_transcode_vectors.c \
	  build/libtexcomp.a -lm -pthread -o build/astc_uni_transcode_gen
	./build/astc_uni_transcode_gen build/lean-gen/astc_uni_transcode_vectors.txt
	cd lean && $(LAKE) build unitranscodecheck
	./lean/.lake/build/bin/unitranscodecheck build/lean-gen/astc_uni_transcode_vectors.txt

.PHONY: texcomp-etc2-enc-diff
texcomp-etc2-enc-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra $(TEXCOMP_INC) -Itools/texcomp/src test/v3/etc2_enc_vectors.c \
	  build/libtexcomp.a -lm -pthread -o build/etc2_enc_gen
	./build/etc2_enc_gen build/lean-gen/etc2_enc_vectors.txt
	cd lean && $(LAKE) build etc2enccheck
	./lean/.lake/build/bin/etc2enccheck build/lean-gen/etc2_enc_vectors.txt

.PHONY: texcomp-astc-hdrenc-diff
texcomp-astc-hdrenc-diff: texcomp
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common \
	  -Itools/texcomp/src test/v3/astc_hdrenc_vectors.c build/libtexcomp.a \
	  build/libtinyexr3.a -lm -pthread -o build/astc_hdrenc_gen
	./build/astc_hdrenc_gen build/lean-gen/astc_hdrenc_vectors.txt
	cd lean && $(LAKE) build astchdrenccheck
	./lean/.lake/build/bin/astchdrenccheck build/lean-gen/astc_hdrenc_vectors.txt

.PHONY: tocio-lean-check
tocio-lean-check:
	cd lean && $(LAKE) build Tocio.Op Tocio.Config Tocio.Transform Tocio.Lower Tocio.YamlTotal Tocio.Math Tocio.Ops Tocio.FixedFunc Tocio.YamlEngine Tocio.ConfigQuery Tocio.ProcessorModel Tocio.Builtins Tocio.CodegenC Tocio.CodegenGLSL Tocio.FloatBridge Tocio.FloatModel
	@echo "tocio-lean-check: OK"

.PHONY: tocio-diff
tocio-diff: tocio-lib
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Isandbox/tocio/include -Isandbox/tocio/src -O1 -ffp-contract=off \
	  test/v3/tocio_vectors.c sandbox/tocio/src/*.c -lm -ldl \
	  -o build/tocio_gen
	./build/tocio_gen build/lean-gen/tocio_vectors.txt
	cd lean && $(LAKE) build tociocheck
	./lean/.lake/build/bin/tociocheck build/lean-gen/tocio_vectors.txt

.PHONY: texcomp-lean-diff
texcomp-lean-diff: texcomp-test
	@echo "texcomp-lean-diff: C tests passed"

.PHONY: tocio-lut-diff
tocio-lut-diff: tocio-lib
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Isandbox/tocio/include -Isandbox/tocio/src -O1 -ffp-contract=off \
	  test/v3/lutfile_vectors.c sandbox/tocio/src/*.c -lm -ldl \
	  -o build/lutfile_gen
	./build/lutfile_gen build/lean-gen/lutfile_vectors.txt
	cd lean && $(LAKE) build lutcheck
	./lean/.lake/build/bin/lutcheck build/lean-gen/lutfile_vectors.txt

.PHONY: tocio-spi-diff
tocio-spi-diff: tocio-lib
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Isandbox/tocio/include -Isandbox/tocio/src -O1 -ffp-contract=off \
	  test/v3/spi_vectors.c sandbox/tocio/src/*.c -lm -ldl \
	  -o build/spi_gen
	./build/spi_gen build/lean-gen/spi_vectors.txt
	cd lean && $(LAKE) build spicheck
	./lean/.lake/build/bin/spicheck build/lean-gen/spi_vectors.txt

build/clf_gen: test/v3/clf_vectors.c test/v3/toc_aces2_recipe.h sandbox/tocio/tests/golden/clf_inv_golden.h \
               $(wildcard sandbox/tocio/src/*.[ch] sandbox/tocio/include/*.h) | build
	$(CC) -std=c11 -Wall -Wextra $(TOC_INC) -O1 -ffp-contract=off \
	  test/v3/clf_vectors.c $(TOC_SRC) -lm -ldl -o $@

.PHONY: tocio-clf-diff tocio-inverse3d-diff
tocio-clf-diff: CLF_VECTORS = build/lean-gen/clf_vectors.txt
tocio-inverse3d-diff: CLF_VECTORS = build/lean-gen/clf_inverse3d_vectors.txt
tocio-clf-diff tocio-inverse3d-diff: tocio-lib build/clf_gen
	mkdir -p build/lean-gen
	./build/clf_gen $(CLF_VECTORS) $(if $(filter tocio-inverse3d-diff,$@),--inverse3d)
	cd lean && $(LAKE) build clfcheck
	./lean/.lake/build/bin/clfcheck $(CLF_VECTORS)

.PHONY: tocio-csp-diff
tocio-csp-diff: tocio-lib
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Isandbox/tocio/include -Isandbox/tocio/src -O1 -ffp-contract=off \
	  test/v3/csp_vectors.c sandbox/tocio/src/*.c -lm -ldl \
	  -o build/csp_gen
	./build/csp_gen build/lean-gen/csp_vectors.txt
	cd lean && $(LAKE) build cspcheck
	./lean/.lake/build/bin/cspcheck build/lean-gen/csp_vectors.txt

tocio-yaml-diff: tocio-lib
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Isandbox/tocio/include -Isandbox/tocio/src -O1 -ffp-contract=off \
	  test/v3/yaml_vectors.c sandbox/tocio/src/*.c -lm -ldl \
	  -o build/yaml_gen
	./build/yaml_gen build/lean-gen/yaml_vectors.txt
	cd lean && $(LAKE) build yamlcheck
	./lean/.lake/build/bin/yamlcheck build/lean-gen/yaml_vectors.txt

tocio-config-diff: tocio-lib
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Isandbox/tocio/include -Isandbox/tocio/src -O1 -ffp-contract=off \
	  test/v3/config_vectors.c sandbox/tocio/src/*.c -lm -ldl \
	  -o build/config_gen
	./build/config_gen build/lean-gen/config_vectors.txt
	cd lean && $(LAKE) build configcheck
	./lean/.lake/build/bin/configcheck build/lean-gen/config_vectors.txt

tocio-proc-diff: tocio-lib
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Isandbox/tocio/include -Isandbox/tocio/src -O1 -ffp-contract=off \
	  test/v3/processor_vectors.c sandbox/tocio/src/*.c -lm -ldl \
	  -o build/proc_gen
	./build/proc_gen build/lean-gen/processor_vectors.txt
	cd lean && $(LAKE) build proccheck
	./lean/.lake/build/bin/proccheck build/lean-gen/processor_vectors.txt

tocio-codegen-diff: tocio-lib
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Isandbox/tocio/include -Isandbox/tocio/src -O1 -ffp-contract=off \
	  test/v3/codegen_vectors.c sandbox/tocio/src/*.c -lm -ldl \
	  -o build/cg_gen
	./build/cg_gen build/lean-gen/codegen_vectors.txt
	cd lean && $(LAKE) build codegencheck
	./lean/.lake/build/bin/codegencheck build/lean-gen/codegen_vectors.txt

tocio-glsl-diff: tocio-lib
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Isandbox/tocio/include -Isandbox/tocio/src -O1 -ffp-contract=off \
	  test/v3/glsl_vectors.c sandbox/tocio/src/*.c -lm -ldl \
	  -o build/glsl_gen
	./build/glsl_gen build/lean-gen/glsl_vectors.txt
	cd lean && $(LAKE) build glslcheck
	./lean/.lake/build/bin/glslcheck build/lean-gen/glsl_vectors.txt

.PHONY: tocio-lean-diff
# Every OpenColorIO built-in transform, then every other kind of transform as
# OpenColorIO writes it in a config, against values from OpenColorIO itself: the
# interpreter, JIT and generated C / GLSL / Metal, then the Lean model.
.PHONY: tocio-builtin-check tocio-builtin-lean-check
TOC_BUILTIN_GOLDEN := sandbox/tocio/tests/golden/builtin_golden.tsv
TOC_TRANSFORM_GOLDEN := sandbox/tocio/tests/golden/transform_golden.tsv
TOC_TRANSFORM_SKIP := sandbox/tocio/tests/golden/transform_unsupported.txt
TOC_CHECK_JOBS ?= $(shell getconf _NPROCESSORS_ONLN 2>/dev/null || echo 4)
tocio-builtin-check: | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(TOC_INC) -O1 -g $(TOC_SAN_JIT) -ffp-contract=off \
	  sandbox/tocio/tests/toc_builtin_check.c $(TOC_SRC) -lm -ldl -o build/toc_builtin_check
	./build/toc_builtin_check $(TOC_BUILTIN_GOLDEN) build/builtin-check $(TOC_CHECK_JOBS)
	./build/toc_builtin_check $(TOC_TRANSFORM_GOLDEN) build/transform-check \
	  $(TOC_CHECK_JOBS) $(TOC_TRANSFORM_SKIP)

tocio-builtin-lean-check:
	cd lean && $(LAKE) build builtincheck Tocio.BuiltinProofs Tocio.GradingProofs
	./lean/.lake/build/bin/builtincheck $(TOC_BUILTIN_GOLDEN) $(TOC_TRANSFORM_GOLDEN) \
	  $(TOC_TRANSFORM_SKIP)

tocio-lean-diff: tocio-test tocio-diff tocio-lut-diff tocio-spi-diff tocio-clf-diff tocio-inverse3d-diff tocio-aces2-gamut-diff tocio-aces2-reach-sweep tocio-walk-budget-test tocio-csp-diff tocio-yaml-diff tocio-config-diff tocio-proc-diff tocio-codegen-diff tocio-glsl-diff tocio-builtin-lean-check
	@echo "tocio-lean-diff: C tests + Lean differential passed"

PARSE_HARNESS = test/v3/parse_harness
CODEC_DIFF = build/codec_diff

# Every differential target in this Makefile, discovered from its rules.  Keep
# the aggregate sequential: many generators reuse build/lean-gen and object
# files, so parallel prerequisite execution would race.
LEAN_DIFF_TARGETS = $(sort $(shell sed -n 's/^\([A-Za-z0-9_-]*-diff\):.*/\1/p' $(firstword $(MAKEFILE_LIST))))

.PHONY: $(LEAN_DIFF_TARGETS) lean-status lean-diff-all
lean-status: lean-axiom-check
	@python3 lean/status.py

lean-diff-all:
	@set -e; for target in $(LEAN_DIFF_TARGETS); do \
	  echo "== $$target =="; \
	  $(MAKE) --no-print-directory $$target; \
	done
	@echo "lean-diff-all: $$(echo '$(LEAN_DIFF_TARGETS)' | wc -w) differential targets passed"

.PHONY: lean-tools lean-core-tools lean-validation-test lean-axiom-check
lean-tools: lean-core-tools
	cd lean && $(LAKE) build ExrSpec

lean-core-tools:
	cd lean && $(LAKE) build exrcheck exrgen codecgen

lean-axiom-check: lean-tools
	cd lean && $(LAKE) env lean AxiomAudit.lean

lean-validation-test: $(CODEC_DIFF) $(PARSE_HARNESS) build/rewrite_harness lean-tools
	python3 test/v3/test_lean_validation.py

.PHONY: lean-validation-sanitize
lean-validation-sanitize: $(V3_TEST_OBJ) $(ZSTD_TEST_OBJ) $(LD_TEST_OBJ) $(PARSE_HARNESS) build/rewrite_harness lean-tools
	$(CC) $(V3_CSTD) $(V3_WARN) $(V3_DEFS) $(V3_INC) -O1 -g $(SAN) \
	  test/v3/codec_diff.c $(V3_TEST_OBJ) $(ZSTD_TEST_OBJ) $(LD_TEST_OBJ) $(THREAD_LIBS) -lm -o build/codec_diff_sanitize
	@set -e; for seed in $(CODEC_SEEDS); do \
	  $(LEAN_CODECGEN) build/codec-vectors-sanitize.bin $$seed >/dev/null; \
	  ./build/codec_diff_sanitize build/codec-vectors-sanitize.bin; \
	  ./build/codec_diff_sanitize build/codec-vectors-sanitize.bin --intree; \
	done
	LEAN_CODEC_TEST_BIN="$(CURDIR)/build/codec_diff_sanitize" python3 test/v3/test_lean_validation.py

.PHONY: lean-openexr-test
build/openexr_zero_probe: test/v3/openexr_zero_probe.cpp | build
	pkg-config --exists OpenEXR
	$(CXX) -std=c++17 -Wall -Wextra -Werror $< $$(pkg-config --cflags --libs OpenEXR) -o $@

build/rewrite_harness: test/v3/rewrite_harness.c build/libtinyexr3.a | build
	$(CC) $(V3_CSTD) $(V3_WARN) -Iinclude -O2 $< build/libtinyexr3.a $(THREAD_LIBS) -lm -o $@

lean-openexr-test: build/openexr_zero_probe build/rewrite_harness $(PARSE_HARNESS) lean-core-tools
	LEAN_OPENEXR_TEST_BIN="$(CURDIR)/build/openexr_zero_probe" python3 test/v3/test_lean_validation.py ValidationTests.test_seeded_structures ValidationTests.test_openexr_probe_checks_samples ValidationTests.test_openexr_reads_c_deep_edge_tiles ValidationTests.test_deep_rle_chunk_payloads ValidationTests.test_deep_rle_raw_fallback

# Differential structural check: Lean model vs tinyexr v3 vs generated files.
LEAN_EXRCHECK = lean/.lake/build/bin/exrcheck
LEAN_EXRGEN = lean/.lake/build/bin/exrgen
LEAN_CODECGEN = lean/.lake/build/bin/codecgen
lean-diff: lib $(PARSE_HARNESS) lean-core-tools
	@mkdir -p build/lean-gen
	@set -e; for k in scanline tiled mipmap ripmap deepscanline deeptiled multipart; do \
	  $(LEAN_EXRGEN) build/lean-gen/$$k.exr 1 $$k >/dev/null; done
	$(LEAN_EXRGEN) build/lean-gen/deeptiled-edge.exr 42 deeptiled >/dev/null
	python3 test/v3/lean_diff.py test/unit/regression build/lean-gen $(EXR_IMAGES)

# Codec differential: PXR24/B44/RLE/ZIP/PIZ vs the Lean model.
CODEC_VECTORS = build/codec-vectors.bin

$(CODEC_DIFF): test/v3/codec_diff.c src/exr_piz.c build/libtinyexr3.a | build
	$(CC) $(V3_CSTD) -Wall -Wextra -Iinclude -Isrc -Ideps/zstd -O2 \
	  test/v3/codec_diff.c build/libtinyexr3.a -lm -o $(CODEC_DIFF)

CODEC_SEEDS ?= 12345 1 7 42 999 20240101 65535

codec-diff: $(CODEC_DIFF) lib lean-core-tools
	@mkdir -p build
	@set -e; for seed in $(CODEC_SEEDS); do \
	  $(LEAN_CODECGEN) $(CODEC_VECTORS) $$seed >/dev/null; \
	  echo "seed $$seed"; \
	  ./$(CODEC_DIFF) $(CODEC_VECTORS); \
	  ./$(CODEC_DIFF) $(CODEC_VECTORS) --intree; \
	done

lean-gen: lib lean-core-tools
	@mkdir -p build/lean-gen
	@set -e; for k in scanline tiled mipmap ripmap deepscanline deeptiled multipart; do \
	  $(LEAN_EXRGEN) build/lean-gen/$$k.exr 1 $$k >/dev/null; done
	$(LEAN_EXRGEN) build/lean-gen/deeptiled-edge.exr 42 deeptiled >/dev/null
	@echo "lean-gen: build/lean-gen/{scanline,tiled,mipmap,ripmap,deepscanline,deeptiled,deeptiled-edge,multipart}.exr"

# Regenerate the committed Lean fixtures in place (run after changing ExrGen).
lean-gen-update: lib lean-core-tools
	@set -e; for k in scanline tiled mipmap ripmap deepscanline deeptiled multipart; do \
	  $(LEAN_EXRGEN) test/unit/regression/leangen-$$k.exr 1 $$k >/dev/null; done
	$(LEAN_EXRGEN) test/unit/regression/leangen-deeptiled-edge.exr 42 deeptiled >/dev/null
	@echo "lean-gen-update: test/unit/regression/leangen-*.exr regenerated"

# Fail if the committed fixtures do not match the current exrgen.
lean-gen-check: lib lean-core-tools
	@mkdir -p build/lean-gen-check
	@set -e; for k in scanline tiled mipmap ripmap deepscanline deeptiled multipart; do \
	  $(LEAN_EXRGEN) build/lean-gen-check/$$k.exr 1 $$k >/dev/null; \
	  cmp -s build/lean-gen-check/$$k.exr test/unit/regression/leangen-$$k.exr || { \
	    echo "stale fixture: test/unit/regression/leangen-$$k.exr"; \
	    echo "regenerate with: make lean-gen-update"; exit 1; }; \
	done
	$(LEAN_EXRGEN) build/lean-gen-check/deeptiled-edge.exr 42 deeptiled >/dev/null
	@cmp -s build/lean-gen-check/deeptiled-edge.exr test/unit/regression/leangen-deeptiled-edge.exr || { \
	  echo "stale deep edge fixture; run make lean-gen-update"; exit 1; }
	@echo "lean-gen-check: fixtures current"

.PHONY: FORCE
FORCE:

# Sanitized objects are shared by test-c and fuzz-corpus. Track the complete
# compile configuration so changing SAN/THREADS/DEFLATE cannot silently reuse
# objects built with stale recovery or backend flags.
build/.v3-test-flags: FORCE | build
	@{ printf '%s\n' 'CC=$(CC)' 'SAN=$(SAN)' 'DEFS=$(V3_DEFS)' \
	    'INC=$(V3_INC)' 'ARCH=$(V3_ARCH)' 'THREADS=$(THREADS)'; } > $@.tmp
	@cmp -s $@.tmp $@ || mv $@.tmp $@
	@rm -f $@.tmp

build/test-%.o: src/%.c $(V3_PRIV_HDR) deps/zstd/tinyexr_zstd.h build/.v3-test-flags | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(V3_DEFS) $(V3_INC) -O1 -g $(SAN) -c $< -o $@

build/test-exr_math.o: src/exr_math.c deps/math/exr_math.h deps/math/exr_math_impl.h \
                       src/exr_internal.h include/exr.h build/.v3-test-flags | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(V3_DEFS) $(V3_INC) -O1 -g $(SAN) -ffp-contract=off -c $< -o $@

$(ZSTD_TEST_OBJ): $(ZSTD_SRC) $(ZSTD_DEPS) deps/zstd/tinyexr_zstd.h build/.v3-test-flags | build
	$(CC) $(V3_CSTD) $(V3_INC) -O1 -g $(SAN) -w -c $< -o $@

test-c: $(V3_TEST_OBJ) $(ZSTD_TEST_OBJ) $(LD_TEST_OBJ) test/unit/test_exr_v3.c | build
	python3 test/fuzzer/gen_bad_corpus.py build/fuzz-corpus-v3
	$(CC) $(V3_CSTD) -Wall -Wextra $(V3_DEFS) $(V3_INC) -O1 -g $(SAN) \
	  -ffp-contract=off test/unit/test_exr_v3.c $(V3_TEST_OBJ) $(ZSTD_TEST_OBJ) $(LD_TEST_OBJ) $(THREAD_LIBS) -lm -o build/test_exr_v3
	ASAN_OPTIONS="$${ASAN_OPTIONS:-detect_leaks=1}" ./build/test_exr_v3
	$(CC) $(V3_CSTD) -Wall -Wextra $(V3_DEFS) $(V3_INC) -O1 -g $(SAN) \
	  -ffp-contract=off -DEXR_TEST_VIEWER test/unit/test_exr_streaming.c web/viewer/exr_viewer_wasm.c $(V3_TEST_OBJ) $(ZSTD_TEST_OBJ) $(LD_TEST_OBJ) $(THREAD_LIBS) -lm -o build/test_exr_streaming
	ASAN_OPTIONS="$${ASAN_OPTIONS:-detect_leaks=1}" ./build/test_exr_streaming

# Allocator-failure (OOM) coverage: fail the N-th allocation until each public
# load/save/reader/writer operation succeeds, under ASan/UBSan/LSan.
test-oom: $(V3_TEST_OBJ) $(ZSTD_TEST_OBJ) $(LD_TEST_OBJ) test/unit/test_exr_oom.c | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(V3_DEFS) $(V3_INC) -O1 -g $(SAN) \
	  -ffp-contract=off test/unit/test_exr_oom.c $(V3_TEST_OBJ) $(ZSTD_TEST_OBJ) $(LD_TEST_OBJ) $(THREAD_LIBS) -lm -o build/test_exr_oom
	ASAN_OPTIONS="$${ASAN_OPTIONS:-detect_leaks=1}" ./build/test_exr_oom

# Randomized synthetic round-trip property tests across every lossless codec.
test-prop: $(V3_TEST_OBJ) $(ZSTD_TEST_OBJ) $(LD_TEST_OBJ) test/unit/test_exr_prop.c | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(V3_DEFS) $(V3_INC) -O1 -g $(SAN) \
	  -ffp-contract=off test/unit/test_exr_prop.c $(V3_TEST_OBJ) $(ZSTD_TEST_OBJ) $(LD_TEST_OBJ) $(THREAD_LIBS) -lm -o build/test_exr_prop
	ASAN_OPTIONS="$${ASAN_OPTIONS:-detect_leaks=1}" ./build/test_exr_prop

# Independent Rocq (Coq) mirror proofs under rocq/. Skipped if no toolchain.
rocq-check:
	@if command -v rocq >/dev/null 2>&1; then \
	  cd rocq && for f in Mip.v TileGeom.v ImageBudget.v; do rocq compile $$f || exit 1; done; \
	elif command -v coqc >/dev/null 2>&1; then \
	  cd rocq && for f in Mip.v TileGeom.v ImageBudget.v; do coqc $$f || exit 1; done; \
	else echo "rocq-check: SKIP (no rocq/coqc toolchain)"; exit 0; fi
	@echo "rocq-check: OK"

# C vectors vs the Rocq Mip model: generate an equality per vector and let
# Rocq check it by conversion. Skipped if no Rocq toolchain is available.
rocq-mip-diff: lib rocq-check
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) $(V3_WARN) $(V3_DEFS) $(V3_INC) test/v3/mip_vectors.c \
	  build/libtinyexr3.a $(THREAD_LIBS) -lm -o build/mip_vectors
	./build/mip_vectors > build/lean-gen/mip_vectors.txt
	@if command -v rocq >/dev/null 2>&1; then \
	  python3 rocq/gen_mip_vectors.py build/lean-gen/mip_vectors.txt > rocq/MipVectorsGen.v && \
	  (cd rocq && rocq compile MipVectorsGen.v); rc=$$?; \
	  rm -f rocq/MipVectorsGen.v rocq/MipVectorsGen.vo rocq/MipVectorsGen.vos \
	    rocq/MipVectorsGen.vok rocq/MipVectorsGen.glob rocq/.MipVectorsGen.aux; \
	  exit $$rc; \
	else echo "rocq-mip-diff: SKIP (no rocq)"; exit 0; fi
	@echo "rocq-mip-diff: OK"

rocq-tile-diff: rocq-check
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) $(V3_WARN) -Iinclude -Isrc test/v3/tile_geom_vectors.c \
	  -o build/tile_geom_vectors
	./build/tile_geom_vectors > build/lean-gen/tile_geom_vectors.txt
	@if command -v rocq >/dev/null 2>&1; then \
	  python3 rocq/gen_tile_vectors.py build/lean-gen/tile_geom_vectors.txt > rocq/TileVectorsGen.v && \
	  (cd rocq && rocq compile TileVectorsGen.v); rc=$$?; \
	  rm -f rocq/TileVectorsGen.v rocq/TileVectorsGen.vo rocq/TileVectorsGen.vos \
	    rocq/TileVectorsGen.vok rocq/TileVectorsGen.glob rocq/.TileVectorsGen.aux; \
	  exit $$rc; \
	else echo "rocq-tile-diff: SKIP (no rocq)"; exit 0; fi
	@echo "rocq-tile-diff: OK"

# Result-code contract: malformed input vs unsupported feature, and empty
# outputs on failure.
test-errcode: $(V3_TEST_OBJ) $(ZSTD_TEST_OBJ) $(LD_TEST_OBJ) test/unit/test_exr_errcodes.c | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(V3_DEFS) $(V3_INC) -O1 -g $(SAN) \
	  -ffp-contract=off test/unit/test_exr_errcodes.c $(V3_TEST_OBJ) $(ZSTD_TEST_OBJ) $(LD_TEST_OBJ) $(THREAD_LIBS) -lm -o build/test_exr_errcodes
	ASAN_OPTIONS="$${ASAN_OPTIONS:-detect_leaks=1}" ./build/test_exr_errcodes

# EB1 error-bounded float codec: standalone codec tests + EXR end-to-end.
test-eb1: $(V3_TEST_OBJ) $(ZSTD_TEST_OBJ) $(LD_TEST_OBJ) | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(SAN) -ffp-contract=off -Iinclude -Isrc \
	  test/unit/test_exr_eb1.c src/exr_eb1.c -lm -o build/test_exr_eb1
	ASAN_OPTIONS="$${ASAN_OPTIONS:-detect_leaks=1}" ./build/test_exr_eb1
	$(CC) $(V3_CSTD) -Wall -Wextra $(V3_DEFS) $(V3_INC) $(SAN) -ffp-contract=off \
	  test/unit/test_exr_eb1_exr.c $(V3_TEST_OBJ) $(ZSTD_TEST_OBJ) $(LD_TEST_OBJ) \
	  $(THREAD_LIBS) -lm -o build/test_exr_eb1_exr
	ASAN_OPTIONS="$${ASAN_OPTIONS:-detect_leaks=1}" ./build/test_exr_eb1_exr

rocq-budget-diff: rocq-check
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) $(V3_WARN) $(V3_DEFS) $(V3_INC) test/v3/image_budget_vectors.c \
	  build/libtinyexr3.a $(THREAD_LIBS) -lm -o build/image_budget_vectors
	./build/image_budget_vectors > build/lean-gen/image_budget_vectors.txt
	@if command -v rocq >/dev/null 2>&1; then \
	  python3 rocq/gen_image_budget_vectors.py build/lean-gen/image_budget_vectors.txt > rocq/BudgetVectorsGen.v && \
	  (cd rocq && rocq compile BudgetVectorsGen.v); rc=$$?; \
	  rm -f rocq/BudgetVectorsGen.v rocq/BudgetVectorsGen.vo rocq/BudgetVectorsGen.vos \
	    rocq/BudgetVectorsGen.vok rocq/BudgetVectorsGen.glob rocq/.BudgetVectorsGen.aux; \
	  exit $$rc; \
	else echo "rocq-budget-diff: SKIP (no rocq)"; exit 0; fi
	@echo "rocq-budget-diff: OK"

# ---- tools/texcomp: pure-C11 BC/ETC/ASTC texture compression --------------
# One translation unit per codec, plus texcomp.c for the shared core
# (backend dispatch, options, sizes, DDS/KTX/ASTC containers).
TEXCOMP_INC = -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common -Ideps/math \
              -Itools/texcomp/src/safe_c_types -isystem deps/zstd
TEXCOMP_SRC = tools/texcomp/src/texcomp.c \
  tools/texcomp/src/texcomp_platform.c \
  tools/texcomp/src/texcomp_neon_platform.c \
  tools/texcomp/src/texcomp_bc1.c tools/texcomp/src/texcomp_bc3.c \
  tools/texcomp/src/texcomp_bc5.c tools/texcomp/src/texcomp_bc6h.c \
  tools/texcomp/src/texcomp_bc7.c tools/texcomp/src/texcomp_etc2.c \
  tools/texcomp/src/texcomp_eac.c tools/texcomp/src/texcomp_astc.c \
  tools/texcomp/src/texcomp_astc_hdr.c tools/texcomp/src/texcomp_uni.c \
  tools/texcomp/src/texcomp_astc_decode.c \
  tools/texcomp/src/texcomp_etc2_decode.c \
  tools/texcomp/src/texcomp_bc6h_decode.c \
  tools/texcomp/src/texcomp_math.c
TEXCOMP_HDRS = tools/texcomp/include/texcomp.h tools/texcomp/src/texcomp_internal.h \
               tools/texcomp/src/texcomp_spans.h tools/texcomp/src/texcomp_contracts.h \
               src/safec.h
TEXCOMP_OBJ = $(patsubst tools/texcomp/src/%.c,build/texcomp/%.o,$(TEXCOMP_SRC))
TEXCOMP_TEST_OBJ = $(patsubst tools/texcomp/src/%.c,build/texcomp/test-%.o,$(TEXCOMP_SRC))
TEXCOMP_SAFEC_SRC = $(filter $(SAFE_C_FILES_TEXCOMP),$(TEXCOMP_SRC))
TEXCOMP_SAFEC_OBJ = $(patsubst tools/texcomp/src/%.c,build/texcomp/safec/%.o,$(TEXCOMP_SAFEC_SRC))
TEXCOMP_PLAIN_OBJ = $(filter-out $(patsubst tools/texcomp/src/%.c,build/texcomp/%.o,$(TEXCOMP_SAFEC_SRC)),$(TEXCOMP_OBJ))
TEXCOMP_OPT ?= -O3
TEXCOMP_WASM_OPT ?= -O3
TEXCOMP_WASM_CACHE ?= /tmp/tinyexr-emcc-cache
TEXCOMP_WASM_EMCC = EM_CACHE=$(TEXCOMP_WASM_CACHE) $(EMCC)
TEXCOMP_WASM_COMMON = $(V3_CSTD) -Wall -Wextra $(TEXCOMP_INC) $(TEXCOMP_WASM_OPT) -DTC_NO_THREADS=1
TEXCOMP_WASM_CLI_WARN = -Wno-unused-function -Wno-macro-redefined
TEXCOMP_WASM_SIMD = -msimd128
TEXCOMP_WASM_EXR_SRC = $(V3_CORE_SRC) src/exr_stdio.c $(ZSTD_SRC)
TEXCOMP_WASM_EXPORTS = ['_tc_result_string','_tc_backend_name','_tc_backend_available_mask','_tc_backend_force_mask','_tc_bc7_options_init','_tc_bc1_options_init','_tc_bc3_options_init','_tc_bc5_options_init','_tc_bc6h_options_init','_tc_etc2_options_init','_tc_astc_options_init','_tc_astc_hdr_options_init','_tc_bc7_compressed_size','_tc_bc1_compressed_size','_tc_bc3_compressed_size','_tc_bc5_compressed_size','_tc_bc6h_compressed_size','_tc_etc2_rgb_compressed_size','_tc_etc2_rgba_compressed_size','_tc_eac_r11_compressed_size','_tc_eac_rg11_compressed_size','_tc_astc_compressed_size','_tc_astc_hdr_compressed_size','_tc_astc_ise_sequence_bitcount','_tc_astc_ise_encode_bits','_tc_bc7_compress_rgba8','_tc_bc7_decompress_rgba8','_tc_bc1_compress_rgba8','_tc_bc3_compress_rgba8','_tc_bc5_compress_rg8','_tc_bc5_compress_rgba8','_tc_bc6h_compress_rgb32f','_tc_etc2_compress_rgba8','_tc_eac_compress_rgba8','_tc_astc_compress_rgba8','_tc_astc_hdr_compress_rgbf','_tc_dds_bc7_size','_tc_dds_bc1_size','_tc_dds_bc3_size','_tc_dds_bc5_size','_tc_dds_bc6h_size','_tc_ktx_etc2_size','_tc_astc_file_size','_tc_dds_write_bc7_memory','_tc_dds_write_bc1_memory','_tc_dds_write_bc3_memory','_tc_dds_write_bc5_memory','_tc_dds_write_bc6h_memory','_tc_ktx_write_etc2_memory','_tc_ktx_write_eac_memory','_tc_astc_write_file_memory','_malloc','_free']
TEXCOMP_WASM_RUNTIME = ['HEAPU8','HEAPF32','HEAP32','HEAPU32','UTF8ToString','stringToUTF8','lengthBytesUTF8','ccall','cwrap']

build/texcomp:
	@mkdir -p build/texcomp

build/texcomp/wasm build/texcomp/wasm-simd $(TEXCOMP_WASM_CACHE):
	@mkdir -p $@

build/texcomp/%.o: tools/texcomp/src/%.c $(TEXCOMP_HDRS) | build/texcomp
	$(CC) $(V3_CSTD) $(V3_WARN) $(TEXCOMP_INC) $(TEXCOMP_OPT) -g -c $< -o $@

build/texcomp/texcomp_math.o: tools/texcomp/src/texcomp_math.c $(TEXCOMP_HDRS) deps/math/exr_math.h deps/math/exr_math_impl.h | build/texcomp
	$(CC) $(V3_CSTD) $(V3_WARN) $(TEXCOMP_INC) $(TEXCOMP_OPT) -g -ffp-contract=off -c $< -o $@

build/texcomp/test-%.o: tools/texcomp/src/%.c $(TEXCOMP_HDRS) | build/texcomp
	$(CC) $(V3_CSTD) -Wall -Wextra $(TEXCOMP_INC) -O1 -g $(SAN) -c $< -o $@

build/texcomp/test-texcomp_math.o: tools/texcomp/src/texcomp_math.c $(TEXCOMP_HDRS) deps/math/exr_math.h deps/math/exr_math_impl.h | build/texcomp
	$(CC) $(V3_CSTD) -Wall -Wextra $(TEXCOMP_INC) -O1 -g $(SAN) -ffp-contract=off -c $< -o $@

build/texcomp/safec: | build/texcomp
	@mkdir -p $@

build/texcomp/safec/texcomp_math.o: TEXCOMP_SAFEC_FP = -ffp-contract=off
build/texcomp/safec/%.o: tools/texcomp/src/%.c $(TEXCOMP_HDRS) FORCE | build/texcomp/safec
	$(SAFECC) $(V3_CSTD) $(V3_WARN) $(TEXCOMP_INC) $(SAFE_CFLAGS) $(TEXCOMP_SAFEC_FP) \
	  $(TEXCOMP_OPT) -g -c $< -o $@

texcomp-safe-c-lib: $(TEXCOMP_PLAIN_OBJ) $(TEXCOMP_SAFEC_OBJ) | build/texcomp
	rm -f build/libtexcomp-safec.a.tmp
	$(AR) rcs build/libtexcomp-safec.a.tmp $^
	mv build/libtexcomp-safec.a.tmp build/libtexcomp-safec.a

texcomp-safe-c-test: texcomp-safe-c-lib
	$(CC) $(V3_CSTD) -Wall -Wextra $(TEXCOMP_INC) -O2 -g -pthread \
	  tools/texcomp/test/test_texcomp.c build/libtexcomp-safec.a -lm -o build/test_texcomp_safec
	./build/test_texcomp_safec

build/texcomp/stb_image_impl.o: examples/common/stb_image_impl.c examples/common/stb_image.h | build/texcomp
	$(CC) $(V3_CSTD) -Wall -Wextra $(TEXCOMP_INC) -O2 -g -c $< -o $@

texcomp: lib $(TEXCOMP_OBJ) build/texcomp/stb_image_impl.o tools/texcomp/src/texcomp_cli.c | build/texcomp
	$(AR) rcs build/libtexcomp.a $(TEXCOMP_OBJ)
	$(CC) $(V3_CSTD) -Wall -Wextra $(TEXCOMP_INC) $(V3_DEFS) $(V3_INC) -O2 -g \
	  tools/texcomp/src/texcomp_cli.c build/texcomp/stb_image_impl.o \
	  build/libtexcomp.a build/libtinyexr3.a \
	  -pthread -lm -o build/texcomp/texcomp

TEXCOMP_WASM_OBJ = $(patsubst tools/texcomp/src/%.c,build/texcomp/wasm/%.o,$(TEXCOMP_SRC))
TEXCOMP_WASM_SIMD_OBJ = $(patsubst tools/texcomp/src/%.c,build/texcomp/wasm-simd/%.o,$(TEXCOMP_SRC))

build/texcomp/wasm/%.o: tools/texcomp/src/%.c $(TEXCOMP_HDRS) | build/texcomp/wasm $(TEXCOMP_WASM_CACHE)
	$(TEXCOMP_WASM_EMCC) $(TEXCOMP_WASM_COMMON) -c $< -o $@

build/texcomp/wasm-simd/%.o: tools/texcomp/src/%.c $(TEXCOMP_HDRS) | build/texcomp/wasm-simd $(TEXCOMP_WASM_CACHE)
	$(TEXCOMP_WASM_EMCC) $(TEXCOMP_WASM_COMMON) $(TEXCOMP_WASM_SIMD) -c $< -o $@

build/texcomp/wasm/libtexcomp.a: $(TEXCOMP_WASM_OBJ)
	$(EMAR) rcs $@ $^

build/texcomp/wasm-simd/libtexcomp.a: $(TEXCOMP_WASM_SIMD_OBJ)
	$(EMAR) rcs $@ $^

build/texcomp/wasm/texcomp.mjs: $(TEXCOMP_WASM_OBJ) | $(TEXCOMP_WASM_CACHE)
	$(TEXCOMP_WASM_EMCC) $(TEXCOMP_WASM_OPT) $(TEXCOMP_WASM_OBJ) \
	  -s FILESYSTEM=0 -s ALLOW_MEMORY_GROWTH=1 -s MODULARIZE=1 \
	  -s EXPORT_ES6=1 -s ENVIRONMENT=web,node \
	  -s "EXPORTED_FUNCTIONS=$(TEXCOMP_WASM_EXPORTS)" \
	  -s "EXPORTED_RUNTIME_METHODS=$(TEXCOMP_WASM_RUNTIME)" \
	  -o $@

build/texcomp/wasm-simd/texcomp.mjs: $(TEXCOMP_WASM_SIMD_OBJ) | $(TEXCOMP_WASM_CACHE)
	$(TEXCOMP_WASM_EMCC) $(TEXCOMP_WASM_OPT) $(TEXCOMP_WASM_SIMD) $(TEXCOMP_WASM_SIMD_OBJ) \
	  -s FILESYSTEM=0 -s ALLOW_MEMORY_GROWTH=1 -s MODULARIZE=1 \
	  -s EXPORT_ES6=1 -s ENVIRONMENT=web,node \
	  -s "EXPORTED_FUNCTIONS=$(TEXCOMP_WASM_EXPORTS)" \
	  -s "EXPORTED_RUNTIME_METHODS=$(TEXCOMP_WASM_RUNTIME)" \
	  -o $@

build/texcomp/wasm/texcomp_cli.js: tools/texcomp/src/texcomp_cli.c $(TEXCOMP_SRC) $(TEXCOMP_HDRS) $(TEXCOMP_WASM_EXR_SRC) | build/texcomp/wasm $(TEXCOMP_WASM_CACHE)
	$(TEXCOMP_WASM_EMCC) $(TEXCOMP_WASM_COMMON) $(TEXCOMP_WASM_CLI_WARN) $(V3_INC) \
	  tools/texcomp/src/texcomp_cli.c examples/common/stb_image_impl.c \
	  $(TEXCOMP_SRC) $(TEXCOMP_WASM_EXR_SRC) \
	  -s FORCE_FILESYSTEM=1 -s NODERAWFS=1 -s ALLOW_MEMORY_GROWTH=1 \
	  -s EXIT_RUNTIME=1 -s ENVIRONMENT=node \
	  -o $@

build/texcomp/wasm-simd/texcomp_cli.js: tools/texcomp/src/texcomp_cli.c $(TEXCOMP_SRC) $(TEXCOMP_HDRS) $(TEXCOMP_WASM_EXR_SRC) | build/texcomp/wasm-simd $(TEXCOMP_WASM_CACHE)
	$(TEXCOMP_WASM_EMCC) $(TEXCOMP_WASM_COMMON) $(TEXCOMP_WASM_CLI_WARN) $(TEXCOMP_WASM_SIMD) $(V3_INC) \
	  tools/texcomp/src/texcomp_cli.c examples/common/stb_image_impl.c \
	  $(TEXCOMP_SRC) $(TEXCOMP_WASM_EXR_SRC) \
	  -s FORCE_FILESYSTEM=1 -s NODERAWFS=1 -s ALLOW_MEMORY_GROWTH=1 \
	  -s EXIT_RUNTIME=1 -s ENVIRONMENT=node \
	  -o $@

texcomp-wasm: build/texcomp/wasm/libtexcomp.a build/texcomp/wasm/texcomp.mjs build/texcomp/wasm/texcomp_cli.js
	@echo "built build/texcomp/wasm/libtexcomp.a, texcomp.mjs/.wasm, texcomp_cli.js/.wasm"

texcomp-wasm-simd: build/texcomp/wasm-simd/libtexcomp.a build/texcomp/wasm-simd/texcomp.mjs build/texcomp/wasm-simd/texcomp_cli.js
	@echo "built build/texcomp/wasm-simd/libtexcomp.a, texcomp.mjs/.wasm, texcomp_cli.js/.wasm"

# Browser demo: web/texcomp (tir + texcomp + texpipe + envmap + EXR decode).
# Needs emcc on PATH. Artifacts land next to index.html so the page can be
# served straight from a checkout.
.PHONY: texcomp-web
texcomp-web:
	cd web/texcomp && EMCC=$(EMCC) ./build.sh

wasm-texcomp: texcomp-wasm

wasm-texcomp-simd: texcomp-wasm-simd

texcomp-c11-gate: | build/texcomp
	for f in $(TEXCOMP_SRC); do \
	  $(CC) $(V3_CSTD) $(V3_WARN) $(TEXCOMP_INC) -O1 -fsyntax-only $$f || exit 1; \
	done
	$(CC) $(V3_CSTD) $(V3_WARN) $(TEXCOMP_INC) $(V3_INC) -O1 -fsyntax-only tools/texcomp/src/texcomp_cli.c
	@echo "texcomp pure-C11 gate: OK"

texcomp-test: $(TEXCOMP_TEST_OBJ) tools/texcomp/test/test_texcomp.c | build/texcomp
	$(CC) $(V3_CSTD) -Wall -Wextra $(TEXCOMP_INC) -O1 -g $(SAN) -pthread \
	  tools/texcomp/test/test_texcomp.c $(TEXCOMP_TEST_OBJ) -lm -o build/test_texcomp
	./build/test_texcomp

texcomp-uni-gate: $(TEXCOMP_OBJ) tools/texcomp/test/uni_gate.c | build/texcomp
	$(CC) $(V3_CSTD) -Wall -Wextra $(TEXCOMP_INC) -O2 -g \
	  tools/texcomp/test/uni_gate.c $(TEXCOMP_OBJ) -lm -o build/texcomp/uni_gate
	./build/texcomp/uni_gate

# BC6H conformance + quality gate: encode HDR, decode every block with an
# independent reference decoder (bcdec port) and check PSNR vs source.
texcomp-bc6h-gate: $(TEXCOMP_OBJ) tools/texcomp/test/bc6h_gate.c | build/texcomp
	$(CC) $(V3_CSTD) -Wall -Wextra $(TEXCOMP_INC) -Itools/texcomp/test -O2 -g \
	  tools/texcomp/test/bc6h_gate.c $(TEXCOMP_OBJ) -lm -o build/texcomp/bc6h_gate
	./build/texcomp/bc6h_gate

# BC6H/BC7 pipeline quality gate: loads real EXR images, encodes/decodes,
# checks PSNR + SSIM. Argument: path to openexr-images directory.
texcomp-pipeline-gate: $(TEXCOMP_OBJ) tools/texcomp/test/bc6h_pipeline_gate.c \
                        tools/texcomp/test/tc_ssim.h \
                        tools/texcomp/test/tc_ssim_gauss11.inc | build/texcomp
	$(CC) $(V3_CSTD) -Wall -Wextra $(TEXCOMP_INC) -Itools/texcomp/test -O2 -g \
	  tools/texcomp/test/bc6h_pipeline_gate.c $(TEXCOMP_OBJ) build/libtinyexr3.a \
	  -lm -o build/texcomp/bc6h_pipeline_gate
	./build/texcomp/bc6h_pipeline_gate $(OPENEXR_IMAGES_DIR)

texcomp-bench: $(TEXCOMP_OBJ) tools/texcomp/bench/texcomp_bench.c | build/texcomp
	$(CC) $(V3_CSTD) -Wall -Wextra $(TEXCOMP_INC) -O3 \
	  tools/texcomp/bench/texcomp_bench.c $(TEXCOMP_OBJ) -lm -o build/texcomp_bench
	./build/texcomp_bench

texcomp-astc-psnr: $(TEXCOMP_OBJ) tools/texcomp/bench/texcomp_psnr.c tools/texcomp/test/astc_ref_decode.h | build/texcomp
	$(CC) $(V3_CSTD) -Wall -Wextra $(TEXCOMP_INC) -Itools/texcomp/test -O2 \
	  tools/texcomp/bench/texcomp_psnr.c $(TEXCOMP_OBJ) -lm -o build/texcomp_psnr
	./build/texcomp_psnr

# ---- vendored Arm astcenc backend (deps/astcenc, Apache-2.0) ---------------
# Full port of the upstream Arm encoder, selectable at runtime with
# `texcomp-arm --encoder arm`. Portable SSE2 baseline on x86, NEON on
# aarch64; the default `make texcomp` stays pure C11 with no C++ parts.
ASTCENC_LIB_SRC = $(wildcard deps/astcenc/*.cpp)
ASTCENC_LIB_OBJ = $(patsubst deps/astcenc/%.cpp,build/astcenc/%.o,$(ASTCENC_LIB_SRC))
ASTCENC_HOST_ARCH ?= $(shell uname -m)
ifneq ($(filter aarch64 arm64,$(ASTCENC_HOST_ARCH)),)
  ASTCENC_DEFS = -DASTCENC_SSE=0 -DASTCENC_AVX=0 -DASTCENC_NEON=1 -DASTCENC_SVE=0 -DASTCENC_POPCNT=0 -DASTCENC_F16C=0
else
  ASTCENC_DEFS = -DASTCENC_SSE=20 -DASTCENC_AVX=0 -DASTCENC_NEON=0 -DASTCENC_SVE=0 -DASTCENC_POPCNT=0 -DASTCENC_F16C=0
endif

build/astcenc/%.o: deps/astcenc/%.cpp
	@mkdir -p build/astcenc
	$(CXX) -std=c++14 -O3 -g -w $(ASTCENC_DEFS) -Ideps/astcenc -c $< -o $@

texcomp-arm: lib $(TEXCOMP_OBJ) $(ASTCENC_LIB_OBJ) tools/texcomp/src/texcomp_cli.c | build/texcomp
	$(AR) rcs build/libtexcomp_astcenc.a $(ASTCENC_LIB_OBJ)
	$(CC) $(V3_CSTD) -Wall -Wextra $(TEXCOMP_INC) $(V3_DEFS) $(V3_INC) -O2 -g \
	  -DTEXCOMP_HAVE_ASTCENC -Ideps/astcenc \
	  -c tools/texcomp/src/texcomp_cli.c -o build/texcomp/texcomp_cli_arm.o
	$(CC) $(V3_CSTD) -Wall -Wextra $(TEXCOMP_INC) -O2 -g \
	  -c examples/common/stb_image_impl.c -o build/texcomp/stb_image_impl_arm.o
	$(CXX) build/texcomp/texcomp_cli_arm.o build/texcomp/stb_image_impl_arm.o \
	  $(TEXCOMP_OBJ) build/libtexcomp_astcenc.a build/libtinyexr3.a \
	  -pthread -lm -o build/texcomp/texcomp-arm

ASTCENC ?= /tmp/astc-encoder/build/Source/astcenc-native

texcomp-astc-arm-smoke: texcomp
	@test -x "$(ASTCENC)" || { echo "set ASTCENC=/path/to/astcenc-native"; exit 77; }
	./build/texcomp/texcomp -i issue40.exr -o build/texcomp/arm_smoke_6x6.astc --format astc --astc-block 6x6 --quality normal
	"$(ASTCENC)" -dl build/texcomp/arm_smoke_6x6.astc build/texcomp/arm_smoke_6x6.png -silent

# Self-contained CI gate for the vendored astcenc backend: builds the C++
# encoder, encodes one image with both the pure-C `tc` path and astcenc, and
# cross-checks their PSNR using astcenc's own decoder. No external binaries or
# image assets, so it runs anywhere the backend compiles.
texcomp-astc-arm-gate: $(TEXCOMP_OBJ) $(ASTCENC_LIB_OBJ) tools/texcomp/test/astc_arm_xcheck.c | build/texcomp
	$(AR) rcs build/libtexcomp_astcenc.a $(ASTCENC_LIB_OBJ)
	$(CC) $(V3_CSTD) -Wall -Wextra $(TEXCOMP_INC) -Itools/texcomp/test \
	  -DTEXCOMP_HAVE_ASTCENC -Ideps/astcenc -O2 -g -c \
	  tools/texcomp/test/astc_arm_xcheck.c -o build/texcomp/astc_arm_xcheck.o
	$(CXX) build/texcomp/astc_arm_xcheck.o $(TEXCOMP_OBJ) \
	  build/libtexcomp_astcenc.a -lm -o build/texcomp/astc_arm_xcheck
	./build/texcomp/astc_arm_xcheck

# Self-contained CI gate for the ASTC HDR encoder: encodes deterministic HDR
# images with the pure-C tc encoder and verifies them with astcenc's conformant
# HDR decoder (const-colour round-trip + gradient PSNR floor).
# Basis Universal transcoder validation gate. Vendored from
# https://github.com/BinomialLLC/basis_universal (transcoder/basisu_transcoder.cpp)
# into deps/basisu/. C++ build like astcenc; skip if files not present.
BASISU_DIR ?= deps/basisu
BASISU_HDR = $(BASISU_DIR)/basisu_transcoder.h
BASISU_SRC = $(BASISU_DIR)/basisu_transcoder.cpp

BASISU_DEFS = -DBASISD_SUPPORT_KTX2=1 -DBASISD_SUPPORT_KTX2_ZSTD=0

texcomp-basis-gate: tools/texcomp/test/basis_validate.c | build/texcomp
	@test -f "$(BASISU_SRC)" || { echo "basis-validate: vendored transcoder not found (cp from https://github.com/BinomialLLC/basis_universal)"; exit 77; }
	$(CXX) -std=c++17 -Wall -Wextra -fno-strict-aliasing $(BASISU_DEFS) -I$(BASISU_DIR) -O2 -g -c \
	  tools/texcomp/test/basis_validate.c -o build/texcomp/basis_validate.o
	$(CXX) -std=c++17 $(BASISU_DEFS) -I$(BASISU_DIR) -O2 -g -c \
	  $(BASISU_SRC) -o build/texcomp/basisu_transcoder.o
	$(CXX) build/texcomp/basis_validate.o build/texcomp/basisu_transcoder.o -lm -o build/texcomp/basis_validate
	./build/texcomp/basis_validate
	@echo "basis-validate: OK"

texcomp-astc-hdr-gate: $(TEXCOMP_OBJ) $(ASTCENC_LIB_OBJ) tools/texcomp/test/astc_hdr_xcheck.c | build/texcomp
	$(AR) rcs build/libtexcomp_astcenc.a $(ASTCENC_LIB_OBJ)
	$(CC) $(V3_CSTD) -Wall -Wextra $(TEXCOMP_INC) -Itools/texcomp/test \
	  -DTEXCOMP_HAVE_ASTCENC -Ideps/astcenc -O2 -g -c \
	  tools/texcomp/test/astc_hdr_xcheck.c -o build/texcomp/astc_hdr_xcheck.o
	$(CXX) build/texcomp/astc_hdr_xcheck.o $(TEXCOMP_OBJ) \
	  build/libtexcomp_astcenc.a -lm -o build/texcomp/astc_hdr_xcheck
	./build/texcomp/astc_hdr_xcheck

# xbc7: BC7 windowed RDO + zstd container. C gate checks the RDO improves
# zstd compressibility (and rdo=0 is a no-op); the CLI step checks the
# encode->transcode round-trip is bit-exact standard BC7.
texcomp-xbc7-gate: lib $(TEXCOMP_OBJ) texcomp tools/texcomp/test/xbc7_gate.c tools/texcomp/test/bc7_ref_decode.h | build/texcomp
	$(AR) rcs build/libtexcomp.a $(TEXCOMP_OBJ)
	$(CC) $(V3_CSTD) -Wall -Wextra $(TEXCOMP_INC) -Itools/texcomp/test -Ideps/zstd -O2 -g \
	  tools/texcomp/test/xbc7_gate.c build/libtexcomp.a build/libtinyexr3.a \
	  -pthread -lm -o build/texcomp/xbc7_gate
	./build/texcomp/xbc7_gate
	@echo "--- xbc7 CLI encode -> transcode round-trip ---"
	./build/texcomp/texcomp -i data/asakusa.png -o build/texcomp/rt.xbc7 \
	  --format xbc7 --rdo 16 --raw build/texcomp/rt_enc.bc7
	./build/texcomp/texcomp -i build/texcomp/rt.xbc7 -o build/texcomp/rt.dds \
	  --raw build/texcomp/rt_dec.bc7
	@git diff --no-index --quiet build/texcomp/rt_enc.bc7 build/texcomp/rt_dec.bc7 \
	  && echo "xbc7 CLI round-trip: OK (transcode is bit-exact BC7)" \
	  || { echo "FAIL: xbc7 round-trip differs"; exit 1; }

# ---- tools/texpipe: resize-aware texture compression ----------------------
# Ties tir (resize) + texcomp (block compression) into content-aware mip
# chains serialized to multi-mip DDS / KTX2 containers. Pure C11 library
# (no <stdio.h> in src/); only texpipe_cli.c does file I/O.
TEXPIPE_INC = -Itools/texpipe/include -Itools/resize/include \
  -Itools/texcomp/include -Iinclude -Isrc -Iexamples/common
TEXPIPE_LIB_SRC = tools/texpipe/src/texpipe.c tools/texpipe/src/texpipe_mip.c \
  tools/texpipe/src/texpipe_alpha.c tools/texpipe/src/texpipe_cube.c \
  tools/texpipe/src/texpipe_octa.c tools/texpipe/src/texpipe_disp.c \
  tools/texpipe/src/texpipe_normal.c tools/texpipe/src/texpipe_container.c
TEXPIPE_HDRS = tools/texpipe/include/texpipe.h tools/texpipe/src/texpipe_internal.h
TEXPIPE_OBJ = $(patsubst tools/texpipe/src/%.c,build/texpipe/%.o,$(TEXPIPE_LIB_SRC))

.PHONY: texpipe texpipe-c11-gate texpipe-test texpipe-three-ktx2-test

build/texpipe:
	@mkdir -p build/texpipe

build/texpipe/%.o: tools/texpipe/src/%.c $(TEXPIPE_HDRS) | build/texpipe
	$(CC) $(V3_CSTD) $(V3_WARN) $(TEXPIPE_INC) -O2 -g -c $< -o $@

# Full CLI: base image -> content-aware mip chain -> compressed container.
texpipe: lib resize-lib texcomp $(TEXPIPE_OBJ) tools/texpipe/src/texpipe_cli.c | build/texpipe
	$(AR) rcs build/libtexpipe.a $(TEXPIPE_OBJ)
	$(CC) $(V3_CSTD) -Wall -Wextra $(TEXPIPE_INC) $(V3_DEFS) $(V3_INC) -O2 -g \
	  tools/texpipe/src/texpipe_cli.c build/libtexpipe.a build/libtir.a \
	  build/libtexcomp.a build/libtinyexr3.a -pthread -lm \
	  -o build/texpipe/texpipe
	@echo "built build/texpipe/texpipe"

# Strict pure-C11 gate: syntax-check each lib TU with -Werror and forbid
# <stdio.h> outside the CLI.
texpipe-c11-gate: | build/texpipe
	@for f in $(TEXPIPE_LIB_SRC); do \
	  echo "  c11-gate $$f"; \
	  $(CC) $(V3_CSTD) $(V3_WARN) $(TEXPIPE_INC) -O1 -fsyntax-only $$f || exit 1; \
	done
	@bad=`grep -rl --exclude=texpipe_cli.c '<stdio.h>' tools/texpipe/src/ || true`; \
	  if [ -n "$$bad" ]; then echo "FAIL: <stdio.h> in texpipe src: $$bad"; exit 1; fi
	$(CC) $(V3_CSTD) $(V3_WARN) $(TEXPIPE_INC) $(V3_INC) -O1 -fsyntax-only \
	  tools/texpipe/src/texpipe_cli.c
	@echo "texpipe pure-C11 gate: OK"

# Unit tests: per-mip round-trip PSNR (BC7 shipped decoder) + alpha coverage.
texpipe-test: resize-lib texcomp tools/texpipe/test/test_texpipe.c $(TEXPIPE_HDRS) | build/texpipe
	$(CC) $(V3_CSTD) -Wall -Wextra $(TEXPIPE_INC) -Itools/texcomp/test -O1 -g $(SAN) -pthread \
	  tools/texpipe/test/test_texpipe.c $(TEXPIPE_LIB_SRC) build/libtir.a \
	  build/libtexcomp.a -lm -o build/test_texpipe
	./build/test_texpipe

# Optional browser interoperability gate. This stays outside tools-test because
# it needs Node, Puppeteer, Three.js and Chrome. Install dependencies in the test
# directory, or point THREE_KTX2_NODE_ROOT at an existing web project.
THREE_KTX2_NODE_ROOT ?= tools/texpipe/test/three_ktx2_loader

build/texpipe/three_ktx2_fixture: texpipe \
  tools/texpipe/test/three_ktx2_loader/generate_fixture.c
	$(CC) $(V3_CSTD) $(V3_WARN) $(TEXPIPE_INC) -Ideps/zstd -O2 -g \
	  tools/texpipe/test/three_ktx2_loader/generate_fixture.c \
	  build/libtexpipe.a build/libtir.a build/libtexcomp.a $(ZSTD_OBJ) \
	  -pthread -lm -o $@

texpipe-three-ktx2-test: build/texpipe/three_ktx2_fixture
	./build/texpipe/three_ktx2_fixture build/texpipe/three-ktx2.ktx2
	THREE_KTX2_NODE_ROOT="$(THREE_KTX2_NODE_ROOT)" \
	  $(NODE) tools/texpipe/test/three_ktx2_loader/test.mjs \
	  build/texpipe/three-ktx2.ktx2

# ---- tools/envmap: environment-map projections, SH, spherical gaussians ----
# Pure C11. Links tir + texcomp + texpipe + libtinyexr3 (CLI does HDR EXR I/O).
ENVMAP_INC = -Itools/envmap/include -Itools/resize/include \
  -Itools/texcomp/include -Itools/texpipe/include -Iinclude -Isrc -Iexamples/common
ENVMAP_LIB_SRC = tools/envmap/src/envmap_proj.c tools/envmap/src/envmap_sample.c \
  tools/envmap/src/envmap_sh.c tools/envmap/src/envmap_sg.c \
  tools/envmap/src/envmap_ibl.c
ENVMAP_HDRS = tools/envmap/include/envmap.h
ENVMAP_OBJ = $(patsubst tools/envmap/src/%.c,build/envmap/%.o,$(ENVMAP_LIB_SRC))

.PHONY: envmap envmap-c11-gate envmap-test envmap-pbr-test

build/envmap:
	@mkdir -p build/envmap

build/envmap/%.o: tools/envmap/src/%.c $(ENVMAP_HDRS) | build/envmap
	$(CC) $(V3_CSTD) $(V3_WARN) $(ENVMAP_INC) -O2 -g -c $< -o $@

envmap: lib resize-lib texcomp texpipe $(ENVMAP_OBJ) tools/envmap/src/envmap_cli.c | build/envmap
	$(AR) rcs build/libenvmap.a $(ENVMAP_OBJ)
	$(CC) $(V3_CSTD) -Wall -Wextra $(ENVMAP_INC) $(V3_DEFS) $(V3_INC) -O2 -g \
	  tools/envmap/src/envmap_cli.c build/libenvmap.a build/libtexpipe.a \
	  build/libtir.a build/libtexcomp.a build/libtinyexr3.a -pthread -lm \
	  -o build/envmap/envmap
	@echo "built build/envmap/envmap"

envmap-c11-gate: | build/envmap
	@for f in $(ENVMAP_LIB_SRC); do \
	  echo "  c11-gate $$f"; \
	  $(CC) $(V3_CSTD) $(V3_WARN) $(ENVMAP_INC) -O1 -fsyntax-only $$f || exit 1; \
	done
	@bad=`grep -rl --exclude=envmap_cli.c '<stdio.h>' tools/envmap/src/ || true`; \
	  if [ -n "$$bad" ]; then echo "FAIL: <stdio.h> in envmap src: $$bad"; exit 1; fi
	$(CC) $(V3_CSTD) $(V3_WARN) $(ENVMAP_INC) $(V3_INC) -O1 -fsyntax-only \
	  tools/envmap/src/envmap_cli.c
	@echo "envmap pure-C11 gate: OK"

envmap-test: resize-lib tools/envmap/test/test_envmap.c $(ENVMAP_HDRS) | build/envmap
	$(CC) $(V3_CSTD) -Wall -Wextra $(ENVMAP_INC) -O1 -g $(SAN) -pthread \
	  tools/envmap/test/test_envmap.c $(ENVMAP_LIB_SRC) build/libtir.a -lm \
	  -o build/test_envmap
	./build/test_envmap

# PBR validation harness: shade under IBL with source vs BC7-decoded material.
envmap-pbr-test: resize-lib texcomp tools/envmap/test/test_pbr.c $(ENVMAP_HDRS) | build/envmap
	$(CC) $(V3_CSTD) -Wall -Wextra $(ENVMAP_INC) -O1 -g $(SAN) -pthread \
	  tools/envmap/test/test_pbr.c $(ENVMAP_LIB_SRC) build/libtir.a \
	  build/libtexcomp.a -lm -o build/test_pbr
	./build/test_pbr

# Build + run the unit tests with multithreading enabled (parity + race checks).
test-c-threads:
	$(MAKE) test-c THREADS=1

# Thread sanitizer over the threaded build (no ASan; proves no data races).
# NOTE: requires a ThreadSanitizer that instruments C11 <threads.h>; some
# glibc/TSan combos only intercept pthread_* and crash on thrd_create/mtx_*.
# The threaded build also runs cleanly under ASan+UBSan via `make test-c-threads`.
test-c-tsan: | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(V3_DEFS) -DEXR_USE_THREADS $(V3_INC) -O1 -g \
	  -ffp-contract=off -DEXR_THREADS_PTHREAD -fsanitize=thread test/unit/test_exr_v3.c $(V3_SRC) $(ZSTD_SRC) \
	  $(LD_SRC) -pthread -lm -o build/test_exr_v3_tsan
	./build/test_exr_v3_tsan
	$(CC) $(V3_CSTD) -Wall -Wextra $(V3_DEFS) -DEXR_USE_THREADS $(V3_INC) -O1 -g \
	  -ffp-contract=off -DEXR_THREADS_PTHREAD -fsanitize=thread -DEXR_TEST_VIEWER test/unit/test_exr_streaming.c web/viewer/exr_viewer_wasm.c $(V3_SRC) $(ZSTD_SRC) \
	  $(LD_SRC) -pthread -lm -o build/test_exr_streaming_tsan
	./build/test_exr_streaming_tsan

.PHONY: bench-source bench-source-large
build/bench_source: $(V3_OBJ) $(ZSTD_OBJ) $(LD_OBJ) benchmark/bench_source.c | build
	$(CC) $(V3_CSTD) $(V3_WARN) $(V3_DEFS) $(V3_INC) -O3 \
	  benchmark/bench_source.c $(V3_OBJ) $(ZSTD_OBJ) $(LD_OBJ) $(THREAD_LIBS) -lm -o $@
bench-source: build/bench_source
	./build/bench_source 1024 1024 4 3
bench-source-large: build/bench_source
	./build/bench_source 2048 2048 4 3
	./build/bench_source 1024 1024 32 3

# Repeated whole-image load: per-load time and minor page faults, so
# allocation-lifetime/paging regressions in the source path stay visible.
# Point EXR_RELOAD_FIXTURE at a small photographic EXR (PIZ recommended).
EXR_RELOAD_FIXTURE ?=
.PHONY: bench-reload bench-reload-ab
build/bench_reload: $(V3_OBJ) $(ZSTD_OBJ) $(LD_OBJ) benchmark/bench_reload.c | build
	$(CC) $(V3_CSTD) $(V3_WARN) $(V3_DEFS) $(V3_INC) -O2 \
	  benchmark/bench_reload.c $(V3_OBJ) $(ZSTD_OBJ) $(LD_OBJ) $(THREAD_LIBS) -lm -o $@
bench-reload: build/bench_reload
	@test -n "$(EXR_RELOAD_FIXTURE)" || { \
	  echo "bench-reload: set EXR_RELOAD_FIXTURE=/path/to/file.exr" >&2; exit 2; }
	./build/bench_reload "$(EXR_RELOAD_FIXTURE)" 300 6 1
bench-reload-ab:
	@test -n "$(EXR_RELOAD_FIXTURE)" || { \
	  echo "bench-reload-ab: set EXR_RELOAD_FIXTURE=/path/to/file.exr" >&2; exit 2; }
	sh benchmark/bench_reload_ab.sh "$(EXR_RELOAD_FIXTURE)" 300 9 ef203db

bench: $(V3_OBJ) $(ZSTD_OBJ) $(LD_OBJ) benchmark/bench.c | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(V3_DEFS) $(V3_INC) -O3 \
	  benchmark/bench.c $(V3_OBJ) $(ZSTD_OBJ) $(LD_OBJ) $(THREAD_LIBS) -lm -o build/bench
	./build/bench

# Performance regression gate (see benchmark/perf_baseline.txt). Intended as a
# nightly / release gate; prints throughput per codec and fails below a floor.
#   make perf-gate                  # build + compare against the baseline
#   make perf-gate PRINT=1          # just print numbers, no check
PERF_BASELINE ?= benchmark/perf_baseline.txt
perf-gate: $(V3_OBJ) $(ZSTD_OBJ) $(LD_OBJ) benchmark/perf_gate.c | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(V3_DEFS) $(V3_INC) -O3 \
	  benchmark/perf_gate.c $(V3_OBJ) $(ZSTD_OBJ) $(LD_OBJ) $(THREAD_LIBS) -lm -o build/perf_gate
	$(if $(PRINT),./build/perf_gate --print,./build/perf_gate $(PERF_BASELINE))

# ---- HTJ2K GPU vs CPU throughput (CUDA backend) ---------------------------
# Builds a CUDA lib and times whole-image HTJ2K decode/encode CPU vs GPU.
# Exit 77 = skipped (no CUDA device). Override the image with EXR_BENCH_IMG=...
EXR_BENCH_IMG ?= data/asakusa.exr
bench-gpu-jph:
	$(MAKE) clean
	$(MAKE) CUDA=1 lib
	$(CC) $(V3_CSTD) -Wall -Wextra -DEXR_USE_CUDA -Iinclude -Isrc -Ideps/zstd \
	  -Ithird_party/cuew -O3 benchmark/bench_gpu_jph.c build/libtinyexr3.a \
	  -ldl -lm -o build/bench_gpu_jph
	./build/bench_gpu_jph "$(EXR_BENCH_IMG)"; rc=$$?; \
	  if [ $$rc -eq 77 ]; then echo "bench-gpu-jph: SKIPPED (no CUDA device)"; exit 0; \
	  else exit $$rc; fi

# ---- tinyexr-vs-OpenEXR comparison (needs a built OpenEXR) -----------------
# Override OPENEXR_ROOT / OPENEXR_BUILD if your tree lives elsewhere. Extra
# files: make bench-compare ARGS="img1.exr img2.exr"
OPENEXR_ROOT  ?= $(HOME)/work/openexr
OPENEXR_BUILD ?= $(OPENEXR_ROOT)/_build
OPENEXR_INC    = -I$(OPENEXR_ROOT)/src/lib/OpenEXR -I$(OPENEXR_ROOT)/src/lib/OpenEXRCore \
                 -I$(OPENEXR_ROOT)/src/lib/Iex -I$(OPENEXR_ROOT)/src/lib/IlmThread \
                 -I$(OPENEXR_BUILD)/cmake \
                 -I$(OPENEXR_BUILD)/OpenEXR_ImathIncludeCompat \
                 -I$(OPENEXR_BUILD)/_deps/imath-src/src \
                 -I$(OPENEXR_BUILD)/_deps/imath-src/src/Imath \
                 -I$(OPENEXR_BUILD)/_deps/imath-build/config \
                 $(shell pkg-config --cflags Imath 2>/dev/null)
OPENEXR_LIBDIR = $(OPENEXR_BUILD)/src/lib
OPENEXR_IMATH_LIBDIR = $(OPENEXR_BUILD)/_deps/imath-build/src/Imath
# Set OPENEXR_IMATH_LIB=-lImath-3_1 (or similar) for a system Imath.
OPENEXR_IMATH_LIB ?= -lImath-3_2
OPENEXR_LIBS   = -L$(OPENEXR_LIBDIR)/OpenEXR -L$(OPENEXR_LIBDIR)/OpenEXRCore \
                 -L$(OPENEXR_LIBDIR)/Iex -L$(OPENEXR_LIBDIR)/IlmThread \
                 -L$(OPENEXR_IMATH_LIBDIR) \
                 -lOpenEXR-4_0 -lOpenEXRCore-4_0 -lIex-4_0 -lIlmThread-4_0 \
                 $(OPENEXR_IMATH_LIB) -pthread
OPENEXR_LDPATH = $(OPENEXR_LIBDIR)/OpenEXR:$(OPENEXR_LIBDIR)/OpenEXRCore:$(OPENEXR_LIBDIR)/Iex:$(OPENEXR_LIBDIR)/IlmThread
OPENEXR_LDPATH := $(OPENEXR_LDPATH):$(OPENEXR_IMATH_LIBDIR)
OPENEXR_RUNPATH = LD_LIBRARY_PATH=$(OPENEXR_LDPATH)
ifeq ($(shell uname -s),Darwin)
  OPENEXR_RUNPATH = DYLD_LIBRARY_PATH=$(OPENEXR_LDPATH)
endif

# The tinyexr side (bench_tx.c) is compiled as C because exr.h and OpenEXR's
# C core declare the same global enum names and cannot share a translation unit.
build/bench_tx.o: benchmark/bench_tx.c benchmark/bench_tx.h include/exr.h | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(V3_INC) -O3 -c benchmark/bench_tx.c -o $@

build/bench_compare: $(V3_OBJ) $(ZSTD_OBJ) $(LD_OBJ) build/bench_tx.o benchmark/bench_compare.cpp | build
	@test -d $(OPENEXR_LIBDIR)/OpenEXR || { \
	  echo "OpenEXR build not found at $(OPENEXR_BUILD)"; \
	  echo "build OpenEXR first, or set OPENEXR_ROOT=/path/to/openexr"; exit 1; }
	$(CXX) -std=c++14 -Wall -Ibenchmark $(OPENEXR_INC) -O3 \
	  benchmark/bench_compare.cpp build/bench_tx.o $(V3_OBJ) $(ZSTD_OBJ) $(LD_OBJ) \
	  $(OPENEXR_LIBS) $(THREAD_LIBS) -lm -o build/bench_compare

bench-compare: build/bench_compare
	$(OPENEXR_RUNPATH) ./build/bench_compare $(ARGS)

# HTJ2K-only comparison; set ARGS and optionally pin the process externally.

bench-htj2k: build/bench_compare
	EXR_BENCH_HTJ2K_ONLY=1 $(OPENEXR_RUNPATH) ./build/bench_compare $(ARGS)

# Coverage-guided fuzzer (clang+libFuzzer over the whole library).
#   ./build/fuzz_v3 -max_total_time=60 test/unit/regression
fuzz: test/fuzzer/fuzz_v3.c | build
	clang $(V3_CSTD) $(V3_INC) -O1 -g -w -fsanitize=fuzzer,address,undefined \
	  test/fuzzer/fuzz_v3.c $(V3_SRC) $(ZSTD_SRC) -lm -o build/fuzz_v3
	@echo "built build/fuzz_v3 - e.g. ./build/fuzz_v3 -dict=test/fuzzer/exr.dict -max_total_time=60 build/fuzz-corpus-v3 test/unit/regression"

# JPEG XL chunk decoder. Seeds: width-1, height-1, then a .jxl stream.
.PHONY: fuzz-jxl
fuzz-jxl: test/fuzzer/fuzz_jxl.c | build
	clang $(V3_CSTD) -DEXR_ENABLE_JXL_DECODE $(V3_INC) -Ideps/nanojpxl -O1 -g -w \
	  -fsanitize=fuzzer,address,undefined test/fuzzer/fuzz_jxl.c $(V3_SRC) \
	  $(ZSTD_SRC) deps/libdeflate/lib/adler32.c deps/libdeflate/lib/deflate_compress.c \
	  deps/libdeflate/lib/deflate_decompress.c deps/libdeflate/lib/zlib_compress.c \
	  deps/libdeflate/lib/zlib_decompress.c deps/libdeflate/lib/utils.c \
	  deps/libdeflate/lib/x86/cpu_features.c deps/libdeflate/lib/arm/cpu_features.c \
	  $(NANOJPXL_SRC) -lm -o build/fuzz_jxl

# Same fuzzer with the thread pool enabled (4 workers) so the parallel
# scanline/tile/source-batch decode paths are fuzzed too.
fuzz-threads: test/fuzzer/fuzz_v3.c | build
	clang $(V3_CSTD) -DEXR_USE_THREADS $(V3_INC) -O1 -g -w \
	  -fsanitize=fuzzer,address,undefined \
	  test/fuzzer/fuzz_v3.c $(V3_SRC) $(ZSTD_SRC) -pthread -lm -o build/fuzz_v3_threads
	@echo "built build/fuzz_v3_threads - run like build/fuzz_v3"

# Same fuzzer but with libdeflate as the default zlib backend, so the shipped
# DEFLATE=auto decode path (ZIP/ZIPS/PXR24 -> libdeflate) is fuzzed too.
fuzz-libdeflate: test/fuzzer/fuzz_v3.c | build
	clang $(V3_CSTD) -DEXR_USE_LIBDEFLATE -DEXR_ZLIB_DEFAULT_LIBDEFLATE=1 \
	  $(V3_INC) -Ideps/libdeflate -O1 -g -w -fsanitize=fuzzer,address,undefined \
	  test/fuzzer/fuzz_v3.c $(V3_SRC) $(ZSTD_SRC) \
	  deps/libdeflate/lib/adler32.c deps/libdeflate/lib/deflate_compress.c \
	  deps/libdeflate/lib/deflate_decompress.c deps/libdeflate/lib/zlib_compress.c \
	  deps/libdeflate/lib/zlib_decompress.c deps/libdeflate/lib/utils.c \
	  deps/libdeflate/lib/x86/cpu_features.c deps/libdeflate/lib/arm/cpu_features.c \
	  -lm -o build/fuzz_v3_libdeflate
	@echo "built build/fuzz_v3_libdeflate (libdeflate default backend)"

# HTJ2K (JPH) encode+decode+round-trip fuzzer.
#   ./build/fuzz_jph -max_total_time=600 test/fuzzer/corpus_jph
# Full-format fuzzer with the optional JPEG XL codec compiled in.
fuzz-v3-jxl: test/fuzzer/fuzz_v3.c | build
	clang $(V3_CSTD) -DEXR_ENABLE_JXL_DECODE -DEXR_ENABLE_JXL_ENCODE \
	  $(V3_INC) -Ideps/nanojpxl -O1 -g -w -fsanitize=fuzzer,address,undefined \
	  test/fuzzer/fuzz_v3.c $(V3_SRC) $(ZSTD_SRC) $(NANOJPXL_SRC) \
	  -lm -o build/fuzz_v3_jxl
	@echo "built build/fuzz_v3_jxl"

fuzz-jph: test/fuzzer/fuzz_jph.c | build
	clang $(V3_CSTD) $(V3_INC) -O1 -g -w -fsanitize=fuzzer,address,undefined \
	  test/fuzzer/fuzz_jph.c $(V3_SRC) $(ZSTD_SRC) -lm -o build/fuzz_jph
	@echo "built build/fuzz_jph"

# Deterministic corpus replay for fuzz_jph (no libFuzzer needed).
fuzz-jph-corpus: test/fuzzer/fuzz_jph.c | build
	clang $(V3_CSTD) -Wall $(V3_INC) -O1 -g $(SAN) -DEXR_JPH_FUZZ_STANDALONE \
	  test/fuzzer/fuzz_jph.c $(V3_SRC) $(ZSTD_SRC) -lm -o build/fuzz_jph_replay

# Regenerate the encoder-produced seeds while preserving the historical corpus.
.PHONY: regen-jph-corpus
regen-jph-corpus: lib
	$(CC) $(V3_CSTD) $(V3_WARN) $(V3_INC) -O2 test/fuzzer/gen_jph_corpus.c \
	  build/libtinyexr3.a $(THREAD_LIBS) -lm -o build/gen_jph_corpus
	@set -e; output=$$(mktemp -d build/jph-corpus.XXXXXX); \
	  trap 'rm -f "$$output"/generated-jph*; rmdir "$$output"' EXIT; \
	  ./build/gen_jph_corpus "$$output"; \
	  cp "$$output"/generated-jph* test/fuzzer/corpus_jph/

# Deterministic corpus replay under ASan+UBSan (no libFuzzer needed; CI gate).
fuzz-corpus: $(V3_TEST_OBJ) $(ZSTD_TEST_OBJ) $(LD_TEST_OBJ) test/fuzzer/fuzz_v3.c | build
	python3 test/fuzzer/gen_bad_corpus.py build/fuzz-corpus-v3
	$(CC) $(V3_CSTD) -Wall -Wextra $(V3_INC) -O1 -g $(SAN) -DEXR_FUZZ_STANDALONE \
	  test/fuzzer/fuzz_v3.c $(V3_TEST_OBJ) $(ZSTD_TEST_OBJ) $(LD_TEST_OBJ) $(THREAD_LIBS) -lm \
	  -o build/fuzz_replay
	@for f in data/asakusa.exr data/deepscanline.exr; do \
	  test -f "$$f" || { echo "FATAL: missing corpus entry $$f"; exit 1; }; \
	done
	./build/fuzz_replay test/unit/regression/* build/fuzz-corpus-v3/* data/asakusa.exr data/deepscanline.exr

# ---- strict Safe C fuzz builds ---------------------------------------------
# The fuzz targets over objects whose Safe C ratchet files are compiled strict
# (safecc), so a bounds or null check that fails at run time traps like a
# sanitizer report. The rest is the system clang; every object gets ASan and
# UBSan, and the system clang links (the Safe C toolchain has no sanitizer or
# fuzzer runtimes). Corpus/replay: see safe-c-fuzz-corpus.
SAFEC_FUZZ_DIR = build/safec-fuzz
SAFEC_FUZZ_SAN = -O1 -g -fsanitize=fuzzer-no-link,address,undefined -fno-sanitize-recover=all
# Safe C 0.5.25 miscompiles UBSan's pointer-overflow check for `p - n` with an
# unsigned n: it compares the result with p's lower bound instead of p, so it
# fires whenever p has been advanced (e.g. `d + a - b`, or `q = d + 6; q - 2u`).
# The strict objects go without that one check; their bounds checks still trap
# every out-of-range access, and `make fuzz` keeps it for the plain build.
SAFEC_FUZZ_NOPO = -fno-sanitize=pointer-overflow
safec_fuzz_cc = $(if $(filter $(1),$(2)),$(SAFECC) $(SAFE_CFLAGS),clang)
safec_fuzz_no = $(if $(filter $(1),$(2)),$(SAFEC_FUZZ_NOPO))

SAFEC_FUZZ_V3_OBJ = $(V3_SRC:src/%.c=$(SAFEC_FUZZ_DIR)/v3/%.o) \
                    $(ZSTD_SRC:%.c=$(SAFEC_FUZZ_DIR)/zstd/%.o)
$(SAFEC_FUZZ_DIR)/v3/%.o: src/%.c $(V3_PRIV_HDR)
	@mkdir -p $(@D)
	$(call safec_fuzz_cc,$<,$(SAFE_C_FILES_V3)) $(V3_CSTD) $(V3_INC) $(SAFE_C_INC) \
	  $(SAFEC_FUZZ_SAN) $(call safec_fuzz_no,$<,$(SAFE_C_FILES_V3)) -w -c $< -o $@
$(SAFEC_FUZZ_DIR)/zstd/%.o: %.c
	@mkdir -p $(@D)
	clang $(V3_CSTD) $(V3_INC) $(SAFEC_FUZZ_SAN) -w -c $< -o $@

safe-c-fuzz: test/fuzzer/fuzz_v3.c $(SAFEC_FUZZ_V3_OBJ) | build
	clang $(V3_CSTD) $(V3_INC) -O1 -g -w -fsanitize=fuzzer,address,undefined \
	  test/fuzzer/fuzz_v3.c $(SAFEC_FUZZ_V3_OBJ) -lm -o build/fuzz_v3_safec
	@echo "built build/fuzz_v3_safec - e.g. ./build/fuzz_v3_safec -dict=test/fuzzer/exr.dict -max_total_time=600 build/fuzz-corpus-v3-safec test/unit/regression"

# Replay the regression corpus on the strict fuzzer: some findings trap only
# under Safe C (safec-empty-chunk-at-eof.exr: a bounds-checked pointer one past
# the end of the file).
safe-c-fuzz-corpus: safe-c-fuzz
	python3 test/fuzzer/gen_bad_corpus.py build/fuzz-corpus-v3
	./build/fuzz_v3_safec test/unit/regression/* build/fuzz-corpus-v3/* \
	  data/asakusa.exr data/deepscanline.exr

# The JPEG XL chunk decoder with TinyEXR's and nanojpxl's strict objects.
SAFEC_FUZZ_JXL_OBJ = $(V3_SRC:src/%.c=$(SAFEC_FUZZ_DIR)/jxl/%.o) \
                     $(NANOJPXL_SRC:deps/nanojpxl/src/%.c=$(SAFEC_FUZZ_DIR)/jxl/%.o) \
                     $(ZSTD_SRC:%.c=$(SAFEC_FUZZ_DIR)/zstd/%.o)
$(SAFEC_FUZZ_DIR)/jxl/%.o: src/%.c $(V3_PRIV_HDR)
	@mkdir -p $(@D)
	$(call safec_fuzz_cc,$<,$(SAFE_C_FILES_V3)) $(V3_CSTD) -DEXR_ENABLE_JXL_DECODE \
	  $(V3_INC) -Ideps/nanojpxl $(SAFE_C_INC) $(SAFEC_FUZZ_SAN) \
	  $(call safec_fuzz_no,$<,$(SAFE_C_FILES_V3)) -w -c $< -o $@
$(SAFEC_FUZZ_DIR)/jxl/nanojpxl_%.o: deps/nanojpxl/src/nanojpxl_%.c $(NANOJPXL_HDR)
	@mkdir -p $(@D)
	$(SAFECC) $(SAFE_CFLAGS) $(V3_CSTD) -Ideps/nanojpxl -Ideps/nanojpxl/src \
	  $(SAFEC_FUZZ_SAN) $(SAFEC_FUZZ_NOPO) -w -c $< -o $@

safe-c-fuzz-jxl: test/fuzzer/fuzz_jxl.c $(SAFEC_FUZZ_JXL_OBJ) | build
	clang $(V3_CSTD) -DEXR_ENABLE_JXL_DECODE $(V3_INC) -Ideps/nanojpxl -O1 -g -w \
	  -fsanitize=fuzzer,address,undefined test/fuzzer/fuzz_jxl.c $(SAFEC_FUZZ_JXL_OBJ) \
	  -lm -o build/fuzz_jxl_safec

.PHONY: safe-c-fuzz safe-c-fuzz-jxl tocio-safe-c-fuzz safe-c-fuzz-corpus tocio-safe-c-fuzz-corpus

# Some local sandboxes/debug wrappers use ptrace. LeakSanitizer cannot run
# under ptrace, so this target preserves ASan+UBSan corpus coverage there while
# keeping fuzz-corpus as the strict LSan gate for CI/native hosts.
fuzz-corpus-asan: $(V3_TEST_OBJ) $(ZSTD_TEST_OBJ) $(LD_TEST_OBJ) test/fuzzer/fuzz_v3.c | build
	python3 test/fuzzer/gen_bad_corpus.py build/fuzz-corpus-v3
	$(CC) $(V3_CSTD) -Wall -Wextra $(V3_INC) -O1 -g $(SAN) -DEXR_FUZZ_STANDALONE \
	  test/fuzzer/fuzz_v3.c $(V3_TEST_OBJ) $(ZSTD_TEST_OBJ) $(LD_TEST_OBJ) $(THREAD_LIBS) -lm \
	  -o build/fuzz_replay
	@for f in data/asakusa.exr data/deepscanline.exr; do \
	  test -f "$$f" || { echo "FATAL: missing corpus entry $$f"; exit 1; }; \
	done
	ASAN_OPTIONS=detect_leaks=0 ./build/fuzz_replay test/unit/regression/* build/fuzz-corpus-v3/* data/asakusa.exr data/deepscanline.exr

# Parse/load every *.exr under $(EXR_IMAGES) and classify PASS/XFAIL/FAIL.
# Override the corpus dir with: make parse-test EXR_IMAGES=/path/to/images
EXR_IMAGES ?= $(HOME)/work/openexr-images

$(PARSE_HARNESS): test/v3/parse_harness.c build/libtinyexr3.a | build
	$(CC) $(V3_CSTD) -Wall -Wextra -Iinclude -O2 \
	  test/v3/parse_harness.c build/libtinyexr3.a -lm -o $(PARSE_HARNESS)

parse-test: lib $(PARSE_HARNESS)
	python3 test/v3/parse-tester.py --harness $(PARSE_HARNESS) $(EXR_IMAGES)

# ---- native example (uses the optional stdio layer) -----------------------
examples-c: lib
	$(CC) $(V3_CSTD) -Wall -Wextra -Iinclude -O2 \
	  examples/exrinfo/exrinfo.c build/libtinyexr3.a $(THREAD_LIBS) -o build/exrinfo
	@echo "built build/exrinfo - e.g. ./build/exrinfo data/asakusa.exr"
	$(CC) $(V3_CSTD) -Wall -Wextra -Iinclude -O2 \
	  examples/spectral_compress/spectral_compress.c build/libtinyexr3.a $(THREAD_LIBS) -lm -pthread \
	  -o build/spectral_compress
	@echo "built build/spectral_compress - spectral EXR <-> Fourier/HTJ2K"

# ---- Emscripten WASM build of the v3 C API --------------------------------
# Pure-C exports, no filesystem. Produces an ES6 module + wasm. Needs emcc on
# PATH (override with EMCC=...). The freestanding core links cleanly with no FS.
WASM_EXPORTS = ['_exrw_decode_rgba','_exrw_encode_rgba','_exrw_free','_malloc','_free']
WASM_RUNTIME = ['HEAPU8','HEAPF32','HEAP32','HEAPU32']
wasm: | build
	$(EMCC) -O3 $(V3_INC) -w \
	  $(V3_CORE_SRC) $(ZSTD_SRC) examples/wasm/exr_wasm.c \
	  -s FILESYSTEM=0 -s ALLOW_MEMORY_GROWTH=1 -s MODULARIZE=1 \
	  -s EXPORT_ES6=1 -s ENVIRONMENT=web,node \
	  -s "EXPORTED_FUNCTIONS=$(WASM_EXPORTS)" \
	  -s "EXPORTED_RUNTIME_METHODS=$(WASM_RUNTIME)" \
	  -o build/exr_v3.mjs
	@echo "built build/exr_v3.mjs + build/exr_v3.wasm"

# Rebuild the browser viewer WASM modules from the current sources.
# Needs Emscripten (emcmake/emcc) on PATH.
viewer-build:
	cd web/viewer && ./build.sh

# Headless-browser smoke test of the WASM viewer (web/viewer/).
# Needs Chrome/Chromium; the script skips cleanly when neither is installed
# unless VIEWER_REQUIRE_BROWSER=1 (CI sets it).
viewer-smoke:
	cd web/viewer && ./test_spectral_smoke.sh

# Run the source/ownership and viewer regressions on real 32-bit size_t/pointers.
# The sparse source synthesizes a >5 GiB file without allocating its holes.
NODE ?= node
.PHONY: wasm-source-test
wasm-source-test: | build
	$(EMCC) -O1 -g $(V3_CSTD) $(V3_INC) -w -DEXR_TEST_VIEWER \
	  -fsanitize=undefined -fno-sanitize-recover=all \
	  test/unit/test_exr_streaming.c web/viewer/exr_viewer_wasm.c $(V3_SRC) $(ZSTD_SRC) -lm \
	  -sENVIRONMENT=node --pre-js test/v3/wasm_source_setup.js -sALLOW_MEMORY_GROWTH=1 \
	  -sSTACK_SIZE=4194304 -sSAFE_HEAP=1 -sASSERTIONS=1 \
	  -o build/test_exr_streaming_wasm.js
	$(NODE) build/test_exr_streaming_wasm.js

# ---- ARM (aarch64 NEON) cross build + emulated run ------------------------
# Cross-compile the SIMD smoke test for aarch64 and run it under an emulator to
# confirm the NEON path builds and is bit-identical to scalar. Static link so
# the emulator needs no guest sysroot. Override the toolchain/emulator as needed:
#   make arm-smoke ARM_CC=aarch64-linux-gnu-gcc ARM_QEMU=qemu-aarch64
ARM_CC   ?= aarch64-linux-gnu-gcc-13
ARM_QEMU ?= qemu-aarch64-static
ARM_SAFECC ?= $(SAFECC) --target=aarch64-linux-gnu
ARM_SMOKE_SRC = $(filter-out src/exr_zstd.c,$(V3_SRC))

arm-smoke: test/v3/neon_smoke.c | build
	$(ARM_CC) -static -march=armv8-a $(V3_CSTD) -Wall -Wextra -DEXR_NO_ZSTD \
	  $(V3_INC) -O2 test/v3/neon_smoke.c $(ARM_SMOKE_SRC) -lm \
	  -o build/neon_smoke_arm
	@file build/neon_smoke_arm | sed 's/^/  /'
	$(ARM_QEMU) ./build/neon_smoke_arm

# Same smoke, built/run natively (sanity-checks the host SIMD tier).
host-smoke: test/v3/neon_smoke.c | build
	$(CC) $(V3_CSTD) -Wall -Wextra -DEXR_NO_ZSTD $(V3_INC) -O2 \
	  test/v3/neon_smoke.c $(ARM_SMOKE_SRC) -lm -o build/neon_smoke_host
	./build/neon_smoke_host

# ---- freestanding gate ----------------------------------------------------
# Check the complete core link without standard libraries, then exercise the
# resulting archive through caller-allocated round-trips.
# Opt-in Zstandard uses its one-shot static workspaces with caller allocation.
EXR_FREESTANDING_ZSTD ?= 0
FS_SAFEC ?= 0
FS_VARIANT = $(if $(filter 1,$(EXR_FREESTANDING_ZSTD)),-zstd$(if $(filter nanozstd,$(EXR_ZSTD)),-nano))$(if $(filter 1,$(FS_SAFEC)),-safec)
FS_DIR = build/freestanding$(FS_VARIANT)
FS_ARCHIVE = build/libtinyexr3-freestanding$(FS_VARIANT).a

ifeq ($(EXR_FREESTANDING_ZSTD),1)
  FS_ZSTD_OBJ = $(FS_DIR)/$(ZSTD_NAME).o
  ifeq ($(EXR_ZSTD)$(FS_SAFEC),nanozstd1)
    # the codec strict, as separate objects (see SAFEC_ZSTD_OBJ)
    FS_ZSTD_OBJ += $(FS_DIR)/nanozstd_decode.o $(FS_DIR)/nanozstd_encode.o
    FS_NANOZSTD_LINKED = -DTINYEXR_NANOZSTD_LINKED
  endif
  FS_SMOKE_CFG = -DEXR_FREESTANDING_ZSTD
else
  FS_ZSTD_CFG = -DEXR_NO_ZSTD
  FS_ZSTD_SKIP = src/exr_zstd.c
endif

# Avoid out-of-line atomic helpers from the compiler runtime on Linux AArch64.
FS_MACHINE := $(shell $(CC) -dumpmachine)
ifneq ($(and $(filter aarch64%,$(FS_MACHINE)),$(findstring linux,$(FS_MACHINE))),)
  FS_ATOMIC_FLAGS = -mno-outline-atomics
endif
FS_FLAGS = -DEXR_FREESTANDING $(FS_ZSTD_CFG) -ffreestanding -fno-builtin \
           -fno-stack-protector $(FS_ATOMIC_FLAGS) $(V3_CSTD) $(V3_WARN) $(V3_INC) -O2 -g
FS_CORE_SRC = $(filter-out $(FS_ZSTD_SKIP),$(V3_CORE_SRC)) src/exr_freestanding.c
FS_OBJ = $(patsubst src/%.c,$(FS_DIR)/%.o,$(FS_CORE_SRC)) $(FS_ZSTD_OBJ)
FS_FORBIDDEN = fopen|fread|fwrite|fseek|ftell|fclose|fprintf|printf|snprintf|malloc|calloc|realloc|free|abort|exit|qsort|$(LIBM_FORBIDDEN)
FS_SAFECC = $(SAFECC) $(SAFE_C_INC) $(SAFE_CFLAGS) -mllvm -safec-panic-messages=false
FS_COMPILER = $(if $(and $(filter 1,$(FS_SAFEC)),$(filter $<,$(SAFE_C_FILES_V3))),$(FS_SAFECC),$(CC))
FS_HEADERS = $(V3_PRIV_HDR) src/safec.h src/exr_string.h src/exr_out_buf.h src/exr_safec_helpers.h \
             src/exr_jph_profile.h src/exr_jph_readers.h src/exr_jph_scalar.h src/exr_jph_workspace.h \
             src/exr_jph_writer.h src/exr_jph_entropy_writer.h src/exr_jph_entropy_reader.h src/exr_jph_block.h \
             src/exr_jph_x86_targets.h src/exr_jph_packet_encode.h src/exr_jph_plan.h \
             src/freestanding/string.h deps/zstd/tinyexr_zstd.h Makefile

$(FS_DIR): | build
	mkdir -p $@

$(FS_DIR)/.flags: FORCE | $(FS_DIR)
	@{ printf '%s\n' 'CC=$(CC)' 'FLAGS=$(FS_FLAGS)' \
	   'SAFE_C=$(if $(filter 1,$(FS_SAFEC)),$(FS_SAFECC) $(SAFE_C_FILES_V3))'; } > $@.tmp
	@cmp -s $@.tmp $@ && rm -f $@.tmp || mv $@.tmp $@

$(FS_DIR)/exr_math.o: FS_FLAGS += -ffp-contract=off
$(FS_DIR)/exr_math.o: deps/math/exr_math.h deps/math/exr_math_impl.h

$(FS_DIR)/%.o: src/%.c $(FS_HEADERS) $(FS_DIR)/.flags | $(FS_DIR)
	$(FS_COMPILER) $(FS_FLAGS) -c $< -o $@

# nanozstd is freestanding as it stands.
$(FS_DIR)/tinyexr_nanozstd.o: $(ZSTD_SRC) $(ZSTD_DEPS) deps/zstd/tinyexr_zstd.h $(FS_DIR)/.flags | $(FS_DIR)
	$(CC) $(FS_FLAGS) $(FS_NANOZSTD_LINKED) -c $< -o $@

$(FS_DIR)/nanozstd_decode.o $(FS_DIR)/nanozstd_encode.o: \
    $(FS_DIR)/%.o: deps/nanozstd/src/%.c $(ZSTD_DEPS) $(FS_DIR)/.flags | $(FS_DIR)
	$(FS_SAFECC) $(FS_FLAGS) -Ideps/nanozstd/src -c $< -o $@

# The vendored Zstandard build uses no libc allocator.
$(FS_DIR)/tinyexr_zstd.o: deps/zstd/tinyexr_zstd.c src/freestanding/string.h Makefile $(FS_DIR)/.flags | $(FS_DIR)
	$(CC) -DEXR_FREESTANDING -ffreestanding -fno-builtin -fno-stack-protector \
	  $(FS_ATOMIC_FLAGS) -DNDEBUG -DXXH_NO_STDLIB -DZSTD_DEPS_MALLOC -D'ZSTD_malloc(s)=((void*)0)' \
	  -D'ZSTD_calloc(n,s)=((void*)0)' -D'ZSTD_free(p)=((void)0)' \
	  -Isrc/freestanding -Ideps/zstd $(V3_CSTD) -O2 -g -w -Werror=implicit-function-declaration -c $< -o $@

# A relocatable link resolves all internal references without pulling in CRT,
# libc, libm, or compiler libraries. The GOT is linker-provided on ELF.
# The core must neither reference nor define libc string symbols; string
# handling goes through the exr_str* helpers in exr_core.c.
FS_STR_FORBIDDEN = strlen|strnlen|strcmp|strncmp|strchr|strrchr|strstr|strcpy|strncpy|strcat|strdup|strtol|strtoul|atoi|sscanf|snprintf|sprintf
define freestanding-link
	$(CC) -nostdlib -r -o $@ $^
	@undefined=$$(nm -u $@) || { rm -f $@; exit 1; }; \
	  unresolved=$$(printf '%s\n' "$$undefined" | awk 'NF && $$NF != "_GLOBAL_OFFSET_TABLE_" { print $$NF }') && \
	  if [ -n "$$unresolved" ]; then \
	    printf 'Unresolved symbols in %s:\n%s\n' "$@" "$$unresolved"; rm -f $@; exit 1; \
	  fi; \
	  defined=$$(nm --defined-only $@ | awk 'NF { print $$NF }' | \
	    grep -E '^($(FS_STR_FORBIDDEN))$$' || true); \
	  if [ -n "$$defined" ]; then \
	    printf 'libc string symbols defined in %s:\n%s\n' "$@" "$$defined"; rm -f $@; exit 1; \
	  fi
endef

$(FS_DIR)/core.o: $(FS_OBJ)
	$(freestanding-link)

$(FS_ARCHIVE): $(FS_DIR)/core.o
	$(AR) rcs $@ $<

.PHONY: freestanding-lib safe-c-freestanding-gate safe-c-freestanding-lib safe-c-jph-arm-smoke
freestanding-lib: $(FS_ARCHIVE)
	@echo "built $(FS_ARCHIVE)"

freestanding-gate: $(FS_ARCHIVE) test/v3/freestanding_smoke.c
	$(CC) $(V3_CSTD) -Wall -Wextra $(FS_SMOKE_CFG) -Iinclude -Isrc -O2 \
	  test/v3/freestanding_smoke.c $(FS_ARCHIVE) -o $(FS_DIR)/smoke
	./$(FS_DIR)/smoke
	@echo "freestanding gate: OK"

safe-c-freestanding-lib:
	$(MAKE) freestanding-lib FS_SAFEC=1

safe-c-freestanding-gate:
	$(MAKE) freestanding-gate FS_SAFEC=1

# Compile the NEON path with strict Safe C and run both HTJ2K round-trips
# under QEMU. The rest of the library is plain C on this cross build.
safe-c-jph-arm-smoke: FS_SAFEC = 1
safe-c-jph-arm-smoke:
	$(MAKE) freestanding-lib CC="$(ARM_CC)" SAFECC="$(ARM_SAFECC)" FS_SAFEC=1 \
	  SAFE_C_FILES_V3="$(SAFE_C_FILES_JPH)" \
	  FS_DIR=build/freestanding-jph-arm$(FS_VARIANT) \
	  FS_ARCHIVE=build/libtinyexr3-freestanding-jph-arm$(FS_VARIANT).a
	$(ARM_CC) -static $(V3_CSTD) -Wall -Wextra -Werror $(FS_SMOKE_CFG) -Iinclude -Isrc -O2 \
	  test/v3/freestanding_smoke.c build/libtinyexr3-freestanding-jph-arm$(FS_VARIANT).a \
	  -o build/freestanding-jph-arm$(FS_VARIANT)/smoke
	$(ARM_QEMU) ./build/freestanding-jph-arm$(FS_VARIANT)/smoke

# Regenerate the freestanding zstd decode fixture (test/v3/fs_zstd_blob.inc).
gen-fs-zstd-blob: lib
	$(CC) $(V3_CSTD) -Iinclude -O2 test/v3/gen_fs_zstd_blob.c build/libtinyexr3.a \
	  -lm -o build/gen_fs_zstd_blob
	./build/gen_fs_zstd_blob > test/v3/fs_zstd_blob.inc
	@echo "regenerated test/v3/fs_zstd_blob.inc"

# The Zstandard variant has separate objects and an archive.
freestanding-zstd-gate:
	$(MAKE) freestanding-gate EXR_FREESTANDING_ZSTD=1

# ---- tocio (sandbox: tiny OpenColorIO config engine + codegen) ------------
# Pure-C11, freestanding, no external deps. Lives outside src/ so it has its own
# build/gate targets. Mirrors the v3 freestanding discipline.
TOC_INC      = -Isandbox/tocio/include -Isandbox/tocio/src
TOC_SRC      = $(wildcard sandbox/tocio/src/*.c)
# clang's -fsanitize=function reads a type hash just before each function it
# calls, and nothing is mapped before a JIT page: off where JIT code is called.
TOC_SAN_JIT  = $(SAN) $(if $(SAN),$(shell echo 'int x;' | $(CC) -fsanitize=undefined -fno-sanitize=function -x c -c - -o /dev/null 2>/dev/null && echo -fno-sanitize=function))
TOC_OBJ      = $(patsubst sandbox/tocio/src/%.c,build/toc-%.o,$(TOC_SRC))
TOC_HDRS     = sandbox/tocio/include/tocio.h $(wildcard sandbox/tocio/src/*.h)
# Freestanding core: everything except the optional hosted stdio loader and the
# hosted JIT (needs OS executable memory).
TOC_CORE_SRC = $(filter-out sandbox/tocio/src/toc_stdio.c sandbox/tocio/src/toc_stdio_api.c sandbox/tocio/src/toc_jit.c sandbox/tocio/src/toc_jit_api.c,$(TOC_SRC))
# TOC_FS_SAFEC=1 compiles the ratchet with strict Safe C (separate artifacts).
TOC_FS_SAFEC ?= 0
TOC_FS_VARIANT = $(if $(filter 1,$(TOC_FS_SAFEC)),-safec)
TOC_FS_DIR   = build/toc-fs$(TOC_FS_VARIANT)
TOC_FS_ARCHIVE = build/libtocio-freestanding$(TOC_FS_VARIANT).a
TOC_FS_OBJ   = $(patsubst sandbox/tocio/src/%.c,$(TOC_FS_DIR)/%.o,$(TOC_CORE_SRC))
TOC_FS_COMPILER = $(if $(and $(filter 1,$(TOC_FS_SAFEC)),$(filter $<,$(SAFE_C_FILES_TOCIO))),$(FS_SAFECC),$(CC))
TOC_FS_FORBIDDEN = $(FS_FORBIDDEN)|strlen|strnlen|strcmp|strncmp|strchr|strrchr|strstr|strcpy|strncpy|strcat|strdup|strtol|strtoul|atoi|sscanf

.PHONY: tocio-lib tocio-c11-gate tocio-freestanding-gate tocio-test tocio-jit-diff tocio-simd-diff

build/toc-%.o: sandbox/tocio/src/%.c $(TOC_HDRS) | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(TOC_INC) -O2 -g $(SAN) -c $< -o $@

tocio-lib: $(TOC_OBJ)
	$(AR) rcs build/libtocio.a $(TOC_OBJ)
	@echo "built build/libtocio.a"

# Mixed archive: the ratchet (SAFE_C_FILES_TOCIO) with strict safecc, the
# remaining tocio sources with the Safe C toolchain's plain clang.
TOC_SAFEC_SRC  = $(filter $(SAFE_C_FILES_TOCIO),$(TOC_SRC))
TOC_PLAINC_SRC = $(filter-out $(SAFE_C_FILES_TOCIO),$(TOC_SRC))
TOC_SAFEC_OBJ  = $(patsubst sandbox/tocio/src/%.c,build/toc-safec/%.o,$(TOC_SAFEC_SRC))
TOC_PLAINC_OBJ = $(patsubst sandbox/tocio/src/%.c,build/toc-safec/plain-%.o,$(TOC_PLAINC_SRC))

build/toc-safec: | build
	@mkdir -p $@

build/toc-safec/%.o: sandbox/tocio/src/%.c $(TOC_HDRS) FORCE | build/toc-safec
	$(SAFECC) $(V3_CSTD) $(V3_WARN) $(TOC_INC) $(SAFE_CFLAGS) -ffp-contract=off \
	  -O1 -g -c $< -o $@

build/toc-safec/plain-%.o: sandbox/tocio/src/%.c $(TOC_HDRS) FORCE | build/toc-safec
	$(SAFECLANG) $(V3_CSTD) $(V3_WARN) $(TOC_INC) -ffp-contract=off -O1 -g -c $< -o $@

tocio-safe-c-lib: $(TOC_SAFEC_OBJ) $(TOC_PLAINC_OBJ)
	rm -f build/libtocio-safec.a.tmp
	$(AR) rcs build/libtocio-safec.a.tmp $^
	mv build/libtocio-safec.a.tmp build/libtocio-safec.a
	@echo "built build/libtocio-safec.a ($(words $(TOC_SAFEC_SRC)) strict, $(words $(TOC_PLAINC_SRC)) plain)"

# Link and run the tocio unit suite against the mixed Safe C archive.
tocio-safe-c-test: tocio-safe-c-lib
	$(CC) $(V3_CSTD) -Wall -Wextra $(TOC_INC) -O1 -g \
	  sandbox/tocio/tests/toc_test.c build/libtocio-safec.a -lm -ldl -o build/toc_test_safec
	./build/toc_test_safec

tocio-c11-gate: | build
	@for f in $(TOC_SRC); do \
	  echo "  C11  $$f"; \
	  $(CC) $(V3_CSTD) $(V3_WARN) $(TOC_INC) -ffp-contract=off -O1 -fsyntax-only $$f || exit 1; \
	done
	@echo "tocio pure-C11 gate: OK"

$(TOC_FS_DIR): | build
	mkdir -p $@

$(TOC_FS_DIR)/.flags: FORCE | $(TOC_FS_DIR)
	@{ printf '%s\n' 'CC=$(CC)' \
	   'SAFE_C=$(if $(filter 1,$(TOC_FS_SAFEC)),$(FS_SAFECC) $(SAFE_C_FILES_TOCIO))'; } > $@.tmp
	@cmp -s $@.tmp $@ && rm -f $@.tmp || mv $@.tmp $@

$(TOC_FS_DIR)/%.o: sandbox/tocio/src/%.c $(TOC_HDRS) $(TOC_FS_DIR)/.flags | $(TOC_FS_DIR)
	$(TOC_FS_COMPILER) -DTOC_FREESTANDING -ffreestanding -fno-builtin -fno-stack-protector $(FS_ATOMIC_FLAGS) \
	  $(V3_CSTD) $(V3_WARN) $(TOC_INC) -ffp-contract=off -O2 -g -c $< -o $@

$(TOC_FS_DIR)/core.o: $(TOC_FS_OBJ)
	$(freestanding-link)

$(TOC_FS_ARCHIVE): $(TOC_FS_DIR)/core.o
	rm -f $@
	$(AR) rcs $@ $<

.PHONY: tocio-freestanding-lib tocio-safe-c-freestanding-lib tocio-safe-c-freestanding-gate
tocio-freestanding-lib: $(TOC_FS_ARCHIVE)
	@echo "built $<"

tocio-safe-c-freestanding-lib:
	$(MAKE) tocio-freestanding-lib TOC_FS_SAFEC=1

tocio-safe-c-freestanding-gate:
	$(MAKE) tocio-freestanding-gate TOC_FS_SAFEC=1

tocio-freestanding-gate: $(TOC_FS_ARCHIVE) sandbox/tocio/tests/toc_fs_smoke.c | build
	@echo "  scan: only toc_stdio.c may include <stdio.h>"
	@bad=`grep -rl '<stdio.h>' sandbox/tocio/src/ | grep -v 'toc_stdio.c' || true`; \
	  if [ -n "$$bad" ]; then echo "  FAIL: stdio leaked into: $$bad"; exit 1; fi
	@echo "  scan: no forbidden libc symbols in the freestanding core"
	@for o in $(TOC_FS_OBJ); do \
	  hit=`nm -u $$o 2>/dev/null | awk '{print $$NF}' | grep -wE '$(TOC_FS_FORBIDDEN)' || true`; \
	  if [ -n "$$hit" ]; then echo "  FAIL: $$o references:" $$hit; exit 1; fi; \
	done
	@echo "  run: freestanding-compiled core + custom-allocator round-trip"
	$(CC) $(V3_CSTD) -Wall -Wextra $(TOC_INC) -O2 \
	  sandbox/tocio/tests/toc_fs_smoke.c $(TOC_FS_ARCHIVE) -o $(TOC_FS_DIR)/smoke
	./$(TOC_FS_DIR)/smoke
	@echo "tocio freestanding gate: OK"

tocio-test: | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(TOC_INC) -O1 -g $(TOC_SAN_JIT) -ffp-contract=off \
	  sandbox/tocio/tests/toc_test.c $(TOC_SRC) -lm -ldl -o build/toc_test
	./build/toc_test

build/toc_parity: test/v3/tocio_parity_vectors.c $(TOC_SRC) $(TOC_HDRS) | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(TOC_INC) -O1 -g -ffp-contract=off \
	  $< $(TOC_SRC) -lm -ldl -o $@

tocio-jit-diff: build/toc_parity
	./build/toc_parity

tocio-simd-diff: build/toc_parity
	./build/toc_parity

# Coverage-guided fuzzer over the tocio hostile-input surface (YAML config,
# processor build, LUT loaders via FileTransform, CPU/JIT apply, codegens).
# -fno-sanitize=function: UBSan's indirect-call type check reads the 8 bytes
# before the callee, which faults on JIT code placed at the start of a page.
#   ./build/toc_fuzz -max_total_time=600 build/toc-fuzz-corpus
# tocio: its ratchet strict. The JIT calls generated code through a cast
# function pointer, which -fsanitize=function rejects (as in tocio-fuzz).
SAFEC_FUZZ_TOC_OBJ = $(TOC_SRC:sandbox/tocio/src/%.c=$(SAFEC_FUZZ_DIR)/toc/%.o)
$(SAFEC_FUZZ_DIR)/toc/%.o: sandbox/tocio/src/%.c
	@mkdir -p $(@D)
	$(call safec_fuzz_cc,$<,$(SAFE_C_FILES_TOCIO)) $(V3_CSTD) $(TOC_INC) \
	  $(SAFEC_FUZZ_SAN) -fno-sanitize=function \
	  $(call safec_fuzz_no,$<,$(SAFE_C_FILES_TOCIO)) -w -c $< -o $@

tocio-safe-c-fuzz: sandbox/tocio/tests/toc_fuzz.c $(SAFEC_FUZZ_TOC_OBJ) | build
	clang $(V3_CSTD) $(TOC_INC) -O1 -g -w -fsanitize=fuzzer,address,undefined \
	  -fno-sanitize=function sandbox/tocio/tests/toc_fuzz.c $(SAFEC_FUZZ_TOC_OBJ) \
	  -lm -ldl -o build/toc_fuzz_safec
	@echo "built build/toc_fuzz_safec - replay: ./build/toc_fuzz_safec sandbox/tocio/tests/fuzz-regression/*"

tocio-safe-c-fuzz-corpus: tocio-safe-c-fuzz
	./build/toc_fuzz_safec sandbox/tocio/tests/fuzz-regression/*

tocio-fuzz: sandbox/tocio/tests/toc_fuzz.c | build
	clang $(V3_CSTD) $(TOC_INC) -O1 -g -w -fsanitize=fuzzer,address,undefined \
	  -fno-sanitize=function \
	  sandbox/tocio/tests/toc_fuzz.c $(TOC_SRC) -lm -ldl -o build/toc_fuzz
	@echo "built build/toc_fuzz - e.g. ./build/toc_fuzz -max_total_time=600 build/toc-fuzz-corpus"
	@echo "replay fixed findings: ./build/toc_fuzz sandbox/tocio/tests/fuzz-regression/*"

# Validate tocio against the REAL AcademySoftwareFoundation ACES OCIO configs:
# parse each config, build every transform, and compare results to golden values
# captured from PyOpenColorIO (the C++ reference engine). The configs live under
# sandbox/tocio/ref (fetch them first); the golden TSV is committed.
#   make tocio-fetch-ref    # download configs + reference repos into ref/
#   make tocio-gen-golden   # regenerate the golden TSV (needs PyOpenColorIO)
TOC_REFDIR    = sandbox/tocio/ref/configs
TOC_GOLDEN    = sandbox/tocio/tests/golden/aces_golden.tsv
.PHONY: tocio-validate tocio-fetch-ref tocio-gen-golden
tocio-validate: | build
	@if [ ! -d "$(TOC_REFDIR)" ]; then \
	  echo "ref configs missing - run 'make tocio-fetch-ref' first"; exit 2; fi
	$(CC) $(V3_CSTD) -Wall -Wextra $(TOC_INC) -O1 -g $(SAN) \
	  sandbox/tocio/tests/toc_validate.c $(TOC_SRC) -lm -ldl -o build/toc_validate
	ASAN_OPTIONS=detect_leaks=0 ./build/toc_validate $(TOC_GOLDEN) $(TOC_REFDIR)

tocio-fetch-ref:
	bash sandbox/tocio/scripts/fetch_ocio_ref.sh

tocio-gen-golden:
	@sp=$$(echo sandbox/tocio/ref/.pyoracle/lib/python*/site-packages); \
	  PYTHONPATH="$$sp" python3 sandbox/tocio/scripts/gen_golden.py

# Interpreter throughput benchmark (scalar vs SIMD per op). -O2, no sanitizers.
.PHONY: tocio-bench
tocio-bench: | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(TOC_INC) -O2 \
	  sandbox/tocio/tests/toc_bench.c $(TOC_SRC) -lm -ldl -o build/toc_bench
	./build/toc_bench

# ---- tocio ARM64 (aarch64 NEON) cross build + qemu test ---------------------
# Cross-compile the full tocio test suite and run under qemu-aarch64.
# toc_jit.c has a native AArch64/NEON backend (emits A64 code to executable
# memory); under qemu-user the JIT may report TOC_ERROR_UNSUPPORTED and skip.
.PHONY: tocio-arm-test
tocio-arm-test: | build
	$(ARM_CC) -static -march=armv8-a $(V3_CSTD) -Wall -Wextra $(TOC_INC) -O2 -ffp-contract=off \
	  sandbox/tocio/tests/toc_test.c $(TOC_SRC) -lm -o build/toc_test_arm
	@file build/toc_test_arm | sed 's/^/  /'
	$(ARM_QEMU) ./build/toc_test_arm

# ---- tocio WASM (Emscripten ES6 module for the web viewer) -----------------
TOCW_EXPORTS = ['_tocw_parse','_tocw_free_config','_tocw_processor','_tocw_processor_view','_tocw_free_ops','_tocw_apply','_tocw_emit_glsl','_tocw_jit_glsl','_tocw_emit_metal','_tocw_emit_c','_tocw_free_str','_tocw_num_colorspaces','_tocw_colorspace_name','_malloc','_free']
TOCW_RUNTIME = ['HEAPU8','HEAPF32','HEAP32','UTF8ToString','stringToUTF8','lengthBytesUTF8']
.PHONY: wasm-tocio wasm-tocio-test
# toc_wasm.c references the JIT (tocw_jit_glsl); include toc_jit.c (inert stub
# under wasm32) so the module links.
wasm-tocio: | build
	$(EMCC) -O3 $(TOC_INC) -w \
	  $(TOC_CORE_SRC) sandbox/tocio/src/toc_jit.c sandbox/tocio/src/toc_jit_api.c sandbox/tocio/wasm/toc_wasm.c \
	  -s FILESYSTEM=0 -s ALLOW_MEMORY_GROWTH=1 -s MODULARIZE=1 \
	  -s EXPORT_ES6=1 -s ENVIRONMENT=web,node \
	  -s "EXPORTED_FUNCTIONS=$(TOCW_EXPORTS)" \
	  -s "EXPORTED_RUNTIME_METHODS=$(TOCW_RUNTIME)" \
	  -o build/tocio.mjs
	@echo "built build/tocio.mjs + build/tocio.wasm"

wasm-tocio-test: wasm-tocio
	node sandbox/tocio/wasm/test.mjs

# ---- tocio web demo: ONE module with EXR decode + tocio + JIT(->GLSL) -------
# Combines the v3 EXR decoder (exrw_decode_rgba) and the tocio engine (incl.
# toc_jit.c, which compiles to its inert stub under wasm32 -> "JIT outputs GLSL")
# into build/tocio_demo.mjs for web/tocio/. toc_stdio.c is excluded (no FS).
TOCDEMO_SRC = $(TOC_CORE_SRC) sandbox/tocio/src/toc_jit.c sandbox/tocio/src/toc_jit_api.c sandbox/tocio/wasm/toc_wasm.c
TOCDEMO_EXPORTS = ['_exrw_decode_rgba','_exrw_free','_tocw_parse','_tocw_free_config','_tocw_processor','_tocw_processor_view','_tocw_free_ops','_tocw_apply','_tocw_emit_glsl','_tocw_jit_glsl','_tocw_emit_c','_tocw_free_str','_tocw_num_colorspaces','_tocw_colorspace_name','_tocw_num_displays','_tocw_display_name','_tocw_num_views','_tocw_view_name','_tocw_role','_malloc','_free']
TOCDEMO_RUNTIME = ['HEAPU8','HEAPF32','HEAP32','UTF8ToString','stringToUTF8','lengthBytesUTF8']
.PHONY: wasm-tocio-demo
wasm-tocio-demo: | build
	$(EMCC) -O3 $(V3_INC) $(TOC_INC) -w \
	  $(V3_CORE_SRC) $(ZSTD_SRC) examples/wasm/exr_wasm.c \
	  $(TOCDEMO_SRC) \
	  -s FILESYSTEM=0 -s ALLOW_MEMORY_GROWTH=1 -s MODULARIZE=1 \
	  -s EXPORT_ES6=1 -s ENVIRONMENT=web,node \
	  -s "EXPORTED_FUNCTIONS=$(TOCDEMO_EXPORTS)" \
	  -s "EXPORTED_RUNTIME_METHODS=$(TOCDEMO_RUNTIME)" \
	  -o web/tocio/tocio_demo.mjs
	@echo "built web/tocio/tocio_demo.mjs + .wasm"

# ---- tools/resize (tir: standalone SIMD image resize library) --------------
# Pure C11, no dependency on the v3 core; only the CLI/bench link
# libtinyexr3.a (for EXR file I/O). See tools/resize/README.md.
TIR_INC  = -Itools/resize/include -Itools/resize/src -Ideps/math
TIR_SRC  = $(wildcard tools/resize/src/*.c)
TIR_OBJ  = $(patsubst tools/resize/src/%.c,build/tir-%.o,$(TIR_SRC))
TIR_HDRS = tools/resize/include/tir.h tools/resize/src/tir_internal.h
TIR_SAFEC_HDRS = tools/resize/src/tir_checked.h tools/resize/src/tir_contracts.h \
                 tools/resize/src/tir_kernels.h tools/resize/src/tir_kernels_x86_targets.h \
                 tools/resize/src/tir_x86_trust.h src/safec.h
# Only tir_kernels_sve.c is built with +sve so the HWCAP runtime gate stays
# sound (everything else remains baseline). Opt in with TIR_SVE=1 on aarch64.
TIR_SVE_FLAGS =
ifeq ($(TIR_SVE),1)
TIR_SVE_FLAGS = -march=armv8-a+sve
endif

.PHONY: resize-lib resize-c11-gate resize-test resize-test-asan \
        resize-test-threads resize-test-tsan resize-test-f16 resize-bench \
        resize-cli resize-cli-asan resize-fuzz resize-fuzz-corpus \
        resize-arm-test resize-sve-test tir-diff tir-kernel-diff tir-streaming-diff

build/tir-%.o: tools/resize/src/%.c $(TIR_HDRS) | build
	$(CC) $(V3_CSTD) $(V3_WARN) $(TIR_INC) -O2 -g -c $< -o $@

build/tir-tir_math.o: tools/resize/src/tir_math.c $(TIR_HDRS) deps/math/exr_math.h deps/math/exr_math_impl.h | build
	$(CC) $(V3_CSTD) $(V3_WARN) $(TIR_INC) -O2 -g -ffp-contract=off -c $< -o $@
build/tir-tir_kernels_sve.o: tools/resize/src/tir_kernels_sve.c $(TIR_HDRS) | build
	$(CC) $(V3_CSTD) $(V3_WARN) $(TIR_INC) $(TIR_SVE_FLAGS) -O2 -g -c $< -o $@

resize-lib: $(TIR_OBJ)
	$(AR) rcs build/libtir.a $(TIR_OBJ)
	@echo "built build/libtir.a"

resize-c11-gate: | build
	@for f in $(TIR_SRC); do \
	  echo "  C11  $$f"; \
	  $(CC) $(V3_CSTD) $(V3_WARN) $(TIR_INC) -O1 -fsyntax-only $$f || exit 1; \
	done
	@echo "  scan: library sources must not include <stdio.h>"
	@bad=`grep -rl '<stdio.h>' tools/resize/src/ || true`; \
	  if [ -n "$$bad" ]; then echo "  FAIL: stdio leaked into: $$bad"; exit 1; fi
	@echo "resize pure-C11 gate: OK"

resize-test: | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(TIR_INC) -O1 -g $(SAN) \
	  tools/resize/tests/tir_test.c $(TIR_SRC) -lm -o build/tir_test -ffp-contract=off
	ASAN_OPTIONS=detect_leaks=0 ./build/tir_test

# ---- tir mixed Safe C archive ----------------------------------------------
# The ratchet (SAFE_C_FILES_TIR) is compiled with strict safecc, the remaining
# sources (the plain-C forwarder) with the Safe C toolchain's plain clang, so
# the archive behaves exactly like build/libtir.a.
TIR_SAFEC_SRC = $(filter $(SAFE_C_FILES_TIR),$(TIR_SRC))
TIR_SAFEC_OBJ = $(patsubst tools/resize/src/%.c,build/tir-safec/%.o,$(TIR_SAFEC_SRC))
TIR_PLAIN_OBJ = $(filter-out $(patsubst tools/resize/src/%.c,build/tir-%.o,$(TIR_SAFEC_SRC)),$(TIR_OBJ))

build/tir-safec:
	@mkdir -p $@

build/tir-safec/tir_math.o: TIR_SAFEC_FP = -ffp-contract=off
build/tir-safec/%.o: tools/resize/src/%.c $(TIR_HDRS) $(TIR_SAFEC_HDRS) FORCE | build/tir-safec
	$(SAFECC) $(V3_CSTD) $(V3_WARN) $(TIR_INC) $(SAFE_CFLAGS) $(TIR_SAFEC_FP) \
	  -O2 -g -c $< -o $@

tir-safe-c-lib: $(TIR_PLAIN_OBJ) $(TIR_SAFEC_OBJ) | build
	rm -f build/libtir-safec.a.tmp
	$(AR) rcs build/libtir-safec.a.tmp $^
	mv build/libtir-safec.a.tmp build/libtir-safec.a

tir-safe-c-test: tir-safe-c-lib
	$(CC) $(V3_CSTD) -Wall -Wextra $(TIR_INC) -O1 -g $(SAN) -ffp-contract=off \
	  tools/resize/tests/tir_test.c build/libtir-safec.a -lm -o build/tir_test_safec
	ASAN_OPTIONS=detect_leaks=0 ./build/tir_test_safec

# Same unit tests, but with LeakSanitizer on (the library is single-alloc /
# single-free, so the suite must be leak-clean) and threads enabled so the
# banded whole-image paths run under ASan+UBSan+LSan too.
resize-test-asan: | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(TIR_INC) -DTIR_ENABLE_THREADS -pthread \
	  -O1 -g $(SAN) \
	  tools/resize/tests/tir_test.c $(TIR_SRC) -lm -o build/tir_test_asan -ffp-contract=off
	ASAN_OPTIONS=detect_leaks=1 ./build/tir_test_asan

resize-test-threads: | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(TIR_INC) -DTIR_ENABLE_THREADS -pthread \
	  -O1 -g $(SAN) \
	  tools/resize/tests/tir_test.c $(TIR_SRC) -lm -o build/tir_test_mt -ffp-contract=off
	ASAN_OPTIONS=detect_leaks=0 ./build/tir_test_mt

# ThreadSanitizer build. Uses the pthread threading backend
# (-DTIR_THREADS_PTHREAD): TSan does not intercept glibc's C11 thrd_create, so
# a worker would SEGV in __tsan_func_entry before running. The band logic and
# shared-data access pattern are backend-independent, so this validly checks
# the threaded paths for data races.
resize-test-tsan: | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(TIR_INC) \
	  -DTIR_ENABLE_THREADS -DTIR_THREADS_PTHREAD -pthread \
	  -O1 -g -fsanitize=thread \
	  tools/resize/tests/tir_test.c $(TIR_SRC) -lm -o build/tir_test_tsan -ffp-contract=off
	./build/tir_test_tsan

# Exhaustive f16<->f32 converter sweep (all 65536 half codes, every SIMD
# level vs the scalar reference, both directions). Guards the SIMD sNaN
# preservation, which the resize pipeline itself cannot exercise. Runs the
# native levels, then the aarch64 NEON/SVE kernels under qemu when the cross
# toolchain (ARM_CC, default gcc-13; pass ARM_CC=... for another) is present.
resize-test-f16: | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(TIR_INC) -O2 -g \
	  tools/resize/tests/tir_f16_test.c $(TIR_SRC) -lm -o build/tir_f16_test -ffp-contract=off
	./build/tir_f16_test
	@if command -v $(ARM_CC) >/dev/null 2>&1; then \
	  echo "== NEON (qemu) =="; \
	  $(ARM_CC) -static -march=armv8-a $(V3_CSTD) -Wall -Wextra $(TIR_INC) \
	    -O2 tools/resize/tests/tir_f16_test.c $(TIR_SRC) -lm -ffp-contract=off \
	    -o build/tir_f16_test_arm && $(ARM_QEMU) ./build/tir_f16_test_arm; \
	  echo "== SVE (qemu) =="; \
	  $(ARM_CC) -static -march=armv8-a+sve $(V3_CSTD) -Wall -Wextra \
	    $(TIR_INC) -O2 -c tools/resize/src/tir_kernels_sve.c \
	    -o build/tir-sve-kernels-f16.o && \
	  $(ARM_CC) -static -march=armv8-a $(V3_CSTD) -Wall -Wextra $(TIR_INC) \
	    -O2 tools/resize/tests/tir_f16_test.c \
	    $(filter-out tools/resize/src/tir_kernels_sve.c,$(TIR_SRC)) -ffp-contract=off \
	    build/tir-sve-kernels-f16.o -lm -o build/tir_f16_test_sve && \
	  $(ARM_QEMU) -cpu max,sve=on,sve256=on ./build/tir_f16_test_sve; \
	else echo "  ($(ARM_CC) not found; skipping NEON/SVE f16 sweep)"; fi

# STB=1 adds a stb_image_resize2 comparison column; the header is NOT
# vendored - drop stb_image_resize2.h into tools/resize/tests/ first.
TIR_BENCH_DEFS =
ifeq ($(STB),1)
TIR_BENCH_DEFS = -DTIR_BENCH_STB
endif

# ---- tir Lean differential gate ---------------------------------------------
build/tir_vectors: test/v3/tir_vectors.c $(TIR_HDRS) resize-lib | build
	$(CC) $(V3_CSTD) $(V3_WARN) $(TIR_INC) -O2 -g $< build/libtir.a -lm -o $@

build/tir_kernel_vectors: test/v3/tir_kernel_vectors.c $(TIR_HDRS) resize-lib | build
	$(CC) $(V3_CSTD) $(V3_WARN) $(TIR_INC) -O2 -g $< build/libtir.a -lm -o $@

tir-kernel-diff: build/tir_kernel_vectors
	cd lean && $(LAKE) build tirkernelcheck
	./build/tir_kernel_vectors > build/tir_kernel_vectors.txt
	./lean/.lake/build/bin/tirkernelcheck build/tir_kernel_vectors.txt
	@echo "tir-kernel-diff: OK"

.PHONY: tir-streaming-diff
tir-streaming-diff: resize-lib
	mkdir -p build/lean-gen
	$(CC) $(V3_CSTD) $(V3_WARN) $(TIR_INC) test/v3/tir_streaming_vectors.c \
	  build/libtir.a -lm -o build/tir_streaming_vectors
	./build/tir_streaming_vectors > build/lean-gen/tir_streaming_vectors.txt
	cd lean && $(LAKE) build tirstreamcheck
	./lean/.lake/build/bin/tirstreamcheck build/lean-gen/tir_streaming_vectors.txt
	@echo "tir-streaming-diff: OK"

tir-diff: build/tir_vectors
	cd lean && $(LAKE) build tircheck
	./build/tir_vectors > build/tir_vectors.txt
	./lean/.lake/build/bin/tircheck build/tir_vectors.txt
	@echo "tir-diff: OK"

resize-bench: lib | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(TIR_INC) $(V3_INC) $(TIR_BENCH_DEFS) -O2 -g \
	  tools/resize/tests/tir_bench.c $(TIR_SRC) build/libtinyexr3.a -ffp-contract=off \
	  -lm -o build/tir_bench
	./build/tir_bench

resize-cli: lib resize-lib | build
	$(CC) $(V3_CSTD) $(V3_WARN) $(TIR_INC) -Iinclude -O2 \
	  tools/resize/cli/tir_resize_main.c build/libtir.a build/libtinyexr3.a \
	  -lm -o build/tir_resize
	@echo "built build/tir_resize"

# CLI under ASan+UBSan+LeakSanitizer: a real EXR round-trip plus an error
# path, guarding the CLI's malloc checks and the single-cleanup free path.
resize-cli-asan: lib | build
	$(CC) $(V3_CSTD) $(V3_WARN) $(TIR_INC) -Iinclude -O1 -g $(SAN) \
	  tools/resize/cli/tir_resize_main.c $(TIR_SRC) build/libtinyexr3.a -ffp-contract=off \
	  -lm -o build/tir_resize_asan
	@echo "  round-trip under ASan+LSan (must be leak-clean)"
	ASAN_OPTIONS=detect_leaks=1 ./build/tir_resize_asan data/asakusa.exr \
	  -o build/tir_asan_out.exr --scale 0.5 --filter lanczos3 \
	  --antiring 1 --clamp-min 0 --stats
	@echo "  error path (save failure) must not leak"
	@ASAN_OPTIONS=detect_leaks=1:exitcode=99 ./build/tir_resize_asan \
	  data/asakusa.exr -o /nonexistent_dir_zzz/out.exr --scale 0.5; \
	  rc=$$?; if [ $$rc = 99 ]; then echo "  FAIL: leak on error path"; \
	  exit 1; fi; echo "  error path clean (exit $$rc)"
	@echo "resize CLI ASan: OK"

# Coverage-guided libFuzzer harness for the resize library (threads enabled so
# the banded whole-image path is fuzzed too). Needs clang.
resize-fuzz: tools/resize/tests/tir_fuzz.c | build
	clang $(V3_CSTD) $(TIR_INC) -DTIR_ENABLE_THREADS -pthread -O1 -g -w \
	  -fsanitize=fuzzer,address,undefined \
	  tools/resize/tests/tir_fuzz.c $(TIR_SRC) -lm -o build/resize_fuzz -ffp-contract=off
	@echo "built build/resize_fuzz"
	@echo "  run: mkdir -p build/corpus_resize && cp tools/resize/tests/corpus/* \\"
	@echo "       build/corpus_resize/ && ./build/resize_fuzz -max_total_time=300 \\"
	@echo "       build/corpus_resize tools/resize/tests/corpus"

# Deterministic replay under ASan+UBSan (no libFuzzer; CI gate). First replays
# the committed seed corpus, then runs 8000 generated pseudo-random inputs.
resize-fuzz-corpus: tools/resize/tests/tir_fuzz.c | build
	$(CC) $(V3_CSTD) -Wall -Wextra $(TIR_INC) -DTIR_ENABLE_THREADS -pthread \
	  -O1 -g $(SAN) -DTIR_FUZZ_STANDALONE \
	  tools/resize/tests/tir_fuzz.c $(TIR_SRC) -lm -o build/resize_fuzz_replay -ffp-contract=off
	ASAN_OPTIONS=detect_leaks=0 ./build/resize_fuzz_replay \
	  tools/resize/tests/corpus/*
	ASAN_OPTIONS=detect_leaks=0 ./build/resize_fuzz_replay

# Cross-build for AArch64 (NEON kernels) and run under qemu.
resize-arm-test: | build
	$(ARM_CC) -static -march=armv8-a $(V3_CSTD) -Wall -Wextra $(TIR_INC) -O2 \
	  tools/resize/tests/tir_test.c $(TIR_SRC) -lm -o build/tir_test_arm -ffp-contract=off
	$(ARM_QEMU) ./build/tir_test_arm

# Same, with the SVE unit enabled and qemu exposing SVE (256-bit vectors).
resize-sve-test: | build
	$(ARM_CC) -static -march=armv8-a+sve $(V3_CSTD) -Wall -Wextra $(TIR_INC) -O2 \
	  -c tools/resize/src/tir_kernels_sve.c -o build/tir-sve-kernels-arm.o
	$(ARM_CC) -static -march=armv8-a $(V3_CSTD) -Wall -Wextra $(TIR_INC) -O2 \
	  tools/resize/tests/tir_test.c \
	  $(filter-out tools/resize/src/tir_kernels_sve.c,$(TIR_SRC)) -ffp-contract=off \
	  build/tir-sve-kernels-arm.o -lm -o build/tir_test_sve
	$(ARM_QEMU) -cpu max,sve=on,sve256=on ./build/tir_test_sve

clean:
	rm -rf build $(PARSE_HARNESS)

help:
	@echo "make        - pure-C11 v3 library (build/libtinyexr3.a)"
	@echo "make lib    - pure-C11 v3 library (build/libtinyexr3.a)"
	@echo "make test-c - run pure-C11 v3 reader unit test (ASan+UBSan)"
	@echo "make test-c-threads - unit tests with multithreading (THREADS=1)"
	@echo "make test-c-tsan - threaded unit tests under ThreadSanitizer"
	@echo "make c11-gate - strict C11 -Werror compile of all src/*.c"
	@echo "Safe C (safe-c-project/safe-c; SAFE_C_DIR=/mnt/data/local/safe-c-linux-x86_64):"
	@echo "  make safe-c-clang-gate   strict C11 -Werror with safe-c toolchain clang (no source changes)"
	@echo "  make safe-c-clang-lib    build libtinyexr3.a with safe-c toolchain clang"
	@echo "  make safe-c-check        strict safecc -fsafe-c -fsyntax-only on SAFE_C_FILES_V3 (ratchet)"
	@echo "  make safe-c-report       non-gating per-file safe-c finding counts over all sources"
	@echo "  make safe-c-abi-check    strict and plain-C objects agree on struct layouts and prototypes"
	@echo "  make tocio-safe-c-lib    build libtocio-safec.a (ratchet strict, rest plain Safe C clang)"
	@echo "  make tocio-safe-c-test   run the tocio unit suite against libtocio-safec.a"
	@echo "  make texcomp-safe-c-lib  build libtexcomp-safec.a using Safe C for the current ratchet"
	@echo "  make texcomp-safe-c-test run the texcomp unit suite against the mixed archive"
	@echo "  make tir-safe-c-check    strict Safe C check over the tools/resize ratchet"
	@echo "  make tir-safe-c-lib      build libtir-safec.a using Safe C for the current ratchet"
	@echo "  make tir-safe-c-test     run the tir unit suite against the mixed archive"
	@echo "  make tir-neon-safe-c-check cross-check the NEON kernels with safecc --target=aarch64"
	@echo "  make safe-c-neon-check  cross-check the v3 NEON files with safecc --target=aarch64"
	@echo "  make tocio-neon-safe-c-check cross-check the tocio NEON/arm64 files with safecc --target=aarch64"
	@echo "  make texcomp-neon-safe-c-check cross-check the texcomp NEON sections with safecc --target=aarch64"
	@echo "  make safe-c              safe-c-clang-gate + safe-c-clang-lib + safe-c-check"
	@echo "make lean-check - build Lean 4 + mathlib formalization of the OpenEXR format (lean/)"
	@echo "make lean-diff - differential structural check: Lean model vs tinyexr v3 + corpus"
	@echo "make lean-gen  - generate valid structural EXR files with the Lean exrgen tool"
	@echo "make lean-gen-update - regenerate test/unit/regression/leangen-*.exr"
	@echo "make lean-gen-check  - fail if the committed Lean fixtures are stale"
	@echo "make codec-diff - differential codec test: Lean vs v3 PXR24/B44/RLE/ZIP/PIZ"
	@echo "make bench  - codec/SIMD throughput benchmark (incl. HTJ2K SIMD tiers)"
	@echo "make tools-test - run all self-contained tool gates (texcomp/resize/texpipe/envmap)"
	@echo "make tools-test-all - tools-test + astcenc conformance cross-checks (needs C++)"
	@echo "make texcomp - build tools/texcomp BC7 CLI (build/texcomp/texcomp)"
	@echo "make texcomp-c11-gate - strict C11 -Werror compile of texcomp"
	@echo "make texcomp-test - run texcomp unit tests (ASan+UBSan)"
	@echo "make texcomp-bench - run texcomp BC7 throughput benchmark"
	@echo "make texcomp-astc-psnr - ASTC encode/reference-decode PSNR table"
	@echo "make texcomp-arm - texcomp CLI with the vendored Arm astcenc backend (--encoder arm)"
	@echo "make texcomp-astc-arm-smoke - decode our ASTC output with Arm astcenc-native"
	@echo "make texcomp-astc-arm-gate - self-contained astcenc build + PSNR cross-check (CI gate)"
	@echo "make texcomp-basis-gate  - Basis Universal transcoder validation (cp basisu_transcoder to deps/basisu/)"
	@echo "make texpipe-three-ktx2-test - Three.js KTX2Loader browser interop (optional Node/Chrome deps)"
	@echo "make texcomp-wasm - Emscripten texcomp C API + Node CLI (scalar wasm)"
	@echo "make texcomp-wasm-simd - Emscripten texcomp C API + Node CLI (-msimd128)"
	@echo "make bench-compare - tinyexr-vs-OpenEXR codec comparison (needs OpenEXR build)"
	@echo "make bench-reload  - repeated-load ms/minor-faults (EXR_RELOAD_FIXTURE=file.exr)"
	@echo "make bench-reload-ab - same benchmark A/B against a baseline git revision"
	@echo "make fuzz   - build libFuzzer target (build/fuzz_v3)"
	@echo "make fuzz-corpus - replay regression corpus under ASan+UBSan+LSan"
	@echo "make fuzz-corpus-asan - replay corpus with LSan disabled for ptrace sandboxes"
	@echo "make parse-test - parse/load openexr-images corpus, classify PASS/XFAIL/FAIL"
	@echo "make examples-c - build native v3 example (build/exrinfo)"
	@echo "make wasm    - Emscripten WASM build of the v3 C API (build/exr_v3.mjs)"
	@echo "make freestanding-gate - link the full core without standard libraries and run archive smoke tests"
	@echo "make freestanding-lib - build the caller-allocated TinyEXR archive"
	@echo "make safe-c-freestanding-gate - validate the mixed Safe C and C11 archive"
	@echo "make arm-smoke - cross-build (aarch64) + run NEON SIMD smoke under qemu"
	@echo "make safe-c-jph-arm-smoke - cross-build strict Safe C HTJ2K + run under qemu"
	@echo "make host-smoke - build + run the SIMD smoke test natively"
	@echo "make resize-test - tools/resize (tir) unit tests, ASan+UBSan"
	@echo "make resize-bench - tir throughput vs exr_resize_float (STB=1 adds stb2)"
	@echo "make resize-cli - build/tir_resize EXR resize tool (see tools/resize/README.md)"
	@echo ""
	@echo "DEFLATE=auto|libdeflate|intree selects the ZIP/ZIPS/PXR24 zlib backend"
	@echo "  (default: auto = vendored libdeflate, faster on natural images; both"
	@echo "  codecs link, switch at runtime via exr_zlib_set_backend). intree =="
	@echo "  in-tree pure-C only. Run 'make clean' when changing. LIBDEFLATE=1 is a"
	@echo "  legacy alias for DEFLATE=libdeflate. freestanding/wasm stay in-tree."
	@echo "Add THREADS=1 to any target for C11-threads parallel encode/decode"
	@echo "  (default: single-threaded). Set count via exr_set_num_threads()."

.PHONY: tocio-aces2-gamut-diff
tocio-aces2-gamut-diff: | build
	mkdir -p build/gamut-probe
	cat sandbox/tocio/src/toc_aces2.c test/v3/aces2_gamut_probe.c > build/gamut-probe/aces.c
	$(CC) -std=c11 -O1 -ffp-contract=off $(TOC_INC) build/gamut-probe/aces.c $(filter-out sandbox/tocio/src/toc_aces2.c,$(TOC_SRC)) -lm -ldl -o build/gamut-probe/gen
	./build/gamut-probe/gen > build/gamut-probe/vectors.txt
	cd lean && $(LAKE) build aces2gamutcheck
	./lean/.lake/build/bin/aces2gamutcheck build/gamut-probe/vectors.txt

.PHONY: tocio-aces2-reach-sweep
tocio-aces2-reach-sweep: | build
	mkdir -p build/gamut-probe
	cat sandbox/tocio/src/toc_aces2.c test/v3/aces2_reach_sweep.c > build/gamut-probe/reach.c
	$(CC) -std=c11 -O1 -ffp-contract=off $(TOC_INC) build/gamut-probe/reach.c $(filter-out sandbox/tocio/src/toc_aces2.c,$(TOC_SRC)) -lm -ldl -o build/gamut-probe/reach
	./build/gamut-probe/reach > build/gamut-probe/reach-sweep.txt
	cd lean && $(LAKE) build aces2reachsweep
	./lean/.lake/build/bin/aces2reachsweep build/gamut-probe/reach-sweep.txt

.PHONY: tocio-walk-budget-test
tocio-walk-budget-test: | build
	mkdir -p build/walk-budget
	cat sandbox/tocio/src/toc_processor.c test/v3/toc_walk_budget_probe.c > build/walk-budget/processor.c
	$(CC) -std=c11 -O1 -ffp-contract=off $(TOC_INC) build/walk-budget/processor.c $(filter-out sandbox/tocio/src/toc_processor.c,$(TOC_SRC)) -lm -ldl -o build/walk-budget/check
	./build/walk-budget/check
	cd lean && $(LAKE) build tociowalkbudgetcheck
	./lean/.lake/build/bin/tociowalkbudgetcheck

.PHONY: f64-narrow-diff
f64-narrow-diff: | build
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -ffp-contract=off test/v3/f64_narrow_vectors.c -o build/f64_narrow_vectors
	./build/f64_narrow_vectors build/lean-gen/f64_narrow_vectors.txt
	cd lean && $(LAKE) build f64narrowcheck
	./lean/.lake/build/bin/f64narrowcheck build/lean-gen/f64_narrow_vectors.txt

.PHONY: f64-exp-poly-diff
f64-exp-poly-diff: | build
	mkdir -p build/lean-gen
	$(CC) -std=c11 -Wall -Wextra -Werror -O2 -ffp-contract=off -Ideps/math test/v3/f64_exp_poly_vectors.c -o build/f64_exp_poly_vectors
	./build/f64_exp_poly_vectors build/lean-gen/f64_exp_poly_vectors.txt
	cd lean && $(LAKE) build f64exppolycheck
	./lean/.lake/build/bin/f64exppolycheck build/lean-gen/f64_exp_poly_vectors.txt
