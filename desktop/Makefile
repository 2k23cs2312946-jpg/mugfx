# Builds build/toon (the demo in main.c) and build/smoke (tests/smoke.c, a
# headless end-to-end check of vk.c). Every binary lands in build/ so nothing
# compiled can be committed by accident.
#
#   make              build/toon for X11
#   make WAYLAND=1    build/toon for Wayland only: no X11 code is compiled, and
#                     libdecor is never loaded
#   make run          build/toon in a window
#   make shot         build/toon --shot toon.png, no window needed
#   make check        builds build/smoke and runs it twice on whatever Vulkan device
#                     is there: once from nothing, once from the pipeline cache file
#
# WAYLAND=1 goes with every make command, or is exported once. Changing it
# rebuilds what depends on it, and so does editing this file or any header.
#
# Vulkan is loaded at run time through volk: there is no -lvulkan. GLFW is built
# from external/glfw and loads the window system's libraries itself at run
# time, so the only link-time dependencies are libm, libdl and libpthread.
# Only platform.c uses GLFW.
#
# The X11 build needs the X11, Xrandr, Xinerama, Xcursor, Xi and Xext headers.
# The Wayland build needs wayland-scanner and the wayland-client and xkbcommon
# headers instead, and no X11 header.
#
# Shaders are Slang. vk.c compiles them with `slangc` (or $SLANGC) the first
# time and whenever a .slang file changes; the .spv files next to them are
# what a machine without slangc runs.

CC      ?= cc
CFLAGS  ?= -O2 -g
WARN    := -std=c11 -Wall -Wextra -Werror -fno-strict-aliasing
INCLUDE := -Iexternal/vulkan/include -I. -Ibuild/gen
LIBS    := -lm -ldl -lpthread
# every object lists the headers it read in a .d file, so editing one rebuilds it
DEPEND  := -MMD -MP

EMBED_SH := python3 ../scripts/embed_shaders.py
CORE_SH_H     := build/gen/shaders_core.h
TOON_SH_H     := build/gen/shaders_toon.h
EXAMPLES_SH_H := build/gen/shaders_examples.h
SMOKE_SH_H    := build/gen/shaders_smoke.h

GLFW_SRC := context init input monitor platform vulkan window egl_context osmesa_context \
            null_init null_monitor null_window null_joystick \
            posix_module posix_time posix_thread posix_poll linux_joystick

# ---- the window system: two compile flags decide it --------------------------
#   GLFW_FLAGS      -D_GLFW_WAYLAND or -D_GLFW_X11: the one backend of GLFW that
#                   is compiled. (HAVE_MEMFD_CREATE is what GLFW's own CMake
#                   build defines on Linux.)
#   PLATFORM_FLAGS  -DPLATFORM_NO_LIBDECOR: platform.c tells GLFW not to load
#                   libdecor for the window frame. The compositor draws the
#                   frame where it offers to, GLFW a plain one where it does not.
ifeq ($(WAYLAND),1)
WINDOW_SYSTEM  := wayland
GLFW_SRC       += wl_init wl_monitor wl_window
GLFW_FLAGS     := -D_GLFW_WAYLAND -DHAVE_MEMFD_CREATE -Ibuild/wayland
PLATFORM_FLAGS := -DPLATFORM_NO_LIBDECOR
else
WINDOW_SYSTEM  := x11
GLFW_SRC       += x11_init x11_monitor x11_window xkb_unicode glx_context
GLFW_FLAGS     := -D_GLFW_X11
PLATFORM_FLAGS :=
endif
GLFW_OBJ := $(GLFW_SRC:%=build/glfw/%.o)

EXAMPLES := stylized_fantasy atmospheric_minimalism illustrative_nature painterly_fantasy geometric_diorama soft_stylized ligne_claire mushroom_diorama soft_water infinite_landscape snow_world squishy_creatures cozy_cabin autumn_lake_house hygge_nook
EXAMPLE_BINS := $(EXAMPLES:%=build/examples/%)

TOON_PIPE_SH_H := build/gen/shaders_toon_pipeline.h
LAB_POST_SH_H := build/gen/shaders_lab_post.h
LAB_DEMOS := soap_bubble kintsugi_ceramic frozen_glass reaction_diffusion particle_flowfield sdf_garden quasicrystal_temple audio_visualizer volumetric_clouds spirograph_laser voxel_diorama
LAB_BINS  := $(LAB_DEMOS:%=build/examples/%)
LAB_SH_HS := $(LAB_DEMOS:%=build/gen/shaders_%.h)

SHOWCASES      := ukiyoe_shrine impasto_conservatory bioluminescent_reef kinetic_gallery retro_lighthouse ghibli_windmill
SHOWCASE_BINS  := $(SHOWCASES:%=build/examples/%)
SHOWCASE_SH_HS := $(SHOWCASES:%=build/gen/shaders_%.h)

