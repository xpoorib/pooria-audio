# POORIA Audio: links the pinned, unmodified POORIA compiler and VM with the
# audio runtime and embeds modules/*.por next to the standard library.
#   make            the pooria-audio program
#   make test       everything that runs without sound hardware
#   make help       the other targets
CC      ?= gcc
PYTHON  ?= python3
CFLAGS  ?= -O2 -g
VERSION := $(shell cat VERSION)
TP      := third_party
POR     := $(TP)/pooria-language
B       := build
UNAME   := $(shell uname -s 2>/dev/null)
INC     := -Iruntime -I$(POR)/src -isystem $(TP)/miniaudio -isystem $(TP)/kissfft -isystem $(TP)/kissfft/tools -isystem $(TP)/portmidi/pm_common -isystem $(TP)/portmidi/porttime
DEF     := -DPAU_VERSION=\"$(VERSION)\"
LIBS    := -lm -lpthread

ifneq (,$(filter Windows_NT,$(OS))$(findstring _NT,$(UNAME)))
EXE  := .exe
LIBS += -static -Wl,--stack,33554432 -lws2_32 -lwinmm -lole32 -lshell32
MIDI := pm_win/pmwin pm_win/pmwinmm porttime/ptwinmm
else ifeq ($(UNAME),Darwin)
LIBS += -framework CoreFoundation -framework CoreAudio -framework AudioToolbox -framework CoreMIDI -framework CoreServices
MIDI := pm_mac/pmmac pm_mac/pmmacosxcm porttime/ptmacosx_mach
else
LIBS += -ldl
INC  += -isystem $(TP)/alsa-lib/gen
MIDI := pm_linux/pmlinux pm_linux/pmlinuxalsa porttime/ptlinux
PM   := -DPMALSA -include runtime/pau_alsa.h
endif
MIDI += pm_common/portmidi pm_common/pmutil

BIN   := pooria-audio$(EXE)
CORE  := common source lexer type parser sema codegen lower bc format verify value gc vm compile disasm cmd_test fmt net binio \
         repl fs sha256 json semver manifest lockfile zip http registry resolver pkgman publish cmd_pkg natives cli stdlib_gen
ENG   := pau_dsp pau_synth pau_engine pau_clip pau_io pau_midi pau_guard
ENGO  := $(ENG:%=$(B)/%.o) $(MIDI:%=$(B)/pm/%.o)
RTO   := $(ENGO) $(B)/pau_natives.o $(B)/kiss_fft.o $(B)/kiss_fftr.o
OBJ   := $(CORE:%=$(B)/por_%.o) $(RTO) $(B)/pau_link.o $(B)/main.o
STAMP := $(TP)/.stamp

.PHONY: all runtime test native-test check docs docs-check bench asan tsan clean install help
all: $(BIN)
help:
	@echo "all test native-test check docs docs-check bench asan tsan install clean runtime"

$(STAMP): scripts/fetch-deps.py
	$(PYTHON) scripts/fetch-deps.py
	@touch $@

