# SPDX-License-Identifier: GPL-3.0-or-later
CC ?= cc
CXX ?= c++
PKG_CONFIG ?= pkg-config
PYTHON ?= python3
PREFIX ?= /usr
BINDIR ?= $(PREFIX)/bin
DATADIR ?= $(PREFIX)/share
LIBDIR ?= $(PREFIX)/lib
BUILD_DIR ?= build
VERSION := 0.1.0-alpha.4
SOURCE_DATE_EPOCH ?= 1
DOC_BINARY ?= synapse-doc
EDITOR_BINARY ?= synapse-editor
CHART_BINARY ?= synapse-chart
BUILD_GUI ?= auto

BASE_CPPFLAGS = -D_FORTIFY_SOURCE=3 -DSYNAPSE_KNOWLEDGE_VERSION='"$(VERSION)"'
BASE_CFLAGS = -O2 -g -std=c17 -Wall -Wextra -Wpedantic -Werror -fstack-protector-strong -fPIE -march=x86-64 -mtune=generic
BASE_CXXFLAGS = -O2 -g -std=c++17 -Wall -Wextra -Wpedantic -Werror -fstack-protector-strong -fPIC -march=x86-64 -mtune=generic
BASE_LDFLAGS = -Wl,-z,relro,-z,now -pie
PKGS = json-c libcrypto sqlite3
GUI_PKGS = Qt6Core Qt6Gui Qt6Widgets
GUI_TEST_PKGS = Qt6Core Qt6Gui Qt6Widgets Qt6Test
GUI_CXX_COMPAT := $(if $(findstring clang,$(shell $(CXX) --version 2>/dev/null)),-Wno-c++26-extensions,) \
	$(if $(findstring GCC,$(shell $(CXX) --version 2>/dev/null)),-Wno-sfinae-incomplete,)

QMAKE6 ?= qmake6
QT6_LIBEXECS := $(shell $(QMAKE6) -query QT_HOST_LIBEXECS 2>/dev/null)
MOC6 ?= $(QT6_LIBEXECS)/moc
RCC6 ?= $(QT6_LIBEXECS)/rcc
LRELEASE6 ?= lrelease6
GUI_DEPS_AVAILABLE := $(shell $(PKG_CONFIG) --exists $(GUI_PKGS) $(GUI_TEST_PKGS) >/dev/null 2>&1 \
	&& test -x "$(MOC6)" && test -x "$(RCC6)" \
	&& command -v "$(LRELEASE6)" >/dev/null 2>&1 \
	&& command -v "$(PYTHON)" >/dev/null 2>&1 && echo 1 || echo 0)
ifeq ($(BUILD_GUI),1)
ifeq ($(GUI_DEPS_AVAILABLE),0)
$(error BUILD_GUI=1 requires Qt 6 Core/Gui/Widgets/Test, moc/rcc/lrelease and Python 3)
endif
GUI_ENABLED := 1
else ifeq ($(BUILD_GUI),0)
GUI_ENABLED := 0
else
GUI_ENABLED := $(GUI_DEPS_AVAILABLE)
endif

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
CXXFLAGS ?=
LDFLAGS ?=
LDLIBS ?=
SOURCES = src/main.c src/process.c src/vault.c src/index.c src/resolve.c src/output.c
OBJECTS = $(patsubst src/%.c,$(BUILD_DIR)/%.o,$(SOURCES))
TARGET = $(BUILD_DIR)/synapse-knowledge
REPRO_FLAGS = -ffile-prefix-map=$(abspath $(BUILD_DIR))=build \
	-fdebug-prefix-map=$(abspath $(BUILD_DIR))=build \
	-fmacro-prefix-map=$(abspath $(BUILD_DIR))=build \
	-ffile-prefix-map=$(CURDIR)=. -fdebug-prefix-map=$(CURDIR)=. -fmacro-prefix-map=$(CURDIR)=.

GUI_TARGET = $(BUILD_DIR)/synapse-knowledge-gui
GUI_SOURCES = gui/main.cpp gui/models.cpp gui/json_command.cpp gui/source_projection.cpp gui/doc_preview.cpp gui/session.cpp gui/localization.cpp gui/window.cpp
GUI_HEADERS = gui/models.h gui/json_command.h gui/source_projection.h gui/doc_preview.h gui/session.h gui/localization.h gui/window.h
GUI_MOC = $(BUILD_DIR)/moc_models.cpp $(BUILD_DIR)/moc_session.cpp $(BUILD_DIR)/moc_localization.cpp
GUI_LOCALES := $(shell tr '\n' ' ' < gui/i18n/locales.txt)
GUI_FALLBACK_LOCALES := $(filter-out en_US,$(GUI_LOCALES))
GUI_QM := $(addprefix $(BUILD_DIR)/i18n/synapse-knowledge_,$(addsuffix .qm,$(GUI_LOCALES)))
GUI_QRC_FILE = $(BUILD_DIR)/resources.qrc
GUI_RCC = $(BUILD_DIR)/qrc_resources.cpp
GUI_TEST_MOC = $(BUILD_DIR)/test_gui_session.moc
GUI_TEST_TARGET = $(BUILD_DIR)/test-gui-session
ALL_TARGETS = $(TARGET)
ifeq ($(GUI_ENABLED),1)
ALL_TARGETS += $(GUI_TARGET)
endif

