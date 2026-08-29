# SPDX-License-Identifier: GPL-3.0-or-later
CC ?= cc
PKG_CONFIG ?= pkg-config
PREFIX ?= /usr
BINDIR ?= $(PREFIX)/bin
DATADIR ?= $(PREFIX)/share
LIBDIR ?= $(PREFIX)/lib
BUILD_DIR ?= build
VERSION := 0.1.0-alpha.5
DOC_BINARY ?= synapse-doc

BASE_CPPFLAGS = -D_FORTIFY_SOURCE=3 -DSYNAPSE_KNOWLEDGE_VERSION='"$(VERSION)"'
BASE_CFLAGS = -O2 -g -std=c17 -Wall -Wextra -Wpedantic -Werror \
	-fstack-protector-strong -fPIE -march=x86-64 -mtune=generic
BASE_LDFLAGS = -Wl,-z,relro,-z,now -pie
PKGS = json-c libcrypto sqlite3

CORE_ROOT ?=
ifeq ($(strip $(CORE_ROOT)),)
CORE_CFLAGS = $(shell $(PKG_CONFIG) --cflags synapse-core)
CORE_LIBS = $(shell $(PKG_CONFIG) --libs synapse-core)
TEST_ENV =
else
CORE_CFLAGS = -I$(CORE_ROOT)$(PREFIX)/include
CORE_LIBS = -L$(CORE_ROOT)$(LIBDIR) -lsynapse-core
TEST_ENV = LD_LIBRARY_PATH=$(CORE_ROOT)$(LIBDIR)
endif
CORE_REPRO_FLAGS = $(if $(strip $(CORE_ROOT)),-ffile-prefix-map=$(abspath $(CORE_ROOT))=core \
	-fdebug-prefix-map=$(abspath $(CORE_ROOT))=core \
	-fmacro-prefix-map=$(abspath $(CORE_ROOT))=core,)

CPPFLAGS ?=
CFLAGS ?=
LDFLAGS ?=
LDLIBS ?=
SOURCES = src/main.c src/process.c src/vault.c src/index.c src/search.c \
	src/resolve.c src/output.c
OBJECTS = $(patsubst src/%.c,$(BUILD_DIR)/%.o,$(SOURCES))
TARGET = $(BUILD_DIR)/synapse-knowledge
REPRO_FLAGS = -ffile-prefix-map=$(abspath $(BUILD_DIR))=build \
	-fdebug-prefix-map=$(abspath $(BUILD_DIR))=build \
	-fmacro-prefix-map=$(abspath $(BUILD_DIR))=build \
	-ffile-prefix-map=$(CURDIR)=. -fdebug-prefix-map=$(CURDIR)=. \
	-fmacro-prefix-map=$(CURDIR)=.

.PHONY: all clean test install
all: $(TARGET)

$(BUILD_DIR):
	install -d -m 0755 "$@"

$(BUILD_DIR)/%.o: src/%.c src/knowledge_internal.h | $(BUILD_DIR)
	$(CC) $(BASE_CPPFLAGS) $(CPPFLAGS) $(BASE_CFLAGS) $(CFLAGS) $(REPRO_FLAGS) \
		$(CORE_REPRO_FLAGS) $(CORE_CFLAGS) \
		$(shell $(PKG_CONFIG) --cflags $(PKGS)) -c -o "$@" "$<"

$(TARGET): $(OBJECTS)
	$(CC) -o "$@" $(OBJECTS) $(BASE_LDFLAGS) $(LDFLAGS) $(CORE_LIBS) \
		$(shell $(PKG_CONFIG) --libs $(PKGS)) $(LDLIBS)

test: $(TARGET)
	$(TEST_ENV) ./tests/run.sh "$(abspath $(TARGET))" "$(DOC_BINARY)"

install: $(TARGET)
	install -D -m 0755 "$(TARGET)" "$(DESTDIR)$(BINDIR)/synapse-knowledge"
	install -D -m 0644 README.md \
		"$(DESTDIR)$(DATADIR)/doc/synapse-knowledge/README.md"
	install -D -m 0644 CHANGELOG.md \
		"$(DESTDIR)$(DATADIR)/doc/synapse-knowledge/CHANGELOG.md"
	install -D -m 0644 docs/architecture.md \
		"$(DESTDIR)$(DATADIR)/doc/synapse-knowledge/architecture.md"
	install -D -m 0644 docs/json-contracts.md \
		"$(DESTDIR)$(DATADIR)/doc/synapse-knowledge/json-contracts.md"
	install -D -m 0644 LICENSE \
		"$(DESTDIR)$(DATADIR)/licenses/synapse-knowledge/LICENSE"

clean:
	rm -rf "$(BUILD_DIR)"
