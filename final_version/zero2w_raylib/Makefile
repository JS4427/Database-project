CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra -std=c11
TARGET = storage_3d_raylib
SRCS = main.c storage_core.c led_driver.c
HDRS = storage_core.h led_driver.h

RAYLIB_CFLAGS := $(shell pkg-config --cflags raylib 2>/dev/null)
RAYLIB_LIBS   := $(shell pkg-config --libs raylib 2>/dev/null)
ifeq ($(strip $(RAYLIB_LIBS)),)
RAYLIB_LIBS = -lraylib -lGL -lm -lpthread -ldl -lrt -lX11
endif

.PHONY: all pi-drm clean

# Desktop Linux or Raspberry Pi OS (Wayland/X11)
all: $(TARGET)

$(TARGET): $(SRCS) $(HDRS)
	$(CC) $(CFLAGS) $(RAYLIB_CFLAGS) -o $@ $(SRCS) $(RAYLIB_LIBS) -lm

# Raspberry Pi Zero 2 W headless KMS/DRM kiosk build (when raylib is built with PLATFORM=PLATFORM_DRM)
pi-drm: $(SRCS) $(HDRS)
	$(CC) $(CFLAGS) -o $(TARGET) $(SRCS) -lraylib -lGLESv2 -lEGL -ldrm -lgbm -lpthread -lrt -lm -ldl

clean:
	rm -f $(TARGET)
