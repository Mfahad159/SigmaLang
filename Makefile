# SigmaLang compiler - build with:  make
# Needs: gcc, flex, bison  (sudo apt install build-essential flex bison)

CC      = gcc
CFLAGS  = -Wall -g -Isrc -Ibuild
BUILD   = build
TARGET  = sigmac

SRCS    = src/main.c src/ast.c src/symtab.c src/semantic.c src/tac.c src/optimize.c src/codegen.c src/vm.c
GEN     = $(BUILD)/parser.tab.c $(BUILD)/lex.yy.c

all: $(TARGET)

$(BUILD):
	mkdir -p $(BUILD)

# Phase 3: Bison generates the LALR(1) parser (+ parser.output with all states)
$(BUILD)/parser.tab.c $(BUILD)/parser.tab.h: src/parser.y | $(BUILD)
	bison -d -v -o $(BUILD)/parser.tab.c src/parser.y

# Phase 2: Flex generates the scanner (DFA)
$(BUILD)/lex.yy.c: src/lexer.l $(BUILD)/parser.tab.h | $(BUILD)
	flex -o $(BUILD)/lex.yy.c src/lexer.l

$(TARGET): $(SRCS) $(GEN) src/*.h
	$(CC) $(CFLAGS) -o $@ $(SRCS) $(GEN) -lm

# run every example program through the compiler
test: $(TARGET)
	@for f in examples/*.sg; do echo "== $$f"; ./$(TARGET) --run $$f < /dev/null || true; done

clean:
	rm -rf $(BUILD) $(TARGET)

.PHONY: all test clean