all: build/toon

examples: $(EXAMPLE_BINS)

labs: $(LAB_BINS)

showcases: $(SHOWCASE_BINS)

nilo_toon: build/examples/nilo_toon_showcase

build/toon_pipeline.o: toon_pipeline.c toon_pipeline.h $(TOON_PIPE_SH_H) Makefile | build
	$(CC) $(CFLAGS) $(WARN) $(INCLUDE) $(DEPEND) -c $< -o $@

build/examples/nilo_toon_showcase: examples/nilo_toon_showcase.c toon_pipeline.h build/toon_pipeline.o build/platform.o build/fg.o build/vk.o build/video.o build/nk_ui.o build/nk_impl.o build/mu.o $(GLFW_OBJ) | build/examples
	$(CC) $(CFLAGS) $(WARN) $(INCLUDE) $< build/toon_pipeline.o build/platform.o build/fg.o build/vk.o build/video.o build/nk_ui.o build/nk_impl.o build/mu.o $(GLFW_OBJ) -o $@ $(LIBS)

build/examples/%: examples/%.c examples/showcase_app.h $(EXAMPLES_SH_H) build/platform.o build/fg.o build/vk.o build/video.o build/nk_ui.o build/nk_impl.o build/mu.o $(GLFW_OBJ) | build/examples
	$(CC) $(CFLAGS) $(WARN) $(INCLUDE) $< build/platform.o build/fg.o build/vk.o build/video.o build/nk_ui.o build/nk_impl.o build/mu.o $(GLFW_OBJ) -o $@ $(LIBS)

$(LAB_BINS): build/examples/%: examples/%.c examples/lab_app.h $(LAB_POST_SH_H) build/gen/shaders_%.h build/platform.o build/fg.o build/vk.o build/video.o build/nk_ui.o build/nk_impl.o build/mu.o $(GLFW_OBJ) | build/examples
	$(CC) $(CFLAGS) $(WARN) $(INCLUDE) $< build/platform.o build/fg.o build/vk.o build/video.o build/nk_ui.o build/nk_impl.o build/mu.o $(GLFW_OBJ) -o $@ $(LIBS)

$(SHOWCASE_BINS): build/examples/%: examples/%.c build/gen/shaders_%.h build/platform.o build/fg.o build/vk.o build/video.o build/nk_ui.o build/nk_impl.o build/mu.o $(GLFW_OBJ) | build/examples
	$(CC) $(CFLAGS) $(WARN) $(INCLUDE) $< build/platform.o build/fg.o build/vk.o build/video.o build/nk_ui.o build/nk_impl.o build/mu.o $(GLFW_OBJ) -o $@ $(LIBS)

build/examples:
	mkdir -p $@

build/toon: build/main.o build/platform.o build/fg.o build/vk.o build/video.o build/nk_ui.o build/nk_impl.o build/mu.o $(GLFW_OBJ)
	$(CC) $^ -o $@ $(LIBS)

build/smoke: build/smoke.o build/fg.o build/vk.o build/mu.o
	$(CC) $^ -o $@ $(LIBS)

build/fg_test: build/fg_test.o build/fg.o build/vk.o build/mu.o
	$(CC) $^ -o $@ $(LIBS)

build/main.o: main.c $(TOON_SH_H) Makefile | build
	$(CC) $(CFLAGS) $(WARN) $(INCLUDE) $(DEPEND) -c $< -o $@

build/platform.o: platform.c Makefile build/window-system
	$(CC) $(CFLAGS) $(WARN) $(INCLUDE) $(PLATFORM_FLAGS) $(DEPEND) -c $< -o $@

build/vk.o: vk.c Makefile | build
	$(CC) $(CFLAGS) $(WARN) $(INCLUDE) $(DEPEND) -c $< -o $@

build/fg.o: fg.c fg.h vk.h Makefile | build
	$(CC) $(CFLAGS) $(WARN) $(INCLUDE) $(DEPEND) -c $< -o $@

build/video.o: video.c video.h vk.h $(CORE_SH_H) Makefile | build
	$(CC) $(CFLAGS) $(WARN) $(INCLUDE) $(DEPEND) -c $< -o $@

build/nk_ui.o: nk_ui.c nk_ui.h nk_cfg.h fg.h vk.h platform.h video.h $(CORE_SH_H) Makefile | build
	$(CC) $(CFLAGS) $(WARN) $(INCLUDE) $(DEPEND) -c $< -o $@

build/nk_impl.o: nk_impl.c nk_cfg.h external/nuklear/nuklear.h Makefile | build
	$(CC) $(CFLAGS) -std=c11 -w $(DEPEND) -c $< -o $@

build/fg_test.o: tests/fg_test.c $(SMOKE_SH_H) Makefile | build
	$(CC) $(CFLAGS) $(WARN) $(INCLUDE) $(DEPEND) -c $< -o $@

