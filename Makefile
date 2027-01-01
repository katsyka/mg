CC = gcc
CFLAGS = -std=c99 -Wall -Wextra -g -fsanitize=address,undefined
SRCS = $(wildcard src/*.c)
TARGET = mg
PREFIX ?= /usr/local

.PHONY: all test install uninstall clean

all: $(TARGET)

$(TARGET): $(SRCS)
	$(CC) $(CFLAGS) $(SRCS) -o $(TARGET)

test: $(TARGET)
	./$(TARGET) examples/hello.mg > /dev/null
	./$(TARGET) examples/core_demo.mg > /dev/null
	./$(TARGET) examples/herd_demo.mg > /dev/null
	./$(TARGET) examples/ege_demo.mg > /dev/null
	./$(TARGET) examples/v1_test.mg
	./$(TARGET) check examples/lists_demo.mg > /dev/null
	./$(TARGET) check examples/web_demo.mg > /dev/null
	./$(TARGET) check examples/site_demo.mg > /dev/null
	./$(TARGET) check examples/calc_app.mg > /dev/null

install: $(TARGET)
	install -Dm755 $(TARGET) $(PREFIX)/bin/$(TARGET)

uninstall:
	rm -f $(PREFIX)/bin/$(TARGET)

clean:
	rm -f $(TARGET)
