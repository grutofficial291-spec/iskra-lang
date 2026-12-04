CC ?= gcc
CFLAGS ?= -std=c11 -O2 -Wall -Wextra -Isrc -Ivendor/raylib
LDFLAGS ?= -Lvendor/raylib -lraylib -lopengl32 -lgdi32 -lwinmm -lshell32 -lm
SRC = src/value.c src/lexer.c src/ast.c src/parser.c src/compiler.c src/vm.c src/builtins.c src/gfx.c src/main.c

all: iskra.exe

iskra.exe: $(SRC)
	$(CC) $(CFLAGS) $(SRC) $(LDFLAGS) -o $@

test: iskra.exe
	./iskra.exe tests/basics.isk

clean:
	rm -f iskra.exe src/*.o

.PHONY: all test clean