build/smoke.o: tests/smoke.c $(SMOKE_SH_H) Makefile | build
	$(CC) $(CFLAGS) $(WARN) $(INCLUDE) $(DEPEND) -c $< -o $@

$(CORE_SH_H): shaders/nuklear.slang shaders/video_nv12.slang ../scripts/embed_shaders.py | build/gen
	$(EMBED_SH) -o $@ --prefix SH --base-dir . --depfile $(@:.h=.d) shaders/nuklear.slang shaders/video_nv12.slang

$(TOON_SH_H): shaders/scene.slang shaders/sky.slang shaders/frame.slang shaders/compute.slang shaders/shared.slang ../scripts/embed_shaders.py | build/gen
	$(EMBED_SH) -o $@ --prefix SH --base-dir . --depfile $(@:.h=.d) shaders/scene.slang shaders/sky.slang shaders/frame.slang shaders/compute.slang

$(EXAMPLES_SH_H): examples/art_styles.slang ../scripts/embed_shaders.py | build/gen
	$(EMBED_SH) -o $@ --prefix SH --base-dir . --depfile $(@:.h=.d) examples/art_styles.slang

$(TOON_PIPE_SH_H): shaders/nilo_toon_pass.slang ../scripts/embed_shaders.py | build/gen
	$(EMBED_SH) -o $@ --prefix SH --base-dir . --depfile $(@:.h=.d) shaders/nilo_toon_pass.slang

$(LAB_POST_SH_H): examples/lab_post.slang examples/lab_common.slang ../scripts/embed_shaders.py | build/gen
	$(EMBED_SH) -o $@ --prefix SH --base-dir . --depfile $(@:.h=.d) examples/lab_post.slang

$(LAB_SH_HS): build/gen/shaders_%.h: examples/%.slang examples/lab_common.slang ../scripts/embed_shaders.py | build/gen
	$(EMBED_SH) -o $@ --prefix SH --base-dir . --depfile $(@:.h=.d) $<

$(SHOWCASE_SH_HS): build/gen/shaders_%.h: examples/%.slang ../scripts/embed_shaders.py | build/gen
	$(EMBED_SH) -o $@ --prefix SH --base-dir . --depfile $(@:.h=.d) $<

$(SMOKE_SH_H): tests/smoke.slang ../scripts/embed_shaders.py | build/gen
	$(EMBED_SH) -o $@ --prefix SH --base-dir . --depfile $(@:.h=.d) tests/smoke.slang

build/gen:
	mkdir -p $@

build/mu.o: ../mu_lib/mu.c Makefile | build
	$(CC) $(CFLAGS) $(WARN) $(DEPEND) -c $< -o $@

# third-party code: built as its authors build it, without our warning set
build/glfw/%.o: external/glfw/src/%.c Makefile build/window-system | build/glfw
	$(CC) $(CFLAGS) -std=c99 -w $(GLFW_FLAGS) -D_DEFAULT_SOURCE -Iexternal/glfw/include $(DEPEND) -c $< -o $@

# GLFW's Wayland code includes headers that wayland-scanner writes from the
# protocol descriptions GLFW ships
PROTOCOLS := $(patsubst external/glfw/deps/wayland/%.xml,build/wayland/%-client-protocol,$(wildcard external/glfw/deps/wayland/*.xml))
ifeq ($(WAYLAND),1)
$(GLFW_OBJ): | $(PROTOCOLS:%=%.h) $(PROTOCOLS:%=%-code.h)
endif

build/wayland/%-client-protocol.h: external/glfw/deps/wayland/%.xml | build/wayland
	wayland-scanner client-header $< $@

build/wayland/%-client-protocol-code.h: external/glfw/deps/wayland/%.xml | build/wayland
	wayland-scanner private-code $< $@

# The objects that list this file are for one window system. It changes only
# when WAYLAND does, and they are compiled again then.
build/window-system: FORCE | build
	@echo $(WINDOW_SYSTEM) | cmp -s - $@ || echo $(WINDOW_SYSTEM) > $@

build build/glfw build/wayland:
	mkdir -p $@

run: build/toon
	./build/toon

shot: build/toon
	./build/toon --shot toon.png

# Twice, on a cache directory of its own: the first run compiles every pipeline
# and leaves the pipeline cache file, the second run starts from that file.
check: build/smoke
	rm -rf build/cache
	XDG_CACHE_HOME="$(CURDIR)/build/cache" ./build/smoke
	test -s build/cache/smoke/pipelines-*.bin
	XDG_CACHE_HOME="$(CURDIR)/build/cache" ./build/smoke

clean:
	rm -rf build

FORCE:

.PHONY: all examples labs showcases nilo_toon run shot check clean

-include $(wildcard build/*.d build/glfw/*.d build/gen/*.d)
