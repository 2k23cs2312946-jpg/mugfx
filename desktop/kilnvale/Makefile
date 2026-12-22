CC      ?= cc
SRC     := mood.c body.c app.c test_stage1.c
LIBS    := -lm
BIN_DIR := build

.PHONY: test test-asan test-c99 clean

test: $(BIN_DIR)/test_stage1
	./$(BIN_DIR)/test_stage1

test-asan: $(SRC) | $(BIN_DIR)
	$(CC) -std=c11 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-omit-frame-pointer $(SRC) -o $(BIN_DIR)/test_stage1_asan $(LIBS)
	./$(BIN_DIR)/test_stage1_asan

test-c99: $(SRC) | $(BIN_DIR)
	$(CC) -std=c99 -O2 -Wall -Wextra -Werror -fno-strict-aliasing $(SRC) -o $(BIN_DIR)/test_stage1_c99 $(LIBS)
	./$(BIN_DIR)/test_stage1_c99

$(BIN_DIR)/test_stage1: $(SRC) | $(BIN_DIR)
	$(CC) -std=c11 -O2 -Wall -Wextra -Werror $(SRC) -o $@ $(LIBS)

$(BIN_DIR):
	mkdir -p $(BIN_DIR)

clean:
	rm -rf $(BIN_DIR)
