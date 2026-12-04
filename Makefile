# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# Builds the cove compiler.
#
# Adapted from the shared ~/cpp/_helper/Makefile template (same profiles, warning set and clang-tidy gate),
# copied in-repo so the repository builds on its own after a fresh clone.

verbose ?= 0

ifeq ($(verbose),1)
    Q :=
else
    Q := @
endif

PROFILE       ?= debug_checked
CXX           := clang++
CXXTIDY       := clang-tidy
CXXVERSION    := -std=c++20
SRCDIR        := src
ROOT_BUILDDIR := build
BUILDDIR      := $(ROOT_BUILDDIR)/$(PROFILE)
TARGET        := $(BUILDDIR)/cove
LIBDIR        := lib
PREFIX        ?= /usr/local

# The documentation website (mkdocs.yml). Its first build installs MkDocs and the Material theme, pinned in
# tools/mkdocs/requirements.txt, into a virtual environment under build/; only that install needs the network.
DOCS_VENV     := $(ROOT_BUILDDIR)/docs-venv
DOCS_STAMP    := $(DOCS_VENV)/installed
# NO_MKDOCS_2_WARNING silences the theme's notice about its successor, which it prints on every run.
MKDOCS        := NO_MKDOCS_2_WARNING=1 $(DOCS_VENV)/bin/mkdocs

# libclang reads the headers that `import c` names (ARCHITECTURE.md, step 6). Set LLVM_CONFIG for another version.
LLVM_CONFIG   ?= llvm-config-20

ifeq ($(shell command -v $(LLVM_CONFIG)),)
$(error $(LLVM_CONFIG) not found: install libclang 20 with its headers (libclang-20-dev), or set LLVM_CONFIG)
endif

LLVM_LIBDIR   := $(shell $(LLVM_CONFIG) --libdir)
LLVM_BINDIR   := $(shell $(LLVM_CONFIG) --bindir)

SRCS := $(shell find $(SRCDIR) -name "*.cpp" -not -path "*.old/*")
OBJS := $(patsubst %,$(BUILDDIR)/%.o,$(basename $(SRCS)))
DEPS := $(OBJS:.o=.d)
INCS := -I$(SRCDIR) -isystem $(shell $(LLVM_CONFIG) --includedir)
# The C compiler of every build is the clang of the LLVM installation that libclang comes from (docs/build.md).
INCS += -DCOVE_CLANG='"$(LLVM_BINDIR)/clang"'

CXXERRORFLAGS := \
	-pedantic \
	-Wall \
	-Wextra \
	-Wundef \
	-Werror=unused-result \
	-Werror=sign-compare \
	-Werror=conversion \
	-Werror=shadow \
	-Werror=cast-align \
	-Werror=switch-enum \
	-Werror=implicit-fallthrough \
	-Werror=missing-prototypes

ifeq ($(PROFILE),debug_checked)
    SANITIZERFLAGS := -fsanitize=address,undefined
    DEBUGFLAGS     := -g -fno-omit-frame-pointer
else ifeq ($(PROFILE),release)
    OPTFLAGS       := -O2
else
    $(error Unknown PROFILE '$(PROFILE)'. Use 'debug_checked' or 'release')
endif

COMMONFLAGS := -MMD -MP $(OPTFLAGS) $(CXXERRORFLAGS) $(DEBUGFLAGS) $(SANITIZERFLAGS)
CXXFLAGS := $(CXXVERSION) $(COMMONFLAGS)
LDFLAGS := $(SANITIZERFLAGS)
LDLIBS := -L$(LLVM_LIBDIR) -lclang -Wl,-rpath,$(LLVM_LIBDIR)

$(TARGET): $(OBJS) | $(ROOT_BUILDDIR)/lib/cove
	@echo "  $(CXX) $@"
	$(Q)$(CXX) $(OBJS) -o $@ $(LDFLAGS) $(LDLIBS)

# The compiler's default system directory is ../lib/cove beside it (spec 2.6): point it at the repo's lib/.
$(ROOT_BUILDDIR)/lib/cove:
	$(Q)mkdir -p $(dir $@) && ln -sfn ../../$(LIBDIR) $@

$(BUILDDIR)/%.o: %.cpp
	@mkdir -p $(dir $@)
	@echo "  $(CXXTIDY) $<"
	$(Q)$(CXXTIDY) --quiet --warnings-as-errors='*' $< -- $(filter-out -MMD -MP,$(CXXFLAGS)) $(INCS)
	@echo "  $(CXX) $<"
	$(Q)$(CXX) $(CXXFLAGS) $(INCS) -c $< -o $@

-include $(DEPS)

clean:
	rm -rf $(ROOT_BUILDDIR)

test: $(TARGET)
	$(Q)MKDOCS=$(if $(wildcard $(DOCS_STAMP)),$(abspath $(DOCS_VENV)/bin/mkdocs)) ./tests/run.sh $(TARGET)

# Installs cove as $(PREFIX)/bin/cove, the profile converter as $(PREFIX)/bin/cove-perf2cpuprofile (docs/profiling.md),
# the MCP server as $(PREFIX)/bin/cove-mcp (docs/build.md) and the standard library as $(PREFIX)/lib/cove, replacing an
# earlier one.
install: $(TARGET)
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(PREFIX)/lib
	install -m 755 $(TARGET) $(DESTDIR)$(PREFIX)/bin/cove
	install -m 755 tools/perf2cpuprofile.py $(DESTDIR)$(PREFIX)/bin/cove-perf2cpuprofile
	install -m 755 tools/cove_mcp.py $(DESTDIR)$(PREFIX)/bin/cove-mcp
	rm -rf $(DESTDIR)$(PREFIX)/lib/cove
	cp -R $(LIBDIR) $(DESTDIR)$(PREFIX)/lib/cove

lint:
	@echo "  $(CXXTIDY) $(SRCS)"
	$(Q)$(CXXTIDY) --quiet --warnings-as-errors='*' $(SRCS) -- $(filter-out -MMD -MP,$(CXXFLAGS)) $(INCS)

$(DOCS_STAMP): tools/mkdocs/requirements.txt
	python3 -m venv $(DOCS_VENV)
	$(DOCS_VENV)/bin/pip install --quiet --requirement $<
	touch $@

# Builds the website into build/site. --strict fails it on a broken link or anchor, a page missing from the nav, or a
# list run into a paragraph (tools/mkdocs/hooks.py).
docs: $(DOCS_STAMP)
	$(MKDOCS) build --strict

# Serves the website at http://127.0.0.1:8000 and rebuilds it on every change.
docs-serve: $(DOCS_STAMP)
	$(MKDOCS) serve

# The VS Code extension (docs/editors.md): the grammar, generated from the lexer's keywords when they change, and
# the package, written with Python's standard library, without npm or the network.
GRAMMAR := editors/vscode/syntaxes/cove.tmLanguage.json

$(GRAMMAR): src/lex/lexer.cpp tools/vscode/gen_grammar.py
	python3 tools/vscode/gen_grammar.py src/lex/lexer.cpp > $@.tmp && mv $@.tmp $@

vscode: $(GRAMMAR)
	python3 tools/vscode/package_vsix.py editors/vscode LICENSE $(ROOT_BUILDDIR)/cove.vsix

.PHONY: clean test lint install docs docs-serve vscode
