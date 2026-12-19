# mui -- retained-mode UI toolkit for mugfx.
#
#   `make syntax`   compiles every header, core file and example with -Werror
#   `make`          builds libmui.a + ../mobile/libvk_mobile.a + gallery
#   `make shaders`  regenerates src/internal/mui_shaders_spv.h via glslangValidator
#
# Desktop links: vulkan, glfw, m, plus freetype when MUI_WITH_SHAPING=1.
# Android builds use the repo's NDK recipe; see README.md.

CC      ?= cc
AR      ?= ar
STD     := -std=c17
WARN    := -Wall -Wextra -Werror
OPT     := -O2
MUI_WITH_SHAPING ?= 1

ROOT    := ..
INC     := -Iinclude -Isrc \
           -I$(ROOT)/mobile \
           -I$(ROOT)/desktop/external/vulkan/include \
           -I$(ROOT)/mu_lib \
           -I$(ROOT)/third_party/kb \
           -I$(ROOT)/desktop/external/glfw/include

ifeq ($(MUI_WITH_SHAPING),1)
DEFS    := -DMUI_WITH_SHAPING=1
FT_INC  := $(shell pkg-config --cflags freetype2 2>/dev/null || echo -I/usr/include/freetype2)
TEXTLIBS := $(shell pkg-config --libs freetype2 2>/dev/null || echo -lfreetype)
else
DEFS    := -DMUI_WITH_SHAPING=0
FT_INC  :=
TEXTLIBS :=
endif

# _GNU_SOURCE: same prologue vk_mobile.c uses; mu_lib's mu_vm.h needs POSIX
# declarations (mkstemp/ftruncate) that strict -std=c17 hides otherwise.
CFLAGS  := $(STD) $(WARN) $(OPT) -D_GNU_SOURCE $(DEFS) $(INC) $(FT_INC)
LIBS    := $(TEXTLIBS) -lvulkan -lglfw -lm

CORE_SRCS := $(wildcard src/mui_*.c)
PLAT_SRC  := src/platform/mui_glfw.c
HEADERS   := $(wildcard include/mui/*.h) $(wildcard src/internal/*.h)
VK_LIB    := $(ROOT)/mobile/build/libvk_mobile.a

BUILD_DIR := build
OBJS      := $(patsubst src/%.c,$(BUILD_DIR)/%.o,$(CORE_SRCS) $(PLAT_SRC))

.PHONY: all syntax shaders test clean run

all: $(BUILD_DIR)/gallery

syntax:
	@for f in $(CORE_SRCS) $(PLAT_SRC) src/platform/mui_android.c examples/gallery.c tests/test_mui.c; do \
	    $(CC) $(CFLAGS) -fsyntax-only $$f || exit 1; \
	done
	printf '#include "internal/mui_internal.h"\n' | \
	  $(CC) $(CFLAGS) -fsyntax-only -x c -
	@echo 'syntax OK'

shaders: shaders/ui.vert shaders/ui.frag ../scripts/embed_shaders.py
	python3 ../scripts/embed_shaders.py --prefix MUI --guard MUI_SHADERS_SPV_H --target-env vulkan1.1 --base-dir . -o src/internal/mui_shaders_spv.h shaders/ui.vert shaders/ui.frag

$(VK_LIB):
	$(MAKE) -C $(ROOT)/mobile build/libvk_mobile.a

$(BUILD_DIR)/%.o: src/%.c $(HEADERS)
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

# Every build product lands in $(BUILD_DIR) so nothing compiled can be
# committed by accident.
$(BUILD_DIR)/libmui.a: $(OBJS)
	$(AR) rcs $@ $^

$(BUILD_DIR)/gallery: examples/gallery.c $(BUILD_DIR)/libmui.a $(VK_LIB) $(HEADERS)
	$(CC) $(CFLAGS) -o $@ $< $(BUILD_DIR)/libmui.a $(VK_LIB) $(LIBS)

$(BUILD_DIR)/test_mui: tests/test_mui.c $(BUILD_DIR)/libmui.a $(VK_LIB) $(HEADERS)
	$(CC) $(CFLAGS) -o $@ $< $(BUILD_DIR)/libmui.a $(VK_LIB) $(LIBS)

test: $(BUILD_DIR)/test_mui
	./$(BUILD_DIR)/test_mui

run: $(BUILD_DIR)/gallery
	./$(BUILD_DIR)/gallery

clean:
	rm -rf $(BUILD_DIR) src/*.o src/platform/*.o examples/*.o tests/*.o
