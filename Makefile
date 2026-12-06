CXX ?= c++
VERSION ?= $(shell cat VERSION 2>/dev/null || printf '1.0.0')
PREFIX ?= $(HOME)/.local
CXXFLAGS ?= -std=c++20 -O2 -Wall -Wextra -Wpedantic
CPPFLAGS ?=

SOURCE_DIR := src/++
OUTPUT_DIR := builds/$(VERSION)
LINUX_X86_DIR := $(OUTPUT_DIR)/linux-x86
WINDOWS_X86_64_DIR := $(OUTPUT_DIR)/windows-x86-64
CPP_SOURCES := $(SOURCE_DIR)/main.cpp $(SOURCE_DIR)/core.cpp
TEST_SOURCES := $(SOURCE_DIR)/tests.cpp $(SOURCE_DIR)/core.cpp
WINDOWS_CXX ?= x86_64-w64-mingw32-g++

.PHONY: all test python-test linux-x86 linux-x86-test windows-x86-64 windows-x86-64-test install uninstall clean

all: $(OUTPUT_DIR)/aarforge-install $(OUTPUT_DIR)/build $(OUTPUT_DIR)/python/worker.py $(OUTPUT_DIR)/assets/ascii-logo.ans

$(OUTPUT_DIR):
	mkdir -p "$@"

$(OUTPUT_DIR)/aarforge-install: $(CPP_SOURCES) $(SOURCE_DIR)/core.hpp | $(OUTPUT_DIR)
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -DAARFORGE_VERSION='"$(VERSION)"' $(CPP_SOURCES) -o "$@"
	chmod 755 "$@"

$(OUTPUT_DIR)/build: $(OUTPUT_DIR)/aarforge-install
	cp "$<" "$@"
	chmod 755 "$@"

$(OUTPUT_DIR)/python/worker.py: src/python/worker.py
	mkdir -p "$(OUTPUT_DIR)/python"
	cp "$<" "$@"
	chmod 755 "$@"

$(OUTPUT_DIR)/assets/ascii-logo.ans: assets/ascii-logo.ans
	mkdir -p "$(OUTPUT_DIR)/assets"
	cp "$<" "$@"

test: $(OUTPUT_DIR)/tests/core-tests
	"$(OUTPUT_DIR)/tests/core-tests"

python-test:
	python3 -m unittest discover -s src/python -p 'test_*.py'

$(OUTPUT_DIR)/tests/core-tests: $(TEST_SOURCES) $(SOURCE_DIR)/core.hpp
	mkdir -p "$(OUTPUT_DIR)/tests"
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) $(TEST_SOURCES) -o "$@"

linux-x86:
	mkdir -p "$(LINUX_X86_DIR)/python" "$(LINUX_X86_DIR)/assets"
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -m32 -DAARFORGE_VERSION='"$(VERSION)"' $(CPP_SOURCES) -o "$(LINUX_X86_DIR)/aarforge-install"
	cp "$(LINUX_X86_DIR)/aarforge-install" "$(LINUX_X86_DIR)/build"
	cp src/python/worker.py "$(LINUX_X86_DIR)/python/worker.py"
	cp assets/ascii-logo.ans "$(LINUX_X86_DIR)/assets/ascii-logo.ans"

linux-x86-test:
	mkdir -p "$(LINUX_X86_DIR)/tests"
	$(CXX) $(CPPFLAGS) $(CXXFLAGS) -m32 $(TEST_SOURCES) -o "$(LINUX_X86_DIR)/tests/core-tests"
	"$(LINUX_X86_DIR)/tests/core-tests"

windows-x86-64:
	mkdir -p "$(WINDOWS_X86_64_DIR)/python" "$(WINDOWS_X86_64_DIR)/assets"
	$(WINDOWS_CXX) $(CPPFLAGS) $(CXXFLAGS) -DAARFORGE_VERSION='"$(VERSION)"' -municode \
		$(CPP_SOURCES) -static -o "$(WINDOWS_X86_64_DIR)/aarforge-install.exe"
	cp "$(WINDOWS_X86_64_DIR)/aarforge-install.exe" "$(WINDOWS_X86_64_DIR)/build.exe"
	cp src/python/worker.py "$(WINDOWS_X86_64_DIR)/python/worker.py"
	cp assets/ascii-logo.ans "$(WINDOWS_X86_64_DIR)/assets/ascii-logo.ans"

windows-x86-64-test:
	mkdir -p "$(WINDOWS_X86_64_DIR)/tests"
	$(WINDOWS_CXX) $(CPPFLAGS) $(CXXFLAGS) $(TEST_SOURCES) -static \
		-o "$(WINDOWS_X86_64_DIR)/tests/core-tests.exe"

install: all
	install -d "$(PREFIX)/lib/aarforge/$(VERSION)" "$(PREFIX)/bin"
	cp -R "$(OUTPUT_DIR)/." "$(PREFIX)/lib/aarforge/$(VERSION)/"
	ln -sfn "$(PREFIX)/lib/aarforge/$(VERSION)/aarforge-install" "$(PREFIX)/bin/aarforge-install"
	ln -sfn "$(PREFIX)/lib/aarforge/$(VERSION)/build" "$(PREFIX)/bin/aarforge-build"
	@echo "Installed aarforge-install to $(PREFIX)/bin"
	@echo "Installed aarforge-build to $(PREFIX)/bin"
	@echo "Ensure $(PREFIX)/bin is on PATH."

uninstall:
	rm -f "$(PREFIX)/bin/aarforge-install" "$(PREFIX)/bin/aarforge-build"
	rm -rf "$(PREFIX)/lib/aarforge/$(VERSION)"

clean:
	rm -rf "$(OUTPUT_DIR)"
