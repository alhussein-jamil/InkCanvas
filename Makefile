CXX_HOST ?= g++
CXX_ARM  ?= arm-linux-gnueabihf-g++

CXXFLAGS_COMMON = -std=c++20 -O3 -Wall -Wextra -fno-exceptions -fno-math-errno -Isrc
CXXFLAGS_ARM    = $(CXXFLAGS_COMMON) -Wno-psabi -march=armv7-a -mfpu=neon-vfpv4 -mfloat-abi=hard \
                  -ffunction-sections -fdata-sections -Wl,--gc-sections \
                  -static-libstdc++ -static-libgcc -Wl,-z,noexecstack

BUILD_DIR = build

.PHONY: all test bench pb1030 qemu-test icons check-icons clean

all: test pb1030 qemu-test check-icons

$(BUILD_DIR):
	mkdir -p $(BUILD_DIR)

bench: $(BUILD_DIR)
	$(CXX_HOST) $(CXXFLAGS_COMMON) src/tests/bench_input.cpp src/core/image.cpp -o $(BUILD_DIR)/bench_input
	./$(BUILD_DIR)/bench_input

test: $(BUILD_DIR)
	$(CXX_HOST) $(CXXFLAGS_COMMON) src/tests/test_core.cpp src/core/image.cpp -o $(BUILD_DIR)/test_core
	./$(BUILD_DIR)/test_core

pb1030: $(BUILD_DIR)
	$(CXX_ARM) $(CXXFLAGS_ARM) src/platform/main_pocketbook.cpp src/core/image.cpp -o $(BUILD_DIR)/InkCanvas.bin -ldl -lm
	arm-linux-gnueabihf-strip --strip-unneeded $(BUILD_DIR)/InkCanvas.bin
	cp scripts/InkCanvas.app $(BUILD_DIR)/InkCanvas.app
	chmod +x $(BUILD_DIR)/InkCanvas.app
	ls -lh $(BUILD_DIR)/InkCanvas.bin $(BUILD_DIR)/InkCanvas.app

qemu-test: pb1030
	mkdir -p $(BUILD_DIR)/libinkview_mock
	$(CXX_ARM) -std=c++20 -O2 -Wall -Wextra -fno-exceptions -Wno-psabi -fPIC -shared \
		-march=armv7-a -mfpu=neon-vfpv4 -mfloat-abi=hard -static-libstdc++ -static-libgcc \
		-Isrc src/tests/mock_inkview.cpp -o $(BUILD_DIR)/libinkview_mock/libinkview.so
	rm -rf /tmp/inkcanvas_qemu_test
	mkdir -p /tmp/inkcanvas_qemu_test/Images
	cp assets/desktop_app_inkcanvas.bmp /tmp/inkcanvas_qemu_test/Images/example.bmp
	qemu-arm -L /usr/arm-linux-gnueabihf \
		-E LD_LIBRARY_PATH=$(CURDIR)/$(BUILD_DIR)/libinkview_mock \
		-E INKCANVAS_DATA_DIR=/tmp/inkcanvas_qemu_test \
		$(BUILD_DIR)/InkCanvas.bin
	test -s /tmp/inkcanvas_qemu_test/notebook_1.inkc
	grep -qx Revision /tmp/inkcanvas_qemu_test/notebook_2.title
	rm -rf /tmp/inkcanvas_qemu_test
	@echo "[QEMU-ARM PASS] Full ARMhf binary + dlopen(libinkview.so) + auto-save verified!"

icons:
	python3 scripts/gen_icons.py

check-icons:
	file assets/desktop_app_inkcanvas.bmp assets/desktop_app_inkcanvas_f.bmp

clean:
	rm -rf $(BUILD_DIR)
