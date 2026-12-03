CC      ?= gcc
CFLAGS  := -std=c11 -O3 -march=native -flto -Wall -Wextra -Wpedantic -Iinclude $(shell sdl2-config --cflags)
LDFLAGS := -flto $(shell sdl2-config --libs) -lm

CORE_SRCS := src/demo_rom.c src/config.c src/cpu.c src/mmu.c src/mbc.c src/ppu.c src/apu.c src/timer.c src/joypad.c
SRCS      := src/main.c $(CORE_SRCS) src/sdl_frontend.c
OBJS      := $(SRCS:.c=.o)
BIN       := gbc_emu
TEST_BIN  := test_core

.PHONY: all test clean

all: $(BIN)

$(BIN): $(OBJS)
	$(CC) $(OBJS) -o $@ $(LDFLAGS)

src/%.o: src/%.c include/gb.h
	$(CC) $(CFLAGS) -c $< -o $@

test: tests/test_core.c $(CORE_SRCS) include/gb.h
	$(CC) -std=c11 -O3 -Wall -Wextra -Wpedantic -Iinclude tests/test_core.c $(CORE_SRCS) -o $(TEST_BIN) -lm
	./$(TEST_BIN)

clean:
	rm -f $(OBJS) $(BIN) $(TEST_BIN)
