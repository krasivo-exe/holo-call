CC      ?= gcc
AR      ?= ar
CFLAGS  ?= -O2 -Wall -Wextra -std=c11 -MMD -MP

CORE_CFLAGS := $(shell pkg-config --cflags cairo gio-2.0 glib-2.0)
CORE_LIBS   := $(shell pkg-config --libs cairo gio-2.0 glib-2.0) -lm
GTK_CFLAGS  := $(shell pkg-config --cflags gtk+-3.0)
GTK_LIBS    := $(shell pkg-config --libs gtk+-3.0) -lm

ifeq ($(OS),Windows_NT)
  EXE        := .exe
  HARDEN_CC  := -fstack-protector-strong -Wformat -Wformat-security
  HARDEN_LD  := -Wl,--nxcompat -Wl,--dynamicbase -Wl,--high-entropy-va
  WINFLAGS   := -mwindows
else
  EXE        :=
  HARDEN_CC  := -fstack-protector-strong -D_FORTIFY_SOURCE=2 -Wformat -Wformat-security -fPIE
  HARDEN_LD  := -pie -Wl,-z,relro,-z,now
  WINFLAGS   :=
endif

BUILD_DIR := build
TARGET    := holo_studio$(EXE)
CORE_LIB  := $(BUILD_DIR)/libholocore.a
CORE_TEST := $(BUILD_DIR)/test_core$(EXE)

CORE_SRCS := logo_studio/model.c \
             logo_studio/symbols.c \
             logo_studio/project_io.c \
             logo_studio/holo_render.c \
             logo_studio/svg_export.c \
             logo_studio/gif_encoder.c

UI_SRCS   := logo_studio/app.c \
             logo_studio/ui_palette.c \
             logo_studio/ui_pack_manager.c

CORE_OBJS := $(patsubst %.c,$(BUILD_DIR)/%.o,$(CORE_SRCS))
UI_OBJS   := $(patsubst %.c,$(BUILD_DIR)/%.o,$(UI_SRCS))
DEPS      := $(CORE_OBJS:.o=.d) $(UI_OBJS:.o=.d) $(BUILD_DIR)/tests/test_core.d

.PHONY: all clean test test-c asan bundle-win

all: $(TARGET)

$(BUILD_DIR)/logo_studio/%.o: logo_studio/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(HARDEN_CC) $(GTK_CFLAGS) -c $< -o $@

$(CORE_LIB): $(CORE_OBJS)
	$(AR) rcs $@ $^

$(TARGET): $(UI_OBJS) $(CORE_LIB)
	$(CC) $(UI_OBJS) $(CORE_LIB) -o $@ $(GTK_LIBS) $(HARDEN_LD) $(WINFLAGS)

$(BUILD_DIR)/tests/test_core.o: tests/test_core.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(HARDEN_CC) $(CORE_CFLAGS) -Ilogo_studio -c $< -o $@

$(CORE_TEST): $(BUILD_DIR)/tests/test_core.o $(CORE_LIB)
	$(CC) $< $(CORE_LIB) -o $@ $(CORE_LIBS) $(HARDEN_LD)

test-c: $(CORE_TEST)
	./$(CORE_TEST)

test: $(TARGET) test-c
	python3 tests/test_holocall.py
	python3 tests/test_logo_studio.py
	@if command -v node >/dev/null 2>&1; then node tests/test_studio_html.js; else echo "[SKIP] node not installed; skipping tests/test_studio_html.js"; fi

asan:
	@mkdir -p $(BUILD_DIR)/asan
	$(CC) -O1 -g -Wall -Wextra -std=c11 -fsanitize=address,undefined -fno-omit-frame-pointer \
		$(CORE_CFLAGS) -Ilogo_studio tests/test_core.c $(CORE_SRCS) \
		-o $(BUILD_DIR)/asan/test_core_asan $(CORE_LIBS)
	./$(BUILD_DIR)/asan/test_core_asan

bundle-win: $(TARGET)
	bash scripts/build_windows.sh

clean:
	rm -rf $(BUILD_DIR) holo_studio holo_studio.exe

-include $(DEPS)
