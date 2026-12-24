TOOLCHAIN  ?= /Users/christianlyng/.gemini/antigravity/scratch/amiga-gcc/m68k-amigaos-gcc-16.2/bin
CC         := $(TOOLCHAIN)/m68k-amigaos-gcc
STRIP      := $(TOOLCHAIN)/m68k-amigaos-strip
LHA        := $(TOOLCHAIN)/lha
HOST_CC    ?= cc

TARGET_000 := AmiVNC
ICON_000   := $(TARGET_000).info
TARGET_040 := AmiVNC.040
ICON_040   := $(TARGET_040).info

ARCHIVE    := AmiVNCView.lha
README     := AmiVNCView.readme
BUILDDIR   := build

SRCS       := src/main.c src/config.c src/des.c src/ard.c src/net_amiga.c \
              src/rfb.c src/gfx.c src/keymap_amiga.c src/viewer.c src/gui.c
OBJS_000   := $(patsubst src/%.c,$(BUILDDIR)/000/%.o,$(SRCS))
OBJS_040   := $(patsubst src/%.c,$(BUILDDIR)/040/%.o,$(SRCS))

WARNFLAGS  := -Wall -Wextra -Wno-unused-parameter -Isrc
CFLAGS_000 := -m68000 -O2 -noixemul -DAMIGA $(WARNFLAGS)
LDFLAGS_000:= -m68000 -noixemul -s

CFLAGS_040 := -m68040 -O2 -noixemul -DAMIGA -DAMIVNC_CPU_040 $(WARNFLAGS)
LDFLAGS_040:= -m68040 -noixemul -s

.PHONY: all clean icon lha test

all: $(TARGET_000) $(ICON_000) $(TARGET_040) $(ICON_040) $(ARCHIVE)

$(BUILDDIR)/000 $(BUILDDIR)/040:
	mkdir -p $@

$(BUILDDIR)/000/%.o: src/%.c | $(BUILDDIR)/000
	$(CC) $(CFLAGS_000) -c -o $@ $<

$(BUILDDIR)/040/%.o: src/%.c | $(BUILDDIR)/040
	$(CC) $(CFLAGS_040) -c -o $@ $<

$(TARGET_000): $(OBJS_000)
	$(CC) $(LDFLAGS_000) -o $@ $(OBJS_000) -lz -lamiga

$(TARGET_040): $(OBJS_040)
	$(CC) $(LDFLAGS_040) -o $@ $(OBJS_040) -lz -lamiga

$(ICON_000): tools/make_icon.py
	python3 tools/make_icon.py $(ICON_000)

$(ICON_040): tools/make_icon.py
	python3 tools/make_icon.py --040 $(ICON_040)

icon: $(ICON_000) $(ICON_040)

$(ARCHIVE): $(TARGET_000) $(ICON_000) $(TARGET_040) $(ICON_040) $(README) tools/make_icon.py
	rm -rf $(BUILDDIR)/pkg && mkdir -p $(BUILDDIR)/pkg/AmiVNCView
	python3 tools/make_icon.py --drawer $(BUILDDIR)/pkg/AmiVNCView.info
	cp $(TARGET_000) $(ICON_000) $(TARGET_040) $(ICON_040) $(README) $(BUILDDIR)/pkg/AmiVNCView/
	cd $(BUILDDIR)/pkg && $(LHA) co5g1 --ignore-mac-files ../../$(ARCHIVE) \
		AmiVNCView.info \
		AmiVNCView/$(TARGET_000) AmiVNCView/$(ICON_000) \
		AmiVNCView/$(TARGET_040) AmiVNCView/$(ICON_040) \
		AmiVNCView/$(README)

lha: $(ARCHIVE)

test:
	$(HOST_CC) -O2 -Wall -Wextra -Isrc -o tests/test_rfb \
		tests/test_rfb.c tests/net_posix.c src/config.c src/des.c src/ard.c src/rfb.c -lz
	./tests/test_rfb
	rm -f tests/test_rfb

clean:
	rm -rf $(BUILDDIR) $(TARGET_000) $(ICON_000) $(TARGET_040) $(ICON_040) $(ARCHIVE) tests/test_rfb
