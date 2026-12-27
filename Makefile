# make           builds build/itchbook and build/bench
# make test      all tests, plain and with the address and undefined-behaviour sanitizers (try: make -j4 test)
# make random    many more random streams through both books
SDK      := $(shell xcrun --show-sdk-path)
# Some versions of Apple's command line tools carry an incomplete second copy of the C++ headers that hides the
# good one, so say where the good one is.
CXXFLAGS := -std=c++20 -O3 -mcpu=native -Wall -Wextra -Wconversion -Wno-missing-field-initializers -Isrc \
            -nostdinc++ -isystem $(SDK)/usr/include/c++/v1
SANITIZE := -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all
HEADERS  := $(wildcard src/*.hpp bench/*.hpp tests/*.hpp) Makefile
TESTS    := parser books check
SEEDS    := 100 200 300 400 500 600 700 800 900 1000 1100 1200

all: build/itchbook build/bench build/shape

build/itchbook: src/main.cpp $(HEADERS)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $< -lz -o $@

build/itchbook_san: src/main.cpp $(HEADERS)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $(SANITIZE) $< -lz -o $@

build/bench build/shape: build/%: bench/%.cpp $(HEADERS)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $< -lz -o $@

build/test_%: tests/test_%.cpp $(HEADERS)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $< -lz -o $@

build/test_%_san: tests/test_%.cpp $(HEADERS)
	@mkdir -p build
	$(CXX) $(CXXFLAGS) $(SANITIZE) $< -lz -o $@

test: $(TESTS:%=run_%) $(TESTS:%=run_%_san)
	@echo "all tests passed"

# Every run gets its own folder, so that they can run at the same time.
run_%: build/test_%
	@mkdir -p build/files_$*
	TEST_DIR=build/files_$* ITCHBOOK=build/itchbook$(if $(findstring _san,$*),_san) build/test_$*
	@rm -rf build/files_$*

run_check: build/itchbook
run_check_san: build/itchbook_san

# More random streams, each with other random numbers.
random: build/test_books $(SEEDS:%=seed_%)
seed_%: build/test_books
	build/test_books $* 20000

clean:
	rm -rf build

.PHONY: all test random clean
.SECONDARY:
