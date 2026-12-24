TOOLCHAIN ?= /Users/christianlyng/.gemini/antigravity/scratch/amiga-gcc/m68k-amigaos-gcc-16.2/bin
CC        := $(TOOLCHAIN)/m68k-amigaos-gcc
STRIP     := $(TOOLCHAIN)/m68k-amigaos-strip
LHA       := $(TOOLCHAIN)/lha
HOST_CC   ?= cc

TARGET    := AmiVNC
ICON      := $(TARGET).info
ARCHIVE   := AmiVNCView.lha
README    := AmiVNCView.readme
BUILDDIR  := build

SRCS      := src/main.c src/config.c src/des.c src/ard.c src/net_amiga.c \
             src/rfb.c src/gfx.c src/keymap_amiga.c src/viewer.c src/gui.c
OBJS      := $(patsubst src/%.c,$(BUILDDIR)/%.o,$(SRCS))

CFLAGS    := -m68000 -O2 -noixemul -DAMIGA -Wall -Wextra -Wno-unused-parameter -Isrc
LDFLAGS   := -m68000 -noixemul -s

.PHONY: all clean icon lha test

all: $(TARGET) $(ICON) $(ARCHIVE)

$(BUILDDIR):
	mkdir -p $(BUILDDIR)

$(BUILDDIR)/%.o: src/%.c | $(BUILDDIR)
	$(CC) $(CFLAGS) -c -o $@ $<

$(TARGET): $(OBJS)
	$(CC) $(LDFLAGS) -o $@ $(OBJS) -lz -lamiga

$(ICON): tools/make_icon.py
	python3 tools/make_icon.py $(ICON)

icon: $(ICON)

$(ARCHIVE): $(TARGET) $(ICON) $(README) tools/make_icon.py | $(BUILDDIR)
	rm -rf $(BUILDDIR)/pkg && mkdir -p $(BUILDDIR)/pkg/AmiVNCView
	python3 tools/make_icon.py --drawer $(BUILDDIR)/pkg/AmiVNCView.info
	cp $(TARGET) $(ICON) $(README) $(BUILDDIR)/pkg/AmiVNCView/
	cd $(BUILDDIR)/pkg && $(LHA) co5g1 --ignore-mac-files ../../$(ARCHIVE) \
		AmiVNCView.info AmiVNCView/AmiVNC AmiVNCView/AmiVNC.info AmiVNCView/$(README)

lha: $(ARCHIVE)

test:
	$(HOST_CC) -O2 -Wall -Wextra -Isrc -o tests/test_rfb \
		tests/test_rfb.c tests/net_posix.c src/config.c src/des.c src/ard.c src/rfb.c -lz
	./tests/test_rfb
	rm -f tests/test_rfb

clean:
	rm -rf $(BUILDDIR) $(TARGET) $(ICON) $(ARCHIVE) tests/test_rfb
