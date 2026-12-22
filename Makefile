CXX_HOST ?= g++
CXX_ARM  ?= arm-linux-gnueabihf-g++

CXXFLAGS_COMMON = -std=c++20 -O3 -Wall -Wextra -fno-exceptions -fno-math-errno -Isrc
CXXFLAGS_ARM    = $(CXXFLAGS_COMMON) -Wno-psabi -march=armv7-a -mtune=cortex-a55 -mfpu=neon-vfpv4 -mfloat-abi=hard \
                  -flto=auto -ffunction-sections -fdata-sections -Wl,--gc-sections \
                  -static-libstdc++ -static-libgcc -Wl,-z,noexecstack
DEPFLAGS        = -MMD -MP

BUILD_DIR = build
OBJ_HOST  = $(BUILD_DIR)/obj/host
OBJ_ARM   = $(BUILD_DIR)/obj/arm
VERSION  ?= $(shell git describe --tags --always --dirty 2>/dev/null || echo dev)
DIST_DIR  = $(BUILD_DIR)/dist
DIST_NAME = InkCanvas-$(VERSION)-pb1030

CORE_SRCS = \
	src/notes/image.cpp \
	src/notes/ui/glyphs.cpp \
	src/notes/ui/home_view.cpp \
	src/notes/ui/canvas_chrome.cpp \
	src/notes/workspace/lifecycle.cpp \
	src/notes/workspace/home_actions.cpp \
	src/notes/workspace/canvas_actions.cpp \
	src/notes/workspace/input_handler.cpp \
	src/notes/workspace/drawing_pipeline.cpp

HOST_CORE_OBJS = $(patsubst %.cpp,$(OBJ_HOST)/%.o,$(CORE_SRCS))
ARM_CORE_OBJS  = $(patsubst %.cpp,$(OBJ_ARM)/%.o,$(CORE_SRCS))

