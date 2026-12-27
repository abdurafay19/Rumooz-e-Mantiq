CC ?= gcc
CFLAGS ?= -O2
CFLAGS += -std=gnu11 -Wall -Wextra
LDLIBS = -lm

SOURCES = $(wildcard src/*.c)
OBJECTS = $(SOURCES:src/%.c=build/%.o)
EXAMPLES = $(sort $(wildcard examples/*.rmz))

.PHONY: all test dfa examples clean

all: build/rumooz build/dfa.bin

build/rumooz: $(OBJECTS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $^ $(LDLIBS)

build/%.o: src/%.c $(wildcard src/*.h) | build
	$(CC) $(CFLAGS) -c -o $@ $<

build/dfa.bin: src/dfa.bin | build
	cp $< $@

build:
	mkdir -p $@

test: all
	./tests/run_tests.sh

dfa:
	python3 tools/csv_to_dfa.py src/transition_table.csv -o src/dfa.bin

examples: all
	@for example in $(EXAMPLES); do \
		echo "== $$example"; \
		./build/rumooz -q $$example < /dev/null || exit 1; \
	done

clean:
	rm -rf build
