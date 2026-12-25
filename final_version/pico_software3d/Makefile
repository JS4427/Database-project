CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra -std=c11
TARGET = sim_host
SRCS = sim_host.c render3d.c storage_static.c

.PHONY: all run clean

all: $(TARGET)

$(TARGET): $(SRCS) render3d.h storage_static.h
	$(CC) $(CFLAGS) -o $@ $(SRCS) -lm

run: $(TARGET)
	./$(TARGET) ../database.db

clean:
	rm -f $(TARGET) preview_*.ppm preview_*.png
