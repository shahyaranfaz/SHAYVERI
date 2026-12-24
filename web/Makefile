# Builds the engine for the website as single-threaded WebAssembly.
# Needs Emscripten 4.0.2 or later (em++ on PATH). See README.md.

EMCC ?= emcc
EMXX ?= em++
NODE ?= node

ROOT := ..
OBJ_DIR := $(ROOT)/build/web

ENGINE_SRC := \
	attacks \
	board \
	fen \
	make \
	move_gen \
	move_io \
	nnue \
	nnue_avx2 \
	nnue_update \
	opening_book \
	search \
	see \
	tablebase \
	tt \
	zobrist

OBJ := $(ENGINE_SRC:%=$(OBJ_DIR)/%.o) $(OBJ_DIR)/tbprobe.o $(OBJ_DIR)/web_engine.o

# Emscripten turns the AVX2 intrinsics into pairs of 128-bit WebAssembly ones.
FLAGS := -O3 -DNDEBUG -flto -msimd128 -mavx2 -include engine/wasm_compat.h
INCLUDES := -I$(ROOT)/include -I$(ROOT)/external/fathom/src
CXXFLAGS := -std=c++20 -fno-rtti -Wall -Wextra $(FLAGS) $(INCLUDES)
CFLAGS := -std=gnu11 $(FLAGS) $(INCLUDES)

LDFLAGS := \
	-O3 -flto -msimd128 \
	-sMODULARIZE=1 \
	-sEXPORT_NAME=createShayveri \
	-sENVIRONMENT=worker,node \
	-sFORCE_FILESYSTEM=1 \
	-sALLOW_MEMORY_GROWTH=1 \
	-sINITIAL_MEMORY=100MB \
	-sSTACK_SIZE=8MB \
	-sEXPORTED_RUNTIME_METHODS=FS,ccall,HEAPU8,HEAPF32

all: shayveri.js net.js

$(OBJ_DIR):
	mkdir -p $@

$(OBJ_DIR)/%.o: $(ROOT)/src/%.cpp $(wildcard $(ROOT)/include/*.h) engine/wasm_compat.h Makefile | $(OBJ_DIR)
	$(EMXX) $(CXXFLAGS) -c $< -o $@

$(OBJ_DIR)/tbprobe.o: $(ROOT)/external/fathom/src/tbprobe.c Makefile | $(OBJ_DIR)
	$(EMCC) $(CFLAGS) -c $< -o $@

$(OBJ_DIR)/web_engine.o: engine/web_engine.cpp $(wildcard $(ROOT)/include/*.h) engine/wasm_compat.h Makefile | $(OBJ_DIR)
	$(EMXX) $(CXXFLAGS) -c $< -o $@

shayveri.js: $(OBJ)
	$(EMXX) $(LDFLAGS) $(OBJ) -o $@

# Which network the worker downloads, taken from the root Makefile.
net.js: shayveri.js describe.js $(ROOT)/Makefile $(wildcard $(ROOT)/*.nnue)
	$(NODE) describe.js > $@

test: all
	$(NODE) test.js

clean:
	rm -f shayveri.js shayveri.wasm net.js
	rm -rf $(OBJ_DIR)

.PHONY: all test clean
