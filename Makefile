CXX_HOST ?= g++
CXX_ARM  ?= arm-linux-gnueabihf-g++

CXXFLAGS_COMMON = -std=c++20 -O3 -Wall -Wextra -fno-exceptions -fno-math-errno -Isrc
CXXFLAGS_ARM    = $(CXXFLAGS_COMMON) -Wno-psabi -march=armv7-a -mtune=cortex-a55 -mfpu=neon-vfpv4 -mfloat-abi=hard \
                  -flto=auto -ffunction-sections -fdata-sections -Wl,--gc-sections \
                  -static-libstdc++ -static-libgcc -Wl,-z,noexecstack

BUILD_DIR = build
VERSION ?= $(shell git describe --tags --always --dirty 2>/dev/null || echo dev)
DIST_DIR = $(BUILD_DIR)/dist
DIST_NAME = InkCanvas-$(VERSION)-pb1030

.PHONY: all test bench audit audit-workflows pb1030 qemu-test icons check-icons screenshots dist clean

all: test qemu-test check-icons

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

audit: $(BUILD_DIR)
	$(CXX_HOST) $(CXXFLAGS_COMMON) docs/audit/probe.cpp src/notes/image.cpp -o $(BUILD_DIR)/audit
	$(BUILD_DIR)/audit --compare

audit-workflows: $(BUILD_DIR)
	$(CXX_HOST) $(CXXFLAGS_COMMON) docs/audit/workflows.cpp src/notes/image.cpp -o $(BUILD_DIR)/workflows
	$(BUILD_DIR)/workflows

bench: $(BUILD_DIR)
	$(CXX_HOST) $(CXXFLAGS_COMMON) src/tests/bench_input.cpp src/notes/image.cpp -o $(BUILD_DIR)/bench_input
	$(BUILD_DIR)/bench_input

test: $(BUILD_DIR)
	@if [ -n "$$INK_DASHBOARD_PREVIEWS" ]; then mkdir -p "$$INK_DASHBOARD_PREVIEWS"; fi
	$(CXX_HOST) $(CXXFLAGS_COMMON) src/tests/test_core.cpp src/notes/image.cpp -o $(BUILD_DIR)/test_core
	$(BUILD_DIR)/test_core

screenshots: export INK_DASHBOARD_PREVIEWS := $(abspath $(BUILD_DIR))/previews
screenshots: test
	@set -e; for view in notes brushes presets pages layers; do \
		ffmpeg -loglevel error -y -i "$$INK_DASHBOARD_PREVIEWS/$$view.png" \
			-compression_level 9 -pred mixed "docs/images/$$view.png"; \
	done

pb1030: $(BUILD_DIR)
	$(CXX_ARM) $(CXXFLAGS_ARM) -DINKCANVAS_VERSION='"$(VERSION)"' src/platform/main_pocketbook.cpp src/notes/image.cpp -o $(BUILD_DIR)/InkCanvas.bin -ldl -lm
	arm-linux-gnueabihf-strip --strip-unneeded $(BUILD_DIR)/InkCanvas.bin
	cp scripts/InkCanvas.app $(BUILD_DIR)/InkCanvas.app
	chmod +x $(BUILD_DIR)/InkCanvas.app
	ls -lh $(BUILD_DIR)/InkCanvas.bin $(BUILD_DIR)/InkCanvas.app

qemu-test: pb1030
	mkdir -p $(BUILD_DIR)/libinkview_mock
	$(CXX_ARM) -std=c++20 -O2 -Wall -Wextra -fno-exceptions -Wno-psabi -fPIC -shared \
		-march=armv7-a -mfpu=neon-vfpv4 -mfloat-abi=hard -static-libstdc++ -static-libgcc \
		-Isrc src/tests/mock_inkview.cpp -o $(BUILD_DIR)/libinkview_mock/libinkview.so
	@dir=$$(mktemp -d /tmp/inkcanvas-qemu-XXXXXX) || exit 1; \
	trap 'rm -rf -- "$$dir"' EXIT; \
	mkdir -p "$$dir/Images" && \
	cp assets/desktop_app_inkcanvas.bmp "$$dir/Images/example.bmp" && \
	qemu-arm -L /usr/arm-linux-gnueabihf \
		-E LD_LIBRARY_PATH=$(abspath $(BUILD_DIR))/libinkview_mock \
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
