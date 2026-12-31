CC = gcc
CFLAGS = -std=c99 -Wall -Wextra -g -fsanitize=address,undefined
SRCS = $(wildcard src/*.c)
TARGET = mg
PREFIX ?= /usr/local

.PHONY: all install uninstall clean

all: $(TARGET)

$(TARGET): $(SRCS)
	$(CC) $(CFLAGS) $(SRCS) -o $(TARGET)

install: $(TARGET)
	install -Dm755 $(TARGET) $(PREFIX)/bin/$(TARGET)

uninstall:
	rm -f $(PREFIX)/bin/$(TARGET)

clean:
	rm -f $(TARGET)