.PHONY: all cli gui clean test install
all: $(ALL_TARGETS)
cli: $(TARGET)

gui:
ifeq ($(GUI_ENABLED),1)
	$(MAKE) --no-print-directory "$(GUI_TARGET)" BUILD_GUI=1 CORE_ROOT="$(CORE_ROOT)"
else
	@echo "synapse-knowledge: Qt 6 GUI SDK unavailable" >&2; exit 1
endif

$(BUILD_DIR):
	install -d -m 0755 "$@"

$(BUILD_DIR)/%.o: src/%.c src/knowledge_internal.h | $(BUILD_DIR)
	$(CC) $(BASE_CPPFLAGS) $(CPPFLAGS) $(BASE_CFLAGS) $(CFLAGS) $(REPRO_FLAGS) \
		$(CORE_REPRO_FLAGS) $(CORE_CFLAGS) $(shell $(PKG_CONFIG) --cflags $(PKGS)) -c -o "$@" "$<"

$(TARGET): $(OBJECTS)
	$(CC) -o "$@" $(OBJECTS) $(BASE_LDFLAGS) $(LDFLAGS) $(CORE_LIBS) \
		$(shell $(PKG_CONFIG) --libs $(PKGS)) $(LDLIBS)

$(BUILD_DIR)/moc_%.cpp: gui/%.h | $(BUILD_DIR)
	"$(MOC6)" -f "$*.h" -o "$@" "$<"

$(BUILD_DIR)/i18n/synapse-knowledge_en_US.qm: gui/i18n/synapse-knowledge_en_US.ts | $(BUILD_DIR)
	install -d -m 0755 "$(BUILD_DIR)/i18n"
	"$(LRELEASE6)" -silent -fail-on-unfinished -fail-on-invalid "$<" -qm "$@"

$(BUILD_DIR)/i18n/synapse-knowledge_%.qm: gui/i18n/locales.txt \
		gui/i18n/synapse-knowledge_en_US.ts tools/generate-fallback-catalog.py | $(BUILD_DIR)
	install -d -m 0755 "$(BUILD_DIR)/i18n/ts"
	$(PYTHON) tools/generate-fallback-catalog.py --locale "$*" \
		--base gui/i18n/synapse-knowledge_en_US.ts \
		--output "$(BUILD_DIR)/i18n/ts/synapse-knowledge_$*.ts"
	"$(LRELEASE6)" -silent -fail-on-invalid \
		"$(BUILD_DIR)/i18n/ts/synapse-knowledge_$*.ts" -qm "$@"

$(GUI_QRC_FILE): gui/i18n/locales.txt $(GUI_QM) | $(BUILD_DIR)
	{ printf '%s\n' '<!DOCTYPE RCC><RCC version="1.0"><qresource prefix="/i18n">'; \
	  printf '%s\n' '<file alias="locales.txt">$(abspath gui/i18n/locales.txt)</file>'; \
	  for locale in $(GUI_LOCALES); do \
	    printf '%s\n' "<file alias=\"synapse-knowledge_$$locale.qm\">$(abspath $(BUILD_DIR))/i18n/synapse-knowledge_$$locale.qm</file>"; \
	  done; \
	  printf '%s\n' '</qresource></RCC>'; } >"$@"

$(GUI_RCC): $(GUI_QRC_FILE) | $(BUILD_DIR)
	SOURCE_DATE_EPOCH="$(SOURCE_DATE_EPOCH)" "$(RCC6)" -o "$@" "$<"

$(GUI_TARGET): $(GUI_SOURCES) $(GUI_HEADERS) $(GUI_MOC) $(GUI_RCC) $(TARGET) | $(BUILD_DIR)
	$(CXX) $(BASE_CPPFLAGS) $(CPPFLAGS) $(BASE_CXXFLAGS) $(CXXFLAGS) $(REPRO_FLAGS) \
		$(GUI_CXX_COMPAT) -Igui $(shell $(PKG_CONFIG) --cflags $(GUI_PKGS)) -o "$@" \
		$(GUI_SOURCES) $(GUI_MOC) $(GUI_RCC) $(BASE_LDFLAGS) $(LDFLAGS) \
		$(shell $(PKG_CONFIG) --libs $(GUI_PKGS)) $(LDLIBS)

