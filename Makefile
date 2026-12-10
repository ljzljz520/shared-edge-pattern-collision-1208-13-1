CXX ?= g++
CXXFLAGS ?= -std=c++17 -O2 -Wall -Wextra -Wpedantic -pthread
LDFLAGS ?= -pthread

SRCDIR := src/nest
SRCS := $(wildcard $(SRCDIR)/*.cpp)
HDRS := $(wildcard $(SRCDIR)/*.hpp)
BUILD := build
BIN := $(BUILD)/nestctl

.PHONY: all build clean verify accept bench serve acceptance

all: $(BIN)

$(BIN): $(SRCS) $(HDRS) Makefile
	mkdir -p $(BUILD)
	$(CXX) $(CXXFLAGS) -I$(SRCDIR) $(SRCS) -o $@ $(LDFLAGS)

build: $(BIN)

verify: $(BIN)
	./$(BIN) verify --report reports/verify.json

accept: $(BIN)
	./$(BIN) accept --report reports/accept.json

bench: $(BIN)
	./$(BIN) bench --pairs 800000 --threads 4 --reps 3 --report reports/bench.json

serve: $(BIN)
	./$(BIN) serve --port 8080 --web web

acceptance: $(BIN)
	bash scripts/acceptance.sh

clean:
	rm -rf $(BUILD)
