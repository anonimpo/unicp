CC = gcc
CFLAGS = -Wall -Wextra -O2 -Iinclude -DSUPPORT_IMAGE
TARGET = bin/unicp
TEST_TARGET = bin/unicp_test

SRC = src/main.c
OBJ = obj/main.o

.PHONY: all clean test musl zig

all: $(TARGET)

musl: CC = musl-gcc
musl: CFLAGS += -static
musl: $(TARGET)

zig: CC = zig cc
zig: CFLAGS += -target x86_64-linux-musl -O2
zig: $(TARGET)

$(TARGET): $(OBJ)
	@mkdir -p bin
	$(CC) $(CFLAGS) -o $@ $^

obj/%.o: src/%.c
	@mkdir -p obj
	$(CC) $(CFLAGS) -c -o $@ $<

test: $(TEST_TARGET)
	./$(TEST_TARGET)

$(TEST_TARGET): src/test.c src/main.c
	@mkdir -p bin
	$(CC) $(CFLAGS) -DTEST -o $@ $^

clean:
	rm -rf obj bin