$(GUI_TEST_MOC): tests/test_gui_session.cpp | $(BUILD_DIR)
	"$(MOC6)" -o "$@" "$<"

$(GUI_TEST_TARGET): tests/test_gui_session.cpp gui/models.cpp gui/json_command.cpp \
		gui/source_projection.cpp gui/doc_preview.cpp gui/session.cpp gui/localization.cpp gui/window.cpp \
		gui/models.h gui/json_command.h gui/source_projection.h gui/doc_preview.h gui/session.h \
		gui/localization.h gui/window.h \
		$(BUILD_DIR)/moc_models.cpp $(BUILD_DIR)/moc_session.cpp \
		$(BUILD_DIR)/moc_localization.cpp $(GUI_RCC) $(GUI_TEST_MOC) | $(BUILD_DIR)
	$(CXX) $(BASE_CPPFLAGS) $(CPPFLAGS) $(BASE_CXXFLAGS) $(CXXFLAGS) $(REPRO_FLAGS) \
		$(GUI_CXX_COMPAT) -Igui -I$(BUILD_DIR) \
		$(shell $(PKG_CONFIG) --cflags $(GUI_TEST_PKGS)) -o "$@" \
		tests/test_gui_session.cpp gui/models.cpp gui/json_command.cpp \
		gui/source_projection.cpp gui/doc_preview.cpp gui/session.cpp gui/localization.cpp gui/window.cpp \
		$(BUILD_DIR)/moc_models.cpp $(BUILD_DIR)/moc_session.cpp \
		$(BUILD_DIR)/moc_localization.cpp $(GUI_RCC) \
		$(BASE_LDFLAGS) $(LDFLAGS) $(shell $(PKG_CONFIG) --libs $(GUI_TEST_PKGS)) $(LDLIBS)

test: $(ALL_TARGETS) $(if $(filter 1,$(GUI_ENABLED)),$(GUI_TEST_TARGET),)
	$(PYTHON) ./tools/check-i18n.py
	$(TEST_ENV) ./tests/run.sh "$(abspath $(TARGET))" "$(DOC_BINARY)"
ifeq ($(GUI_ENABLED),1)
	$(TEST_ENV) QT_QPA_PLATFORM=offscreen \
		SYNAPSE_KNOWLEDGE_TEST_BACKEND="$(abspath $(TARGET))" \
		SYNAPSE_KNOWLEDGE_TEST_EDITOR="$(EDITOR_BINARY)" \
		SYNAPSE_KNOWLEDGE_TEST_DOC="$(DOC_BINARY)" \
		SYNAPSE_KNOWLEDGE_TEST_CHART="$(CHART_BINARY)" \
		"$(abspath $(GUI_TEST_TARGET))"
	$(TEST_ENV) ./tests/run_gui.sh "$(abspath $(GUI_TARGET))" \
		"$(abspath $(TARGET))" "$(EDITOR_BINARY)" "$(DOC_BINARY)" "$(CHART_BINARY)"
endif

install: $(ALL_TARGETS)
	install -D -m 0755 "$(TARGET)" "$(DESTDIR)$(BINDIR)/synapse-knowledge"
ifeq ($(GUI_ENABLED),1)
	install -D -m 0755 "$(GUI_TARGET)" "$(DESTDIR)$(BINDIR)/synapse-knowledge-gui"
	install -D -m 0644 data/org.synapse.Knowledge.desktop \
		"$(DESTDIR)$(DATADIR)/applications/org.synapse.Knowledge.desktop"
	for catalog in $(GUI_QM); do \
		install -D -m 0644 "$$catalog" \
			"$(DESTDIR)$(DATADIR)/synapse-knowledge/i18n/$${catalog##*/}"; \
	done
endif
	install -D -m 0644 README.md "$(DESTDIR)$(DATADIR)/doc/synapse-knowledge/README.md"
	install -D -m 0644 CHANGELOG.md "$(DESTDIR)$(DATADIR)/doc/synapse-knowledge/CHANGELOG.md"
	install -D -m 0644 docs/architecture.md "$(DESTDIR)$(DATADIR)/doc/synapse-knowledge/architecture.md"
	install -D -m 0644 docs/json-contracts.md "$(DESTDIR)$(DATADIR)/doc/synapse-knowledge/json-contracts.md"
	install -D -m 0644 docs/localization.md "$(DESTDIR)$(DATADIR)/doc/synapse-knowledge/localization.md"
	install -D -m 0644 LICENSE "$(DESTDIR)$(DATADIR)/licenses/synapse-knowledge/LICENSE"

clean:
	rm -rf "$(BUILD_DIR)"
