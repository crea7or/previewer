# A small program, built with make
CC ?= cc
CFLAGS := -O2 -Wall \
          -Wextra
SOURCES = $(wildcard src/*.c)

.PHONY: all clean

all: hello

hello: $(SOURCES:.c=.o)
	$(CC) $(CFLAGS) -o $@ $^
	@echo "Built $@"  # done

debug: CFLAGS += -g
debug: all

ifeq ($(OS),Windows_NT)
  RM = del
endif

clean:
	$(RM) hello *.o