$(B)/stdlib_gen.c: $(STAMP) $(wildcard modules/*.por)
	@rm -rf $(B)/lib && mkdir -p $(B)/lib
	@cp $(POR)/lib/*.por $(TP)/pooria-ai/src/AI.por modules/*.por $(B)/lib/
	$(PYTHON) $(POR)/tools/embed.py $(B)/lib $@
$(B)/por_stdlib_gen.o: $(B)/stdlib_gen.c
	$(CC) $(CFLAGS) -w -std=c11 -I$(POR)/src -c $< -o $@
$(B)/por_natives.o: FLAGS := -Dnative_find=por_core_native_find
$(B)/por_cli.o: FLAGS := -Dmain=por_cli_main
ifneq (,$(EXE))
$(B)/por_http.o $(B)/por_publish.o: FLAGS := -include runtime/pau_spawn.h
$(B)/por_http.o $(B)/por_publish.o: runtime/pau_spawn.h
endif
$(B)/por_%.o: $(STAMP)
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -w -std=c11 -I$(POR)/src $(FLAGS) -c $(POR)/src/$*.c -o $@

# Only the mixer needs to be fast: -O3 lets the compiler vectorize its loops.
$(B)/pau_dsp.o $(B)/pau_engine.o $(B)/pau_synth.o: FLAGS := $(if $(findstring -O2,$(CFLAGS)),-O3)
$(B)/pau_%.o: runtime/pau_%.c runtime/pau.h runtime/pau_alsa.h runtime/pau_natives.h VERSION $(STAMP)
	@mkdir -p $(B)
	$(CC) $(CFLAGS) $(FLAGS) -Wall -Wextra -std=c11 $(INC) $(DEF) -c $< -o $@
$(B)/kiss_%.o: $(STAMP)
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -w $(INC) -c $(firstword $(wildcard $(TP)/kissfft/kiss_$*.c $(TP)/kissfft/tools/kiss_$*.c)) -o $@
$(B)/pm/%.o: $(STAMP) runtime/pau_alsa.h
	@mkdir -p $(@D)
	$(CC) $(CFLAGS) -w $(INC) $(PM) -c $(TP)/portmidi/$*.c -o $@
$(B)/main.o: cli/main.c runtime/pau.h runtime/pau_natives.h VERSION $(STAMP)
	@mkdir -p $(B)
	$(CC) $(CFLAGS) -Wall -Wextra -std=c11 $(INC) $(DEF) -c $< -o $@

$(BIN): $(OBJ)
	$(CC) $(CFLAGS) -o $@ $(OBJ) $(LIBS) $(LDFLAGS)

# What other POORIA programs link to get the audio modules (integrations/).
runtime: $(B)/libpooria-audio.a
$(B)/libpooria-audio.a: $(RTO)
	rm -f $@
	$(AR) rcs $@ $(RTO)

# The test includes pau_io.c to reach the capture callback.
$(B)/rt_test$(EXE): tests/native/rt_test.c $(ENGO)
	$(CC) $(CFLAGS) -Wall -Wextra -std=c11 $(INC) $(DEF) -o $@ $< $(filter-out %/pau_io.o,$(ENGO)) $(LIBS) $(LDFLAGS)
$(B)/bench$(EXE): bench/bench.c $(ENGO)
	$(CC) $(CFLAGS) -Wall -Wextra -std=c11 $(INC) $(DEF) -o $@ $< $(ENGO) $(LIBS) $(LDFLAGS)

native-test: $(B)/rt_test$(EXE)
	./$(B)/rt_test$(EXE)
test: $(BIN) native-test
	$(PYTHON) tests/run.py
bench: $(B)/bench$(EXE)
	./$(B)/bench$(EXE)

check: $(BIN)
	@for f in modules/*.por examples/*.por; do ./$(BIN) check $$f >/dev/null || exit 1; done; echo "all modules and examples compile"
docs: $(BIN)
	$(PYTHON) scripts/gen-api.py
docs-check: $(BIN)
	$(PYTHON) scripts/gen-api.py --check

SAN = $(MAKE) B=build/$(1) BIN=build/$(1)/pooria-audio$(EXE) CFLAGS="-O1 -g -fsanitize=$(2) -fno-omit-frame-pointer"
asan:
	$(call SAN,asan,address$(comma)undefined) build/asan/pooria-audio$(EXE) build/asan/rt_test$(EXE)
	UBSAN_OPTIONS=halt_on_error=1 ASAN_OPTIONS=detect_leaks=0 build/asan/rt_test$(EXE)
	UBSAN_OPTIONS=halt_on_error=1 ASAN_OPTIONS=detect_leaks=0 $(PYTHON) tests/run.py build/asan/pooria-audio$(EXE)
tsan:
	$(call SAN,tsan,thread) build/tsan/rt_test$(EXE)
	TSAN_OPTIONS=halt_on_error=1 build/tsan/rt_test$(EXE)
comma := ,

install: $(BIN)
	install -d $(DESTDIR)$(or $(PREFIX),/usr/local)/bin
	install -m 755 $(BIN) $(DESTDIR)$(or $(PREFIX),/usr/local)/bin/
clean:
	rm -rf build $(BIN)
