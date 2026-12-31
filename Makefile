CC = gcc
CFLAGS = -std=c99 -Wall -Wextra -g -fsanitize=address,undefined
SRCS = $(wildcard src/*.c)
TARGET = mg

.PHONY: all clean

all: $(TARGET)

$(TARGET): $(SRCS)
	$(CC) $(CFLAGS) $(SRCS) -o $(TARGET)

clean:
	rm -f $(TARGET)
