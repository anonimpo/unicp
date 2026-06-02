CC = gcc
CFLAGS = -Wall -Wextra -O2 -Iinclude -DSUPPORT_IMAGE
TARGET = bin/unicp
TEST_TARGET = bin/unicp_test

SRC = src/main.c
OBJ = obj/main.o

.PHONY: all clean test

all: $(TARGET)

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