UNIT_TEST_SRCS = $(sort $(wildcard tests/unit/*.cpp))
UNIT_TEST_OBJS = $(patsubst %.cpp,$(OBJ_HOST)/%.o,$(UNIT_TEST_SRCS))

HOST_OBJS = \
	$(HOST_CORE_OBJS) \
	$(UNIT_TEST_OBJS) \
	$(OBJ_HOST)/benchmarks/bench_input.o \
	$(OBJ_HOST)/benchmarks/storage_probe.o \
	$(OBJ_HOST)/benchmarks/workflow_audit.o

ARM_APP_OBJ  = $(OBJ_ARM)/src/platform/main_pocketbook.o
HOST_APP_OBJ = $(OBJ_HOST)/src/platform/main_pocketbook.o
DEPS = $(HOST_OBJS:.o=.d) $(HOST_APP_OBJ:.o=.d) $(ARM_CORE_OBJS:.o=.d) $(ARM_APP_OBJ:.o=.d)

SDL_CFLAGS := $(shell pkg-config --cflags sdl2 SDL2_ttf 2>/dev/null)
SDL_LIBS   := $(shell pkg-config --libs sdl2 SDL2_ttf 2>/dev/null)

-include $(DEPS)

.PHONY: all test bench audit audit-workflows pb1030 qemu-test emu-test emu icons check-icons screenshots dist clean

all: test qemu-test emu-test check-icons

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

$(OBJ_HOST)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX_HOST) $(CXXFLAGS_COMMON) $(DEPFLAGS) -c $< -o $@

$(OBJ_ARM)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX_ARM) $(CXXFLAGS_ARM) $(DEPFLAGS) -c $< -o $@

$(ARM_APP_OBJ): src/platform/main_pocketbook.cpp
	@mkdir -p $(dir $@)
	$(CXX_ARM) $(CXXFLAGS_ARM) $(DEPFLAGS) -DINKCANVAS_VERSION='"$(VERSION)"' -c $< -o $@

$(HOST_APP_OBJ): src/platform/main_pocketbook.cpp
	@mkdir -p $(dir $@)
	$(CXX_HOST) $(CXXFLAGS_COMMON) $(DEPFLAGS) -DINKCANVAS_VERSION='"$(VERSION)"' -c $< -o $@

$(BUILD_DIR)/InkCanvas.host: $(HOST_APP_OBJ) $(HOST_CORE_OBJS)
	@mkdir -p $(dir $@)
	$(CXX_HOST) $(CXXFLAGS_COMMON) $^ -o $@ -ldl -lm

$(BUILD_DIR)/emu/host/libinkview.so: emulator/headless.cpp emulator/ebc_sim.hpp emulator/touch_sim.hpp
	@mkdir -p $(dir $@)
	$(CXX_HOST) $(CXXFLAGS_COMMON) -fPIC -shared -Iemulator emulator/headless.cpp -o $@

$(BUILD_DIR)/emu/arm/libinkview.so: emulator/headless.cpp emulator/ebc_sim.hpp emulator/touch_sim.hpp
	@mkdir -p $(dir $@)
	$(CXX_ARM) -std=c++20 -O2 -Wall -Wextra -fno-exceptions -Wno-psabi -fPIC -shared \
		-march=armv7-a -mfpu=neon-vfpv4 -mfloat-abi=hard -static-libstdc++ -static-libgcc \
		-Isrc -Iemulator emulator/headless.cpp -o $@

$(BUILD_DIR)/emu/gui/libinkview.so: emulator/gui.cpp emulator/ebc_sim.hpp emulator/touch_sim.hpp
	@mkdir -p $(dir $@)
	$(CXX_HOST) $(CXXFLAGS_COMMON) -fPIC -shared -Iemulator $(SDL_CFLAGS) emulator/gui.cpp -o $@ $(SDL_LIBS)

emu-test: $(BUILD_DIR)/InkCanvas.host $(BUILD_DIR)/emu/host/libinkview.so
	@dir=$$(mktemp -d /tmp/inkcanvas-emu-XXXXXX) || exit 1; \
	trap 'rm -rf -- "$$dir"' EXIT; \
	mkdir -p "$$dir/Images" && \
	cp assets/desktop_app_inkcanvas.bmp "$$dir/Images/example.bmp" && \
	LD_LIBRARY_PATH=$(abspath $(BUILD_DIR))/emu/host \
	INKCANVAS_DATA_DIR="$$dir" \
	$(BUILD_DIR)/InkCanvas.host && \
	test -s "$$dir/notebook_1.indb"

emu: $(BUILD_DIR)/InkCanvas.host $(BUILD_DIR)/emu/gui/libinkview.so
	./scripts/run_emulator.sh

$(BUILD_DIR)/audit: $(OBJ_HOST)/benchmarks/storage_probe.o $(HOST_CORE_OBJS)
	@mkdir -p $(dir $@)
	$(CXX_HOST) $(CXXFLAGS_COMMON) $^ -o $@

audit: $(BUILD_DIR)/audit
	$(BUILD_DIR)/audit --compare

$(BUILD_DIR)/workflows: $(OBJ_HOST)/benchmarks/workflow_audit.o $(HOST_CORE_OBJS)
	@mkdir -p $(dir $@)
	$(CXX_HOST) $(CXXFLAGS_COMMON) $^ -o $@

audit-workflows: $(BUILD_DIR)/workflows
	$(BUILD_DIR)/workflows

$(BUILD_DIR)/bench_input: $(OBJ_HOST)/benchmarks/bench_input.o $(HOST_CORE_OBJS)
	@mkdir -p $(dir $@)
	$(CXX_HOST) $(CXXFLAGS_COMMON) $^ -o $@

bench: $(BUILD_DIR)/bench_input
	$(BUILD_DIR)/bench_input

$(BUILD_DIR)/test_core: $(UNIT_TEST_OBJS) $(HOST_CORE_OBJS)
	@mkdir -p $(dir $@)
	$(CXX_HOST) $(CXXFLAGS_COMMON) $^ -o $@

test: $(BUILD_DIR)/test_core
	@if [ -n "$$INK_DASHBOARD_PREVIEWS" ]; then mkdir -p "$$INK_DASHBOARD_PREVIEWS"; fi
	$(BUILD_DIR)/test_core

screenshots: export INK_DASHBOARD_PREVIEWS := $(abspath $(BUILD_DIR))/previews
screenshots: test
	@set -e; for view in notes brushes presets pages layers; do \
		ffmpeg -loglevel error -y -i "$$INK_DASHBOARD_PREVIEWS/$$view.png" \
			-compression_level 9 -pred mixed "docs/images/$$view.png"; \
	done

$(BUILD_DIR)/InkCanvas.bin: $(ARM_APP_OBJ) $(ARM_CORE_OBJS)
	@mkdir -p $(dir $@)
	$(CXX_ARM) $(CXXFLAGS_ARM) $^ -o $@ -ldl -lm
	arm-linux-gnueabihf-strip --strip-unneeded $@

pb1030: $(BUILD_DIR)/InkCanvas.bin
	cp scripts/InkCanvas.app $(BUILD_DIR)/InkCanvas.app
	chmod +x $(BUILD_DIR)/InkCanvas.app
	ls -lh $(BUILD_DIR)/InkCanvas.bin $(BUILD_DIR)/InkCanvas.app

qemu-test: pb1030 $(BUILD_DIR)/emu/arm/libinkview.so
	@dir=$$(mktemp -d /tmp/inkcanvas-qemu-XXXXXX) || exit 1; \
	trap 'rm -rf -- "$$dir"' EXIT; \
	mkdir -p "$$dir/Images" && \
	cp assets/desktop_app_inkcanvas.bmp "$$dir/Images/example.bmp" && \
	qemu-arm -L /usr/arm-linux-gnueabihf \
		-E LD_LIBRARY_PATH=$(abspath $(BUILD_DIR))/emu/arm \
		-E INKCANVAS_DATA_DIR="$$dir" \
		$(BUILD_DIR)/InkCanvas.bin && \
	test -s "$$dir/notebook_1.indb" && \
	test ! -e "$$dir/notebook_1.inkc"
	@echo "[QEMU-ARM PASS] The ARM binary loaded libinkview.so and saved a note."

icons:
	python3 scripts/gen_icons.py
	python3 scripts/icon_reference.py

check-icons:
	python3 scripts/icon_reference.py --check
	file assets/desktop_app_inkcanvas.bmp assets/desktop_app_inkcanvas_f.bmp

# Unpack at the root of the reader's USB storage.
dist: pb1030
	@set -e; \
	mkdir -p $(DIST_DIR); \
	root=$$(mktemp -d $(DIST_DIR)/stage-XXXXXX); \
	trap 'rm -rf -- "$$root"' EXIT; \
	mkdir -p "$$root/applications/inkcanvas" "$$root/applications/icons"; \
	cp $(BUILD_DIR)/InkCanvas.bin README.md LICENSE assets/Lato-LICENSE.txt "$$root/applications/inkcanvas/"; \
	cp $(BUILD_DIR)/InkCanvas.app "$$root/applications/InkCanvas.app"; \
	cp assets/desktop_app_inkcanvas.bmp assets/desktop_app_inkcanvas_f.bmp "$$root/applications/icons/"; \
	tar --sort=name --owner=0 --group=0 --numeric-owner --mtime=@$$(git log -1 --format=%ct 2>/dev/null || echo 0) \
		-C "$$root" -czf $(DIST_DIR)/$(DIST_NAME).tar.gz applications
	cd $(DIST_DIR) && sha256sum $(DIST_NAME).tar.gz > $(DIST_NAME).sha256
	ls -lh $(DIST_DIR)/$(DIST_NAME).tar.gz

clean:
	rm -rf $(BUILD_DIR)
