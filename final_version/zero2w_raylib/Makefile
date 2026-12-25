CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra -std=c11
TARGET = storage_3d_raylib
SRCS = main.c storage_core.c led_driver.c
HDRS = storage_core.h led_driver.h
BUNDLE_DIR = storage_3d_pi_bundle

RAYLIB_CFLAGS := $(shell pkg-config --cflags raylib 2>/dev/null)
RAYLIB_LIBS   := $(shell pkg-config --libs raylib 2>/dev/null)
ifeq ($(strip $(RAYLIB_LIBS)),)
RAYLIB_LIBS = -lraylib -lGL -lm -lpthread -ldl -lrt -lX11
endif

.PHONY: all pi-drm pi-package clean

# Desktop Linux or Raspberry Pi OS (Wayland/X11)
all: $(TARGET)

$(TARGET): $(SRCS) $(HDRS)
	$(CC) $(CFLAGS) $(RAYLIB_CFLAGS) -o $@ $(SRCS) $(RAYLIB_LIBS) -lm

# Raspberry Pi Zero 2 W headless KMS/DRM kiosk build (when raylib is built with PLATFORM=PLATFORM_DRM)
pi-drm: $(SRCS) $(HDRS)
	$(CC) $(CFLAGS) -o $(TARGET) $(SRCS) -lraylib -lGLESv2 -lEGL -ldrm -lgbm -lpthread -lrt -lm -ldl

# Pack a single portable folder + .tar.gz ready to transfer to a Raspberry Pi Zero 2 W
pi-package: $(SRCS) $(HDRS) Makefile install_on_pi.sh
	rm -rf $(BUNDLE_DIR) $(BUNDLE_DIR).tar.gz
	mkdir -p $(BUNDLE_DIR)
	cp $(SRCS) $(HDRS) Makefile README.md install_on_pi.sh $(BUNDLE_DIR)/
	cp -r kiosk $(BUNDLE_DIR)/
	if [ -f ../database.db ]; then cp ../database.db $(BUNDLE_DIR)/database.db; fi
	chmod +x $(BUNDLE_DIR)/install_on_pi.sh $(BUNDLE_DIR)/kiosk/install_kiosk.sh
	tar -czf $(BUNDLE_DIR).tar.gz $(BUNDLE_DIR)
	@echo "Created $(BUNDLE_DIR)/ and $(BUNDLE_DIR).tar.gz"

clean:
	rm -f $(TARGET)
	rm -rf $(BUNDLE_DIR) $(BUNDLE_DIR).tar.gz
