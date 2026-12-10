# ReSettlered IV: Die Siedler IV Gold recompilation.
#
#   make GAME=/path/to/settlers4    translate the modules of that copy and build
#   make run GAME=/path/to/settlers4
#
# GAME is the game's install folder (the one holding Exe/, Gfx/, Snd/, ...).
# Nothing from it is part of this repository. Paths with spaces do not work
# with make: point a junction or symlink without spaces at the game (orig/).
#
# config/modules.json lists the modules to translate. The binary holds the
# code of exactly those files; the runtime refuses others (sha256).

GAME ?= orig

# All cores unless -j is given: the generated code is hundreds of large
# files, and one at a time takes many times as long. GNU Make 4.4 honours
# this; older versions ignore it and need -j on the command line.
ifeq ($(filter -j%,$(MAKEFLAGS)),)
MAKEFLAGS += -j$(shell nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 1)
endif
GEN ?= gen
BUILD ?= build
BIN := $(BUILD)/resettlered4

CC ?= cc
OPT ?= -O2
# Generated code: tens of thousands of functions, so a lighter optimisation
# keeps the build time sane.
GEN_OPT ?= -O1
CFLAGS ?= -g
CFLAGS += -std=gnu11 -fno-strict-aliasing -fwrapv -MMD -MP
WARN := -Wall -Wextra -Wno-unused-parameter
GEN_WARN := -w

ifneq ($(findstring mingw,$(shell $(CC) -dumpmachine 2>/dev/null)),)
WINDOWS := 1
EXE := .exe
# C99 printf (%zu) instead of msvcrt's
CFLAGS += -D__USE_MINGW_ANSI_STDIO=1
BIN := $(BIN).exe
endif

