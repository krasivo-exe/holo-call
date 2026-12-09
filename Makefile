CC      ?= gcc
CFLAGS  ?= -O2 -Wall -Wextra -std=c11
GTK_CFLAGS := $(shell pkg-config --cflags gtk+-3.0)
GTK_LIBS   := $(shell pkg-config --libs gtk+-3.0) -lm

ifeq ($(OS),Windows_NT)
  EXE      := .exe
  WINFLAGS := -mwindows
else
  EXE      :=
  WINFLAGS :=
endif

TARGET  := holo_studio$(EXE)
SRCS    := logo_studio/app.c \
           logo_studio/symbols.c \
           logo_studio/holo_render.c \
           logo_studio/project_io.c
HDRS    := logo_studio/model.h \
           logo_studio/symbols.h \
           logo_studio/holo_render.h \
           logo_studio/project_io.h

.PHONY: all clean test bundle-win

all: $(TARGET)

$(TARGET): $(SRCS) $(HDRS)
	$(CC) $(CFLAGS) $(GTK_CFLAGS) $(SRCS) -o $(TARGET) $(GTK_LIBS) $(WINFLAGS)

test: $(TARGET)
	python3 tests/test_holocall.py
	python3 tests/test_logo_studio.py

bundle-win: $(TARGET)
	bash scripts/build_windows.sh

clean:
	rm -f holo_studio holo_studio.exe
