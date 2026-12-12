# nanozstd - minimal Zstandard frame codec for OpenEXR.
#
# Copyright (c) 2026 Syoyo Fujita and TinyEXR authors
# SPDX-License-Identifier: BSD-3-Clause

CC ?= cc
AR ?= ar
CFLAGS ?= -O2 -g -std=c11 -Wall -Wextra -Werror
LDFLAGS ?=

BUILD := build
LIB_SRCS := src/nanozstd_decode.c src/nanozstd_encode.c src/nanozstd_exr.c
LIB_OBJS := $(LIB_SRCS:src/%.c=$(BUILD)/%.o)
HEADERS := nanozstd.h nanozstd_exr.h src/nanozstd_internal.h

all: $(BUILD)/libnanozstd.a

$(BUILD):
	mkdir -p $(BUILD)

$(BUILD)/%.o: src/%.c $(HEADERS) | $(BUILD)
	$(CC) $(CFLAGS) -I. -Isrc -c $< -o $@

$(BUILD)/libnanozstd.a: $(LIB_OBJS)
	$(AR) rcs $@ $^

$(BUILD)/test_nanozstd: test/test_nanozstd.c $(BUILD)/libnanozstd.a | $(BUILD)
	$(CC) $(CFLAGS) -I. $< $(BUILD)/libnanozstd.a -lzstd -o $@

$(BUILD)/test_exr: test/test_exr.c $(BUILD)/libnanozstd.a | $(BUILD)
	$(CC) $(CFLAGS) -I. $< $(BUILD)/libnanozstd.a -lzstd -o $@

test: $(BUILD)/test_nanozstd
	./$(BUILD)/test_nanozstd

test-exr: $(BUILD)/test_exr
	./$(BUILD)/test_exr

# Strict C11 syntax gate over the library sources.
c11-gate:
	@for f in $(LIB_SRCS); do \
	  echo "C11 $$f"; \
	  $(CC) -std=c11 -pedantic -Wall -Wextra -Werror -I. -Isrc -fsyntax-only $$f || exit 1; \
	done
	@echo "c11-gate: OK"

# The codec must not depend on libc or libm: compile freestanding and check
# that no external symbol is required.
freestanding-gate:
	@mkdir -p $(BUILD)/freestanding
	@for f in $(LIB_SRCS); do \
	  o=$(BUILD)/freestanding/$$(basename $$f .c).o; \
	  $(CC) -O2 -std=c11 -ffreestanding -fno-builtin -fno-stack-protector \
	    -I. -Isrc -c $$f -o $$o || exit 1; \
	  if nm -u $$o | awk '{print $$NF}' | grep -vE '^(nanozstd_|nz_)' | grep .; then \
	    echo "freestanding-gate: $$f needs external symbols"; exit 1; \
	  fi; \
	done
	@echo "freestanding-gate: OK"

# Lean 4 model of the decoder (standalone package, no Mathlib).
lean-check:
	cd lean && lake build

# Differential vectors: Lean decoder model vs libzstd / C encoder frames.
lean-diff:
	cd lean && lake exe nzcheck

$(BUILD)/gen_vectors: test/gen_vectors.c $(BUILD)/libnanozstd.a | $(BUILD)
	$(CC) $(CFLAGS) -I. $< $(BUILD)/libnanozstd.a -lzstd -o $@

# Regenerate the Lean vector file from the C harness.
lean-vectors: $(BUILD)/gen_vectors
	./$(BUILD)/gen_vectors lean/NanoZstd/Vectors.lean

clean:
	rm -rf $(BUILD)

.PHONY: all test test-exr c11-gate freestanding-gate lean-check lean-diff lean-vectors clean