# ---- recompiler ----
RECOMP := $(BUILD)/recomp/recomp$(EXE)
RC_SRCS := $(wildcard recomp/*.c) common/pe.c common/sha256.c
RC_OBJS := $(RC_SRCS:%.c=$(BUILD)/rc/%.o)
CS_SRCS := $(wildcard third_party/capstone/*.c third_party/capstone/arch/X86/*.c)
CS_OBJS := $(patsubst %.c,$(BUILD)/%.o,$(CS_SRCS))
CS_FLAGS := -DCAPSTONE_HAS_X86 -DCAPSTONE_USE_SYS_DYN_MEM -Ithird_party/capstone/include

# ---- runtime ----
# SDL3 from pkg-config (MSYS2: mingw-w64-ucrt-x86_64-sdl3; Linux: the
# distribution's SDL3 development package). Systems with a read-only /usr
# (Fedora Atomic and similar) often have only the runtime library: then
# the bundled headers and that library do, as long as the library is 3.4.20
# or newer (the bundled 3.4.22 headers declare nothing 3.4.20 lacks).
SDL_CFLAGS := $(shell pkg-config --cflags sdl3 2>/dev/null)
SDL_LIBS := $(shell pkg-config --libs sdl3 2>/dev/null)
ifeq ($(strip $(SDL_LIBS)),)
SDL_SO := $(if $(WINDOWS),,$(firstword $(wildcard /usr/lib64/libSDL3.so.0 \
    /usr/lib/x86_64-linux-gnu/libSDL3.so.0 /usr/lib/aarch64-linux-gnu/libSDL3.so.0 \
    /usr/lib/libSDL3.so.0)))
ifeq ($(SDL_SO),)
$(error SDL3 not found: pkg-config has no sdl3 and no libSDL3.so.0 is installed)
endif
SDL_CFLAGS := -Ithird_party/SDL3/include
SDL_LIBS := $(SDL_SO)
endif
RT_SRCS := $(wildcard runtime/*.c runtime/win32/*.c) common/pe.c common/sha256.c
ifdef WINDOWS
RT_SRCS := $(filter-out runtime/host_posix.c,$(RT_SRCS))
LIBS := $(SDL_LIBS)
# Next to the program, where Windows looks first, with the MSYS2 DLLs SDL3
# imports (objdump -p): found through PATH instead, another libiconv (Git's,
# say) garbled the command lines SDL builds for child processes.
SDL_BIN := $(shell pkg-config --variable=prefix sdl3 2>/dev/null)/bin
SDL_DLL := $(BUILD)/SDL3.dll $(BUILD)/libiconv-2.dll
SDL_DLL_SRC := $(wildcard $(SDL_BIN)/SDL3.dll $(SDL_BIN)/libiconv-2.dll)
else
RT_SRCS := $(filter-out runtime/host_win32.c,$(RT_SRCS))
LIBS := $(SDL_LIBS) -lm -lpthread
endif
# module_static.c links gen/ in; module_tcc.c compiles it with TinyCC at
# start (make tcc)
# the launcher window belongs to the program for players (make tcc); both builds show
# its Patches page from the game's main menu
RT_SRCS := $(filter-out runtime/module_tcc.c,$(RT_SRCS))

# Patches on top of the game (switchable, runtime/patchlist.h), with the
# address table of the supported version on the include path
PATCH_SRCS := $(wildcard patches/s4/*.c)
PATCH_CFLAGS := -Ipatches/s4/gog
RT_SRCS += $(PATCH_SRCS)
RT_OBJS := $(RT_SRCS:%.c=$(BUILD)/rt/%.o)
# the decoders runtime/inno.c unpacks GOG's offline installer with
RT_OBJS += $(patsubst %.c,$(BUILD)/%.o,third_party/lzma/LzmaDec.c $(wildcard third_party/tinf/*.c))
RT_CFLAGS := -Iruntime -Icommon -Ithird_party/stb

# Fonts built into the program: Liberation Sans stands in for Arial (GDI)
BIN2C := $(BUILD)/tools/bin2c$(EXE)
FONTS := third_party/liberation-fonts/LiberationSans-Regular.ttf third_party/liberation-fonts/LiberationSans-Bold.ttf     third_party/cinzel/Cinzel-Black.ttf
FONT_OBJ := $(BUILD)/fonts.o

# The window icon: the pictures tools/logo.py drew, as C data in the
# program; on Windows also the program's icon in Explorer
PNGTOC := $(BUILD)/tools/pngtoc$(EXE)
ICON_PNGS := $(wildcard assets/icon-*.png)
ICON_OBJ := $(BUILD)/icon.o
ifdef WINDOWS
RC_OBJ := $(BUILD)/resettlered4-rc.o
endif

GEN_SRCS := $(wildcard $(GEN)/*.c $(GEN)/hot/code_*.c)
GEN_OBJS := $(GEN_SRCS:$(GEN)/%.c=$(BUILD)/gen/%.o)
GEN_STAMP := $(GEN)/.stamp

# The git revision, shown by the launcher and written into gen/source.txt;
# "+" marks changes not committed. version.h changes only with the text.
REV := $(shell git rev-parse --short HEAD 2>/dev/null)
REV := $(if $(REV),$(REV)$(if $(shell git status --porcelain --untracked-files=no 2>/dev/null),+),dev)
REV_TIME := $(or $(shell git log -1 --format=%ct 2>/dev/null),0)
# Release builds show the tagged version while rt_revision stays the bare
# short SHA used by the updater and generated-code invalidation.
TAG := $(if $(findstring +,$(REV)),,$(shell git describe --tags --exact-match --match 'v[0-9]*' HEAD 2>/dev/null))
SHOWN := $(if $(TAG),$(TAG) ($(REV)),$(REV))
VERSION_H := $(BUILD)/version.h

.PHONY: all recomp run clean clean-gen tcc shaders dist test test-vfs test-json test-sha256 inno-fuzz inno-fuzz-smoke FORCE
all: $(RECOMP)
	@$(MAKE) --no-print-directory $(GEN_STAMP)
	@$(MAKE) --no-print-directory $(BIN) $(SDL_DLL)

FORCE:

$(VERSION_H): FORCE
	@mkdir -p $(dir $@)
	@printf '#define S4R_REVISION "%s"\n#define S4R_SHOWN "%s"\n#define S4R_REVISION_TIME %sLL\n' '$(REV)' '$(SHOWN)' '$(REV_TIME)' > $@.tmp
	@cmp -s $@.tmp $@ && rm $@.tmp || mv $@.tmp $@

$(BUILD)/rt/runtime/version.o: $(VERSION_H)
$(BUILD)/rt/runtime/version.o: RT_CFLAGS += -I$(BUILD)

recomp: $(RECOMP)

# The recompiler reads the game; a change to its sources or a config means
# new code. The binary itself is only order-only: after make clean it is
# rebuilt from the same sources and would produce the same files, so a
# regeneration (minutes) would buy nothing.
$(GEN_STAMP): $(RC_SRCS) $(CS_SRCS) $(wildcard recomp/*.h common/*.h) $(wildcard config/*.json) | $(RECOMP)
	$(RECOMP) $(GAME) $(GEN) config
	@touch $@

$(RECOMP): $(RC_OBJS) $(CS_OBJS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -o $@ $^

$(BUILD)/rc/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(OPT) $(CFLAGS) $(WARN) $(CS_FLAGS) -c -o $@ $<

$(BUILD)/third_party/%.o: third_party/%.c
	@mkdir -p $(dir $@)
	$(CC) $(OPT) $(CFLAGS) -w $(CS_FLAGS) -Ithird_party/capstone -c -o $@ $<

$(BIN2C): tools/bin2c.c
	@mkdir -p $(dir $@)
	$(CC) $(OPT) $(CFLAGS) -o $@ $<

$(BUILD)/fonts.c: $(BIN2C) $(FONTS)
	$(BIN2C) font_sans_regular third_party/liberation-fonts/LiberationSans-Regular.ttf > $@.tmp
	$(BIN2C) font_sans_bold third_party/liberation-fonts/LiberationSans-Bold.ttf >> $@.tmp
	$(BIN2C) font_cinzel third_party/cinzel/Cinzel-Black.ttf >> $@.tmp
	mv $@.tmp $@

$(FONT_OBJ): $(BUILD)/fonts.c
	$(CC) $(OPT) -c -o $@ $<

$(PNGTOC): tools/pngtoc.c
	@mkdir -p $(dir $@)
	$(CC) $(OPT) $(CFLAGS) -o $@ $<

$(BUILD)/icon.c: $(PNGTOC) $(ICON_PNGS)
	$(PNGTOC) $(ICON_PNGS) > $@.tmp
	mv $@.tmp $@

$(ICON_OBJ): $(BUILD)/icon.c
	$(CC) $(OPT) -Iruntime -c -o $@ $<

ifdef RC_OBJ
$(RC_OBJ): packaging/windows/resettlered4.rc assets/icon.ico
	windres $< -O coff -o $@
endif

# the launcher's code uses the recompiler's file search and JSON reader
$(BIN): $(RT_OBJS) $(GEN_OBJS) $(FONT_OBJ) $(ICON_OBJ) $(RC_OBJ) $(BUILD)/rc/recomp/util.o $(BUILD)/rc/recomp/json.o
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -o $@ $^ $(LIBS)

$(BUILD)/rt/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(OPT) $(CFLAGS) $(WARN) $(RT_CFLAGS) $(PATCH_CFLAGS) $(SDL_CFLAGS) -c -o $@ $<

# a text with other printf arguments than the English one stops the build
TEXTS_OK := $(BUILD)/texts.ok
$(TEXTS_OK): tools/check_texts.py runtime/launcher.h $(wildcard runtime/launcher_??.c)
	@mkdir -p $(dir $@)
	python tools/check_texts.py
	@touch $@
$(BUILD)/rt/runtime/launcher.o: $(TEXTS_OK)

ifdef SDL_DLL
$(BUILD)/%.dll: $(SDL_BIN)/%.dll
	@mkdir -p $(dir $@)
	cp $< $@
endif

# Through a temporary name: a build stopped with Ctrl+C on Windows can leave
# an empty object newer than its source, which make then takes as done and
# the link fails on missing functions.
$(BUILD)/gen/%.o: $(GEN)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(GEN_OPT) $(CFLAGS) $(GEN_WARN) $(RT_CFLAGS) -I$(GEN) -MF $(@:.o=.d) -MT $@ -c -o $@.tmp $<
	@mv $@.tmp $@

# The build that compiles gen/ and the patches with TinyCC when it starts
# (runtime/module_tcc.c): to measure TinyCC's code, and the base for a
# launcher. Its headers and helpers go to tcc/ next to it.
TCC_BIN := $(BUILD)/resettlered4-tcc$(EXE)
# The recompiler is linked in, so the program translates the player's copy
# itself (--translate); common/ comes with the runtime's objects.
RC_LIB_OBJS := $(filter-out $(BUILD)/rc/recomp/main.o $(BUILD)/rc/common/%,$(RC_OBJS))
TCC_OBJS := $(filter-out $(BUILD)/rt/runtime/module_static.o $(PATCH_SRCS:%.c=$(BUILD)/rt/%.o),$(RT_OBJS))     $(BUILD)/rt/runtime/module_tcc.o $(BUILD)/third_party/libtcc.o $(RC_LIB_OBJS) $(CS_OBJS)
TCC_DIR := $(BUILD)/tcc
TCC_STAMP := $(TCC_DIR)/.stamp
TCC_FILES := $(wildcard third_party/tinycc/include/*.h runtime/tcclibc/*.h runtime/*.h third_party/tinycc/lib/*.c     third_party/tinycc/lib/*.S patches/s4/*.c patches/s4/*/*.h config/*.json)

tcc: $(TCC_BIN) $(TCC_STAMP) $(SDL_DLL)

# the package for players of this system (tools/package.sh) in dist/; on Windows
# Inno Setup then makes the installer from it (packaging/windows/installer.iss)
VERSION ?= $(REV)
dist: tcc
	tools/package.sh $(VERSION) dist

# the hot module gcc builds from gen/hot/ links against the program's runtime
ifdef WINDOWS
TCC_LDFLAGS := -Wl,--export-all-symbols
else
TCC_LDFLAGS := -rdynamic
endif

$(TCC_BIN): $(TCC_OBJS) $(FONT_OBJ) $(ICON_OBJ) $(RC_OBJ)
	$(CC) $(CFLAGS) $(TCC_LDFLAGS) -o $@ $^ $(LIBS)

$(BUILD)/third_party/libtcc.o: third_party/tinycc/libtcc.c $(wildcard third_party/tinycc/*.[ch])
	@mkdir -p $(dir $@)
	$(CC) $(OPT) $(CFLAGS) -w -Ithird_party/tinycc -c -o $@ $<

$(TCC_STAMP): $(TCC_FILES)
	rm -rf $(TCC_DIR)
	mkdir -p $(TCC_DIR)/include $(TCC_DIR)/runtime $(TCC_DIR)/lib $(TCC_DIR)/patches $(TCC_DIR)/config
	cp config/*.json $(TCC_DIR)/config/
	cp third_party/tinycc/include/*.h runtime/tcclibc/*.h $(TCC_DIR)/include/
	cp runtime/*.h $(TCC_DIR)/runtime/
	cp third_party/tinycc/lib/*.c third_party/tinycc/lib/*.S $(TCC_DIR)/lib/
	cp -R patches/s4 $(TCC_DIR)/patches/
	touch $@

run: all
	$(BIN) -g $(GAME)

# Standalone host-side filesystem tests; no SDL or game installation required.
TEST_VFS := $(BUILD)/tests/vfs_copy_up
TEST_VFS_SYMLINK := $(BUILD)/tests/vfs_symlink
TEST_VFS_COPY_UP_FAULTS := $(BUILD)/tests/vfs_copy_up_faults
test-vfs: $(TEST_VFS) $(TEST_VFS_SYMLINK) $(TEST_VFS_COPY_UP_FAULTS)
	$(TEST_VFS)
	$(TEST_VFS_SYMLINK)
	$(TEST_VFS_COPY_UP_FAULTS)

$(TEST_VFS): tests/vfs_copy_up.c runtime/vfs.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(WARN) -o $@ $<

$(TEST_VFS_SYMLINK): tests/vfs_symlink.c runtime/vfs.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(WARN) -o $@ $<

$(TEST_VFS_COPY_UP_FAULTS): tests/vfs_copy_up_faults.c runtime/vfs.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(WARN) -o $@ $<

# Windows-only handle-relative VFS tests: no game or SDL dependency.
.PHONY: test-windows-vfs
ifeq ($(WINDOWS),1)
TEST_VFS_WINDOWS := $(BUILD)/tests/vfs_windows_reparse$(EXE)
test-windows-vfs: $(TEST_VFS_WINDOWS)
	$(TEST_VFS_WINDOWS)

$(TEST_VFS_WINDOWS): tests/vfs_windows_reparse.c runtime/vfs.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(WARN) -o $@ $<
else
test-windows-vfs:
	@echo "test-windows-vfs requires a MinGW-w64 compiler" >&2
	@exit 1
endif

# Strict JSON parser regression tests; independent of the runtime and SDL.
TEST_JSON := $(BUILD)/tests/json_parser
test: test-vfs test-json test-sha256 test-inno-paths
.PHONY: test-inno-paths
TEST_INNO_PATHS := $(BUILD)/tests/inno_paths
test-inno-paths: $(TEST_INNO_PATHS)
	$(TEST_INNO_PATHS)

$(TEST_INNO_PATHS): tests/inno_paths.c runtime/inno.c runtime/inno.h third_party/lzma/LzmaDec.c $(wildcard third_party/tinf/*.c)
	@mkdir -p $(dir $@)
	$(CC) $(filter-out -MMD -MP,$(CFLAGS)) $(WARN) $(SDL_CFLAGS) -DINNO_TESTING=1 -Iruntime -o $@ tests/inno_paths.c runtime/inno.c third_party/lzma/LzmaDec.c $(wildcard third_party/tinf/*.c) $(SDL_LIBS) -lm

test-json: $(TEST_JSON)
	$(TEST_JSON)

# Shared SHA-256 implementation and streaming file hashing tests.
TEST_SHA256 := $(BUILD)/tests/sha256
test-sha256: $(TEST_SHA256)
	$(TEST_SHA256)

$(TEST_SHA256): tests/sha256.c common/sha256.c common/sha256.h
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(WARN) -o $@ tests/sha256.c common/sha256.c

$(TEST_JSON): tests/json_parser.c recomp/json.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(WARN) -o $@ $<

# LibFuzzer target for the Inno Setup parser. Use a smaller per-input resource
# budget than the production unpacker; the harness never writes extracted files.
FUZZ_CC ?= clang
INNO_FUZZER := $(BUILD)/fuzz/inno_parser
INNO_FUZZ_FLAGS := -O1 -g -std=gnu11 -fno-omit-frame-pointer -fno-sanitize-recover=all
INNO_FUZZ_SANITIZERS := -fsanitize=fuzzer,address,undefined
INNO_FUZZ_LIMITS := -DMAX_PART=1048576u -DINNO_MAX_ENTRIES=2048u \
	-DINNO_MAX_GAME_FILES=2048u -DINNO_MAX_FUZZ_INPUT=4194304u \
	-DINNO_MAX_HEADER_STORED=1048576u -DINNO_MAX_HEADER_DECOMPRESSED=1048576u \
	-DINNO_MAX_TOTAL_HEADER_DECOMPRESSED=2097152u -DINNO_MAX_TOTAL_GAME_BYTES=4194304u \
	-DINNO_MAX_STRING=65536u
INNO_FUZZ_SRCS := tests/fuzz_inno.c runtime/inno.c third_party/lzma/LzmaDec.c $(wildcard third_party/tinf/*.c)

inno-fuzz: $(INNO_FUZZER)

inno-fuzz-smoke: $(INNO_FUZZER)
	python3 tests/make_inno_fuzz_corpus.py $(BUILD)/inno-corpus
	$(INNO_FUZZER) -max_total_time=20 -timeout=5 -rss_limit_mb=1024 \
		-max_len=4194304 -dict=tests/inno.dict -seed=20261209 \
		-print_final_stats=1 $(BUILD)/inno-corpus

# LibFuzzer target for the production JSON parser. The parser's own bounds
# remain authoritative; the harness caps individual test inputs at 1 MiB.
.PHONY: json-fuzz json-fuzz-smoke
JSON_FUZZER := $(BUILD)/fuzz/json_parser
JSON_FUZZ_FLAGS := -O1 -g -std=gnu11 -fno-omit-frame-pointer -fno-sanitize-recover=all
JSON_FUZZ_SANITIZERS := -fsanitize=fuzzer,address,undefined

json-fuzz: $(JSON_FUZZER)

json-fuzz-smoke: $(JSON_FUZZER)
	@mkdir -p $(BUILD)/json-corpus
	@printf '%s' '{"enabled":true,"items":[1,2,3],"label":"hello"}' > $(BUILD)/json-corpus/valid-object
	@printf '%s' '"\uD83D\uDE80"' > $(BUILD)/json-corpus/unicode-surrogate
	@printf '%s' '{"broken":[1,2,}' > $(BUILD)/json-corpus/trailing-comma
	@printf '%s' '"\uD800"' > $(BUILD)/json-corpus/unpaired-surrogate
	$(JSON_FUZZER) -max_total_time=20 -timeout=2 -rss_limit_mb=1024 \
		-max_len=1048576 -seed=20261209 -print_final_stats=1 $(BUILD)/json-corpus

$(JSON_FUZZER): tests/fuzz_json.c recomp/json.c recomp/recomp.h common/pe.h common/sha256.h
	@mkdir -p $(dir $@)
	$(FUZZ_CC) $(JSON_FUZZ_FLAGS) $(JSON_FUZZ_SANITIZERS) -Irecomp -Icommon -o $@ tests/fuzz_json.c recomp/json.c
$(INNO_FUZZER): $(INNO_FUZZ_SRCS) runtime/inno.h tests/inno.dict $(wildcard third_party/lzma/*.h) $(wildcard third_party/tinf/*.h)
	@mkdir -p $(dir $@)
	$(FUZZ_CC) $(INNO_FUZZ_FLAGS) $(INNO_FUZZ_SANITIZERS) $(INNO_FUZZ_LIMITS) \
		-DINNO_FUZZING=1 $(SDL_CFLAGS) -Iruntime -o $@ $(INNO_FUZZ_SRCS) $(SDL_LIBS) -lm


# the GPU shaders for every backend, into runtime/gpu_shaders.h (committed);
# needs glslc, spirv-cross and the Windows SDK's fxc
shaders:
	python tools/shaders.py

clean:
	rm -rf $(BUILD)

clean-gen:
	rm -rf $(GEN)

-include $(RC_OBJS:.o=.d) $(RT_OBJS:.o=.d) $(GEN_OBJS:.o=.d)
