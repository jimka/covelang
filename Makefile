# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# Builds the cove compiler.
#
# Adapted from the shared ~/cpp/_helper/Makefile template (same profiles, warning set and clang-tidy gate, which here
# runs in `make lint`, not in the build), copied in-repo so the repository builds on its own after a fresh clone.

verbose ?= 0

ifeq ($(verbose),1)
    Q :=
else
    Q := @
endif

# Without -j, half the processor's threads plus one jobs: one per core, plus one, on a processor with two threads a
# core. More saved nothing on a clean build and 10% of `make lint` at twice its memory (2026-12-13, Ryzen 9 7900, 24
# threads: a clean debug_checked build 12.9 s with 13 jobs and with 25; `make lint` 67 s and 2.5 GB more in use with
# 13, 60 s and 5.1 GB with 25). A -j on the command line wins: make 4.3 applies it over this one, and a make that shows
# it in MAKEFLAGS while reading this file skips this line. A sub-make (MAKELEVEL above 0), which `make test` starts to
# build its cove, shares its parent's jobs, as make 4.3 shows them in MAKEFLAGS only to recipes.
ifeq ($(filter -j%,$(MAKEFLAGS))$(filter-out 0,$(MAKELEVEL)),)
    MAKEFLAGS += -j$(shell echo $$(( $$(nproc) / 2 + 1 )))
endif

PROFILE       ?= debug_checked
CXXVERSION    := -std=c++20
SRCDIR        := src
ROOT_BUILDDIR := build
BUILDDIR      := $(ROOT_BUILDDIR)/$(PROFILE)
TARGET        := $(BUILDDIR)/cove
LIBDIR        := lib
# protoc-gen-cove, protoc's plugin for Cove, itself a program in Cove that this cove builds.
PLUGIN_DIR    := tools/protoc-gen-cove
PLUGIN        := $(PLUGIN_DIR)/build/release/protoc-gen-cove
PREFIX        ?= /usr/local

# The documentation website (mkdocs.yml). Its first build installs MkDocs and the Material theme, pinned in
# tools/mkdocs/requirements.txt, into a virtual environment under build/; only that install needs the network.
DOCS_VENV     := $(ROOT_BUILDDIR)/docs-venv
DOCS_STAMP    := $(DOCS_VENV)/installed
# NO_MKDOCS_2_WARNING silences the theme's notice about its successor, which it prints on every run.
MKDOCS        := NO_MKDOCS_2_WARNING=1 $(DOCS_VENV)/bin/mkdocs

# simdutf, which std::text::simdutf binds (docs/build/projects.md, Packages): `make simdutf` builds the release that the
# version and its commit pin, as a static library, into SIMDUTF_PREFIX. Ubuntu 24.04 packages no simdutf with the C API.
# SIMDUTF_REPO may name a local clone, which needs no network; the commit check guards the pin against a moved tag. The
# stamp names the commit, so a new pin builds again, and make test uses no build of an older one.
SIMDUTF_VERSION := v9.5.1
SIMDUTF_COMMIT  := 9392cd2a86fbf5639facf778f0da6888b19cb90b
SIMDUTF_REPO    ?= https://github.com/simdutf/simdutf.git
SIMDUTF_PREFIX  ?= $(abspath $(ROOT_BUILDDIR)/simdutf)
SIMDUTF_WORK    := $(ROOT_BUILDDIR)/simdutf-build
SIMDUTF_STAMP   := $(SIMDUTF_WORK)/installed-$(SIMDUTF_COMMIT)

# cglm and glm, which make bench-compare measures std::math against (docs/performance.md): `make bench-deps` fetches the
# releases the versions and their commits pin into BENCH_DEPS, cglm built as a static library with its cglm.pc, glm's
# headers as they are. Ubuntu 24.04 packages older releases (cglm 0.9.2, glm 0.9.9.8). CGLM_REPO and GLM_REPO may name
# local clones, which need no network; the commit checks guard the pins against a moved tag, and the stamps name them.
# yyjson, which std::json is measured against, comes the same way, and run.py compiles its one source file. The JSON
# documents that both read are three files of nativejson-benchmark at a commit, checked by JSON_SUMS; JSON_DATA_URL may
# be the file:// URL of a clone's data directory. Both go into directories named by their pins, so a new pin replaces
# nothing.
# zsv, which std::csv is measured against, comes the same way, at a commit, and run.py compiles its one source file. The
# CSV files are three of rust-csv's benchmark files at a commit, checked by CSV_SUMS; CSV_DATA_URL is like
# JSON_DATA_URL.
# tomlc17, which std::toml is measured against, comes by its commit, since no tag names it; TOMLC17_REPO may
# name a local clone. The TOML documents are a lock file and a manifest, of two projects at a commit each, checked by
# TOML_SUMS.
# pugixml, which std::xml is measured against, comes as yyjson does; expat, the other C parser, is the system's. The XML
# documents are the registries of Vulkan and OpenGL, of two projects at a commit each, checked by XML_SUMS.
# inih, which std::ini is measured against, comes as tomlc17 does; INIH_REPO may name a local clone. The INI files are
# PHP's configuration and Vim's desktop entry, of two projects at a commit each, checked by INI_SUMS.
# protozero, which std::protobuf is measured against, comes as pugixml does, and is only headers. The message is a map
# tile of mvt-fixtures at a commit, checked by PROTOBUF_SUMS. That project names no licence, so the tile is only
# fetched, never added to this repository.
CGLM_VERSION := v0.9.6
CGLM_COMMIT  := 144d1e7c29b3b0c6dede7917a0476cc95248559c
CGLM_REPO    ?= https://github.com/recp/cglm.git
GLM_VERSION  := 1.0.1
GLM_COMMIT   := 0af55ccecd98d4e5a8d1fad7de25ba429d60e863
GLM_REPO     ?= https://github.com/g-truc/glm.git
YYJSON_VERSION := 0.13.0
YYJSON_COMMIT  := 6447536015f3d600f3d65323b10976103b337ca7
YYJSON_REPO    ?= https://github.com/ibireme/yyjson.git
JSON_COMMIT    := 478d5727c2a4048e835a29c65adecc7d795360d5
JSON_DATA_URL  ?= https://raw.githubusercontent.com/miloyip/nativejson-benchmark/$(JSON_COMMIT)/data
JSON_FILES     := twitter.json citm_catalog.json canada.json
JSON_SUMS      := bench/compare/json.sha256
ZSV_COMMIT     := ad23296a86f2b000e5699cb79e1f9d5480f9e9d1
ZSV_REPO       ?= https://github.com/liquidaty/zsv.git
CSV_COMMIT     := 05612e87e6e92910d40d7214b70952b8434fef9b
CSV_DATA_URL   ?= https://raw.githubusercontent.com/BurntSushi/rust-csv/$(CSV_COMMIT)/examples/data/bench
CSV_FILES      := nfl.csv worldcitiespop.csv gtfs-mbta-stop-times.csv
CSV_SUMS       := bench/compare/csv.sha256
TOMLC17_COMMIT := 93f6a3eedeaeba594cd6b8831222e1e036823142
TOMLC17_REPO   ?= https://github.com/cktan/tomlc17.git
JITER_COMMIT   := 930f1c5f28f2869d7de39655b6d51f1ea1803fa1
TOML_RS_COMMIT := 8868c40c12de70362a292f840c0577971b2b55ee
TOML_DATA_URL  ?= https://raw.githubusercontent.com
TOML_FILES     := pydantic/jiter/$(JITER_COMMIT)/uv.lock \
                  toml-rs/toml/$(TOML_RS_COMMIT)/crates/benchmarks/src/Cargo.web-sys.toml
TOML_SUMS      := bench/compare/toml.sha256
PUGIXML_VERSION := v1.15
PUGIXML_COMMIT  := ee86beb30e4973f5feffe3ce63bfa4fbadf72f38
PUGIXML_REPO    ?= https://github.com/zeux/pugixml.git
VULKAN_COMMIT   := 952f776f6573aafbb62ea717d871cd1d6816c387
OPENGL_COMMIT   := 6af574a14089ccfee87efe230ebcdd8742859813
XML_DATA_URL    ?= https://raw.githubusercontent.com
XML_FILES       := KhronosGroup/Vulkan-Headers/$(VULKAN_COMMIT)/registry/vk.xml \
                   KhronosGroup/OpenGL-Registry/$(OPENGL_COMMIT)/xml/gl.xml
XML_SUMS        := bench/compare/xml.sha256
INIH_COMMIT  := 611ab51f8dd7ec583543815b0de693495045fbf8
INIH_REPO    ?= https://github.com/benhoyt/inih.git
PHP_COMMIT   := dd6e76cce27aaa0ed9f7520648ed1081dfb6af36
VIM_COMMIT   := e7e21018fc0b60c153c8e668f696d95e574cc5a4
INI_DATA_URL ?= https://raw.githubusercontent.com
INI_FILES    := php/php-src/$(PHP_COMMIT)/php.ini-development vim/vim/$(VIM_COMMIT)/runtime/vim.desktop
INI_SUMS     := bench/compare/ini.sha256
PROTOZERO_VERSION := v1.8.2
PROTOZERO_COMMIT  := af2f6e274e0a873a00e34d8c9ab99fca76898047
PROTOZERO_REPO    ?= https://github.com/mapbox/protozero.git
MVT_COMMIT        := 54e216ce6bb52c8ceee97b2b9f65438d8eb67b34
PROTOBUF_DATA_URL ?= https://raw.githubusercontent.com/mapbox/mvt-fixtures/$(MVT_COMMIT)
PROTOBUF_FILES    := real-world/osm-qa-astana/12-2860-1368.mvt
PROTOBUF_SUMS     := bench/compare/protobuf.sha256
UPB_VERSION := 37.1
UPB_ARCHIVE := protobuf-$(UPB_VERSION).tar.gz
UPB_URL     ?= https://github.com/protocolbuffers/protobuf/releases/download/v$(UPB_VERSION)/$(UPB_ARCHIVE)
BENCH_DEPS   ?= $(abspath $(ROOT_BUILDDIR)/bench-deps)
CGLM_STAMP   := $(BENCH_DEPS)/cglm-installed-$(CGLM_COMMIT)
GLM_STAMP    := $(BENCH_DEPS)/glm-fetched-$(GLM_COMMIT)
YYJSON_DIR   := $(BENCH_DEPS)/yyjson-$(YYJSON_COMMIT)
YYJSON_STAMP := $(YYJSON_DIR)/fetched
JSON_DIR     := $(BENCH_DEPS)/json-$(JSON_COMMIT)
JSON_STAMP   := $(JSON_DIR)/fetched
ZSV_DIR      := $(BENCH_DEPS)/zsv-$(ZSV_COMMIT)
ZSV_STAMP    := $(ZSV_DIR)/fetched
CSV_DIR      := $(BENCH_DEPS)/csv-$(CSV_COMMIT)
CSV_STAMP    := $(CSV_DIR)/fetched
TOMLC17_DIR   := $(BENCH_DEPS)/tomlc17-$(TOMLC17_COMMIT)
TOMLC17_STAMP := $(TOMLC17_DIR)/fetched
TOML_DIR      := $(BENCH_DEPS)/toml-$(JITER_COMMIT)-$(TOML_RS_COMMIT)
TOML_STAMP    := $(TOML_DIR)/fetched
PUGIXML_DIR   := $(BENCH_DEPS)/pugixml-$(PUGIXML_COMMIT)
PUGIXML_STAMP := $(PUGIXML_DIR)/fetched
XML_DIR       := $(BENCH_DEPS)/xml-$(VULKAN_COMMIT)-$(OPENGL_COMMIT)
XML_STAMP     := $(XML_DIR)/fetched
INIH_DIR      := $(BENCH_DEPS)/inih-$(INIH_COMMIT)
INIH_STAMP    := $(INIH_DIR)/fetched
INI_DIR       := $(BENCH_DEPS)/ini-$(PHP_COMMIT)-$(VIM_COMMIT)
INI_STAMP     := $(INI_DIR)/fetched
PROTOZERO_DIR   := $(BENCH_DEPS)/protozero-$(PROTOZERO_COMMIT)
PROTOZERO_STAMP := $(PROTOZERO_DIR)/fetched
PROTOBUF_DIR    := $(BENCH_DEPS)/protobuf-$(MVT_COMMIT)
PROTOBUF_STAMP  := $(PROTOBUF_DIR)/fetched
UPB_DIR       := $(BENCH_DEPS)/upb-$(UPB_VERSION)
UPB_STAMP     := $(UPB_DIR)/fetched

# libclang reads the headers that `import c` names (architecture/6-c-headers.md). Set LLVM_CONFIG for another version.
LLVM_CONFIG   ?= llvm-config-20

ifeq ($(shell command -v $(LLVM_CONFIG)),)
$(error $(LLVM_CONFIG) not found: install libclang 20 with its headers (libclang-20-dev), or set LLVM_CONFIG)
endif

LLVM_LIBDIR   := $(shell $(LLVM_CONFIG) --libdir)
LLVM_BINDIR   := $(shell $(LLVM_CONFIG) --bindir)

# cove is built and checked by the clang++ and clang-tidy of the same installation, so one clang version builds cove and
# compiles its programs. Taken from LLVM_CONFIG, not LLVM_BINDIR, which bench-compare sets to another C compiler's.
CXX           := $(shell $(LLVM_CONFIG) --bindir)/clang++
CXXTIDY       := $(shell $(LLVM_CONFIG) --bindir)/clang-tidy

SRCS := $(shell find $(SRCDIR) -name "*.cpp" -not -path "*.old/*")
OBJS := $(patsubst %,$(BUILDDIR)/%.o,$(basename $(SRCS)))
DEPS := $(OBJS:.o=.d)
INCS := -I$(SRCDIR) -isystem $(shell $(LLVM_CONFIG) --includedir)
# The C compiler of every build is the clang of the LLVM installation that libclang comes from (docs/build.md).
INCS += -DCOVE_CLANG='"$(LLVM_BINDIR)/clang"'
# cove loads libclang itself, when it first asks it something (src/sema/libclang.h), by the file that libclang.so, which
# only the development package has, names; in the LLVM installation's directory, where it finds clang's own headers.
INCS += -DCOVE_LIBCLANG='"$(LLVM_LIBDIR)/$(notdir $(realpath $(LLVM_LIBDIR)/libclang.so))"'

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
    # A UBSan report ends cove as an ASan report does (by SIGABRT under tests/run.sh's abort_on_error=1), so no check
    # of make test-checked passes with one. -O1, as ASan's documentation advises: make test-checked took 18 min 53 s
    # against 33 min 15 s at -O0 (2026-12-22), at the cost of some locals a debugger shows as optimized out.
    OPTFLAGS       := -O1
    SANITIZERFLAGS := -fsanitize=address,undefined -fno-sanitize-recover=undefined
    DEBUGFLAGS     := -g -fno-omit-frame-pointer
else ifeq ($(PROFILE),release)
    OPTFLAGS       := -O2
else
    $(error Unknown PROFILE '$(PROFILE)'. Use 'debug_checked' or 'release')
endif

COMMONFLAGS := -MMD -MP $(OPTFLAGS) $(CXXERRORFLAGS) $(DEBUGFLAGS) $(SANITIZERFLAGS)
CXXFLAGS := $(CXXVERSION) $(COMMONFLAGS)
# The build ID tells one build of cove from another in the keys of its caches (reader_identity).
LDFLAGS := $(SANITIZERFLAGS) -Wl,--build-id=sha1

$(TARGET): $(OBJS) | $(ROOT_BUILDDIR)/lib/cove
	@echo "  $(CXX) $@"
	$(Q)$(CXX) $(OBJS) -o $@ $(LDFLAGS)

# The compiler's default system directory is ../lib/cove beside it (spec 2.6): point it at the repo's lib/.
$(ROOT_BUILDDIR)/lib/cove:
	$(Q)mkdir -p $(dir $@) && ln -sfn ../../$(LIBDIR) $@

$(BUILDDIR)/%.o: %.cpp
	@mkdir -p $(dir $@)
	@echo "  $(CXX) $<"
	$(Q)$(CXX) $(CXXFLAGS) $(INCS) -c $< -o $@

-include $(DEPS)

clean:
	rm -rf $(ROOT_BUILDDIR) $(PLUGIN_DIR)/build

# `make test` runs tests/run.sh on the release cove, `make test-checked` on the debug_checked cove, where an ASan or
# UBSan report of cove fails a check; each builds its cove first, whatever PROFILE says. Once `make simdutf` has run,
# pkg-config finds its build first, so tests/run.sh runs std::text::simdutf's tests.
# `make test JOBS=n` runs at most n checks at once (default: half the CPUs plus one), as many as memory allows.
# `make test ONLY='run/* project/test_query'` runs only the checks whose names match one of the patterns.
# `make test FAILURES=now` prints a failing check's output under its line instead of at the end.
# `make test` takes a check's pass from its earlier runs while nothing the check reads has changed, kept in
# TEST_CACHE; `make test FRESH=1` runs every check, and `make test-checked` keeps no cache.
# `make test` runs std's tests in debug, release, release with asserts and under UBSan only, leaving out its target
# runs (wider instruction sets, COVE_STD_NO_RUNTIME_SIMD, other architectures) unless ONLY names them;
# `make test-checked` runs them all.
test: TEST_PROFILE := release
test-checked: TEST_PROFILE := debug_checked
test: override TEST_CACHE := $(abspath $(ROOT_BUILDDIR)/release/test-results)
test-checked: override TEST_CACHE :=
test: override STD_TARGETS := 0
test-checked: override STD_TARGETS := 1
test test-checked:
	$(Q)$(MAKE) --no-print-directory PROFILE=$(TEST_PROFILE) $(ROOT_BUILDDIR)/$(TEST_PROFILE)/cove
	$(Q)STD_TARGETS=$(STD_TARGETS) TEST_CACHE=$(TEST_CACHE) MKDOCS=$(if $(wildcard $(DOCS_STAMP)),$(abspath $(DOCS_VENV)/bin/mkdocs)) \
		PKG_CONFIG_PATH=$(if $(wildcard $(SIMDUTF_STAMP)),$(SIMDUTF_PREFIX)/lib/pkgconfig$${PKG_CONFIG_PATH:+:$$PKG_CONFIG_PATH},$$PKG_CONFIG_PATH) \
		./tests/run.sh $(ROOT_BUILDDIR)/$(TEST_PROFILE)/cove

$(PLUGIN): $(TARGET) $(PLUGIN_DIR)/cove.project $(wildcard $(PLUGIN_DIR)/source/*.cove) $(shell find $(LIBDIR) -name "*.cove")
	@echo "  $(TARGET) $@"
	$(Q)cd $(PLUGIN_DIR) && $(abspath $(TARGET)) build --release
	$(Q)touch $@

# Generates the checked-in modules of $(PLUGIN_DIR) and of std::protobuf's tests anew; needs protoc 27 or newer.
protobuf-modules: $(PLUGIN)
	$(Q)$(PLUGIN_DIR)/generate.sh $(PLUGIN) .

# Installs cove as $(PREFIX)/bin/cove, the profile converter as $(PREFIX)/bin/cove-perf2cpuprofile (docs/profiling.md),
# the MCP server as $(PREFIX)/bin/cove-mcp (docs/build.md), protoc's plugin as $(PREFIX)/bin/protoc-gen-cove
# (docs/std/protobuf.md) and the standard library as $(PREFIX)/lib/cove, replacing an earlier one.
install: $(TARGET) $(PLUGIN)
	install -d $(DESTDIR)$(PREFIX)/bin $(DESTDIR)$(PREFIX)/lib
	install -m 755 $(TARGET) $(DESTDIR)$(PREFIX)/bin/cove
	install -m 755 tools/perf2cpuprofile.py $(DESTDIR)$(PREFIX)/bin/cove-perf2cpuprofile
	install -m 755 tools/cove_mcp.py $(DESTDIR)$(PREFIX)/bin/cove-mcp
	install -m 755 $(PLUGIN) $(DESTDIR)$(PREFIX)/bin/protoc-gen-cove
	rm -rf $(DESTDIR)$(PREFIX)/lib/cove
	cp -R $(LIBDIR) $(DESTDIR)$(PREFIX)/lib/cove

# clang-tidy, with no .clang-tidy its default checks, the Clang Static Analyzer's, as an error gate, run by `make lint`
# and kept out of the build, where it took 84% of a clean build's CPU time (2026-12-13). Each source's stamp depends on
# its object, which its dependency file rebuilds when the source or a header it includes changes, so `make lint`
# checks in parallel and checks again only what changed since its last pass.
TIDYS := $(OBJS:.o=.tidy)

$(BUILDDIR)/%.tidy: %.cpp $(BUILDDIR)/%.o
	@echo "  $(CXXTIDY) $<"
	$(Q)$(CXXTIDY) --quiet --warnings-as-errors='*' $< -- $(filter-out -MMD -MP,$(CXXFLAGS)) $(INCS)
	$(Q)touch $@

lint: $(TIDYS)

$(DOCS_STAMP): tools/mkdocs/requirements.txt
	python3 -m venv $(DOCS_VENV)
	$(DOCS_VENV)/bin/pip install --quiet --requirement $<
	touch $@

# Builds the website into build/site. --strict fails it on a broken link or anchor, a page missing from the nav, or a
# list run into a paragraph (tools/mkdocs/hooks.py).
docs: $(DOCS_STAMP)
	$(MKDOCS) build --strict

# Writes the API reference, docs/api/, from lib/'s doc comments through this profile's cove (tools/docs/gen_api.py),
# which checks a program of every module, simdutf's binding too; `make PROFILE=release api-docs` takes seconds.
api-docs: $(TARGET)
	$(Q)PKG_CONFIG_PATH=$(if $(wildcard $(SIMDUTF_STAMP)),$(SIMDUTF_PREFIX)/lib/pkgconfig$${PKG_CONFIG_PATH:+:$$PKG_CONFIG_PATH},$$PKG_CONFIG_PATH) \
		python3 tools/docs/gen_api.py $(TARGET)

# Serves the website at http://127.0.0.1:8000 and rebuilds it on every change.
docs-serve: $(DOCS_STAMP)
	$(MKDOCS) serve

# Builds simdutf's library alone, without its tests, tools, benchmarks or iconv, and installs it, with its headers and
# simdutf.pc, into SIMDUTF_PREFIX under DESTDIR. Static, so programs run without a library path; position-independent,
# as clang links PIE executables.
$(SIMDUTF_STAMP):
	rm -rf $(SIMDUTF_WORK)
	git -c advice.detachedHead=false clone --quiet --depth 1 --branch $(SIMDUTF_VERSION) $(SIMDUTF_REPO) $(SIMDUTF_WORK)/src
	test "$$(git -C $(SIMDUTF_WORK)/src rev-parse HEAD)" = $(SIMDUTF_COMMIT)
	cmake -S $(SIMDUTF_WORK)/src -B $(SIMDUTF_WORK)/obj -DCMAKE_BUILD_TYPE=Release \
		-DCMAKE_INSTALL_PREFIX=$(SIMDUTF_PREFIX) -DCMAKE_INSTALL_LIBDIR=lib -DBUILD_SHARED_LIBS=OFF \
		-DCMAKE_POSITION_INDEPENDENT_CODE=ON -DSIMDUTF_TESTS=OFF -DSIMDUTF_TOOLS=OFF \
		-DSIMDUTF_BENCHMARKS=OFF -DSIMDUTF_ICONV=OFF
	cmake --build $(SIMDUTF_WORK)/obj -j"$$(nproc)"
	DESTDIR=$(DESTDIR) cmake --install $(SIMDUTF_WORK)/obj
	touch $@

simdutf: $(SIMDUTF_STAMP)

# Compares std with C, C++, Rust and Zig (docs/performance.md); needs clang++, cargo with its crates cached, the rustup
# toolchain 1.89 (LLVM 20), clang 22 (LLVM22_CONFIG), Zig 0.17.1 (ZIG), zlib, libdeflate, expat (libexpat1-dev),
# Abseil (libabsl-dev) and simdutf (make simdutf), which run.py --check checks before the second cove is built. std is
# also measured as compiled by clang 22, through a second cove built in build/compare-clang22 from the same sources with
# only its C compiler changed (LLVM_BINDIR sets COVE_CLANG alone). The Markdown alone goes to standard output,
# everything else to standard error. Never part of make test.
LLVM22_CONFIG ?= llvm-config-22
ZIG ?= zig
# The builds of make simdutf and make bench-deps come first on the search paths once they have run; an empty element
# would name the current directory, so a path that was unset stays without one.
BENCH_PKG_DIRS = $(if $(wildcard $(SIMDUTF_STAMP)),$(SIMDUTF_PREFIX)/lib/pkgconfig:)$(if $(wildcard $(CGLM_STAMP)),$(BENCH_DEPS)/cglm/lib/pkgconfig:)
BENCH_ENV = LLVM22_CONFIG=$(LLVM22_CONFIG) ZIG=$(ZIG) YYJSON_DIR=$(YYJSON_DIR) JSON_DIR=$(JSON_DIR) \
	ZSV_DIR=$(ZSV_DIR) CSV_DIR=$(CSV_DIR) \
	TOMLC17_DIR=$(TOMLC17_DIR) TOML_DIR=$(TOML_DIR) \
	PUGIXML_DIR=$(PUGIXML_DIR) XML_DIR=$(XML_DIR) \
	INIH_DIR=$(INIH_DIR) INI_DIR=$(INI_DIR) \
	PROTOZERO_DIR=$(PROTOZERO_DIR) PROTOBUF_DIR=$(PROTOBUF_DIR) UPB_DIR=$(UPB_DIR) \
	PKG_CONFIG_PATH=$(if $(BENCH_PKG_DIRS),$(patsubst %:,%,$(BENCH_PKG_DIRS))$${PKG_CONFIG_PATH:+:$$PKG_CONFIG_PATH},$$PKG_CONFIG_PATH) \
	CPLUS_INCLUDE_PATH=$(if $(wildcard $(GLM_STAMP)),$(BENCH_DEPS)/glm$${CPLUS_INCLUDE_PATH:+:$$CPLUS_INCLUDE_PATH},$$CPLUS_INCLUDE_PATH)

# cglm's library alone, without its tests, static, installed with its headers and cglm.pc into BENCH_DEPS/cglm.
$(CGLM_STAMP):
	rm -rf $(BENCH_DEPS)/cglm $(BENCH_DEPS)/cglm-build $(BENCH_DEPS)/cglm-installed-*
	git -c advice.detachedHead=false clone --quiet --depth 1 --branch $(CGLM_VERSION) $(CGLM_REPO) $(BENCH_DEPS)/cglm-build/src
	test "$$(git -C $(BENCH_DEPS)/cglm-build/src rev-parse HEAD)" = $(CGLM_COMMIT)
	cmake -S $(BENCH_DEPS)/cglm-build/src -B $(BENCH_DEPS)/cglm-build/obj -DCMAKE_BUILD_TYPE=Release \
		-DCMAKE_INSTALL_PREFIX=$(BENCH_DEPS)/cglm -DCMAKE_INSTALL_LIBDIR=lib -DCGLM_STATIC=ON -DCGLM_SHARED=OFF \
		-DCGLM_USE_TEST=OFF
	cmake --build $(BENCH_DEPS)/cglm-build/obj -j"$$(nproc)"
	cmake --install $(BENCH_DEPS)/cglm-build/obj
	touch $@

# glm is header-only: its clone is the include directory.
$(GLM_STAMP):
	rm -rf $(BENCH_DEPS)/glm $(BENCH_DEPS)/glm-fetched-*
	git -c advice.detachedHead=false clone --quiet --depth 1 --branch $(GLM_VERSION) $(GLM_REPO) $(BENCH_DEPS)/glm
	test "$$(git -C $(BENCH_DEPS)/glm rev-parse HEAD)" = $(GLM_COMMIT)
	touch $@

# yyjson is one C file with its header, which run.py compiles with each run's flags.
$(YYJSON_STAMP):
	git -c advice.detachedHead=false clone --quiet --depth 1 --branch $(YYJSON_VERSION) $(YYJSON_REPO) $(YYJSON_DIR)
	test "$$(git -C $(YYJSON_DIR) rev-parse HEAD)" = $(YYJSON_COMMIT)
	touch $@

$(JSON_STAMP):
	mkdir -p $(JSON_DIR)
	for file in $(JSON_FILES); do \
		curl --fail --silent --show-error --location -o $(JSON_DIR)/$$file $(JSON_DATA_URL)/$$file || exit 1; \
	done
	cd $(JSON_DIR) && sha256sum --check --quiet $(abspath $(JSON_SUMS))
	touch $@

# zsv has no release at the pinned commit, so the commit itself is fetched. Its zsv.h is zsv.h.in without the line that
# its own configure script replaces by the options of its command-line program.
$(ZSV_STAMP):
	git init --quiet $(ZSV_DIR)
	git -C $(ZSV_DIR) fetch --quiet --depth 1 $(ZSV_REPO) $(ZSV_COMMIT)
	git -C $(ZSV_DIR) -c advice.detachedHead=false checkout --quiet $(ZSV_COMMIT)
	sed '/^__ZSV_EXTRAS__DEFINE__$$/d' $(ZSV_DIR)/include/zsv.h.in > $(ZSV_DIR)/include/zsv.h
	touch $@

$(CSV_STAMP):
	mkdir -p $(CSV_DIR)
	for file in $(CSV_FILES); do \
		curl --fail --silent --show-error --location -o $(CSV_DIR)/$$file $(CSV_DATA_URL)/$$file || exit 1; \
	done
	cd $(CSV_DIR) && sha256sum --check --quiet $(abspath $(CSV_SUMS))
	touch $@

# tomlc17 is one C file with its header, as yyjson is.
$(TOMLC17_STAMP):
	git init --quiet $(TOMLC17_DIR)
	git -C $(TOMLC17_DIR) fetch --quiet --depth 1 $(TOMLC17_REPO) $(TOMLC17_COMMIT)
	git -C $(TOMLC17_DIR) checkout --quiet --detach $(TOMLC17_COMMIT)
	touch $@

$(TOML_STAMP):
	mkdir -p $(TOML_DIR)
	for file in $(TOML_FILES); do \
		curl --fail --silent --show-error --location -o $(TOML_DIR)/$${file##*/} $(TOML_DATA_URL)/$$file || exit 1; \
	done
	cd $(TOML_DIR) && sha256sum --check --quiet $(abspath $(TOML_SUMS))
	touch $@

# pugixml is one C++ file with its headers.
$(PUGIXML_STAMP):
	git -c advice.detachedHead=false clone --quiet --depth 1 --branch $(PUGIXML_VERSION) $(PUGIXML_REPO) $(PUGIXML_DIR)
	test "$$(git -C $(PUGIXML_DIR) rev-parse HEAD)" = $(PUGIXML_COMMIT)
	touch $@

$(XML_STAMP):
	mkdir -p $(XML_DIR)
	for file in $(XML_FILES); do \
		curl --fail --silent --show-error --location -o $(XML_DIR)/$${file##*/} $(XML_DATA_URL)/$$file || exit 1; \
	done
	cd $(XML_DIR) && sha256sum --check --quiet $(abspath $(XML_SUMS))
	touch $@

# inih is one C file with its header.
$(INIH_STAMP):
	git init --quiet $(INIH_DIR)
	git -C $(INIH_DIR) fetch --quiet --depth 1 $(INIH_REPO) $(INIH_COMMIT)
	git -C $(INIH_DIR) checkout --quiet --detach $(INIH_COMMIT)
	touch $@

$(INI_STAMP):
	mkdir -p $(INI_DIR)
	for file in $(INI_FILES); do \
		curl --fail --silent --show-error --location -o $(INI_DIR)/$${file##*/} $(INI_DATA_URL)/$$file || exit 1; \
	done
	cd $(INI_DIR) && sha256sum --check --quiet $(abspath $(INI_SUMS))
	touch $@

# protozero is header-only.
$(PROTOZERO_STAMP):
	git -c advice.detachedHead=false clone --quiet --depth 1 --branch $(PROTOZERO_VERSION) $(PROTOZERO_REPO) $(PROTOZERO_DIR)
	test "$$(git -C $(PROTOZERO_DIR) rev-parse HEAD)" = $(PROTOZERO_COMMIT)
	touch $@

$(PROTOBUF_STAMP):
	mkdir -p $(PROTOBUF_DIR)
	for file in $(PROTOBUF_FILES); do \
		curl --fail --silent --show-error --location -o $(PROTOBUF_DIR)/$${file##*/} $(PROTOBUF_DATA_URL)/$$file || exit 1; \
	done
	cd $(PROTOBUF_DIR) && sha256sum --check --quiet --ignore-missing $(abspath $(PROTOBUF_SUMS))
	touch $@

# protobuf's release, for upb and for make conformance. Its sum is with the map tile's, and each of the two checks passes
# over the file that is not in its directory. A failed check leaves no archive that the next run would take.
$(UPB_DIR)/$(UPB_ARCHIVE):
	mkdir -p $(UPB_DIR)
	curl --fail --silent --show-error --location -o $@ $(UPB_URL)
	cd $(UPB_DIR) && sha256sum --check --quiet --ignore-missing $(abspath $(PROTOBUF_SUMS)) || { rm -f $(UPB_ARCHIVE); exit 1; }

# upb is C source in protobuf's release, which run.py compiles with each run's flags.
$(UPB_STAMP): $(UPB_DIR)/$(UPB_ARCHIVE)
	tar -xzf $(UPB_DIR)/$(UPB_ARCHIVE) -C $(UPB_DIR) --strip-components=1 \
		$(addprefix protobuf-$(UPB_VERSION)/,LICENSE upb third_party/utf8_range)
	touch $@

bench-deps: $(CGLM_STAMP) $(GLM_STAMP) $(YYJSON_STAMP) $(JSON_STAMP) $(ZSV_STAMP) $(CSV_STAMP) $(TOMLC17_STAMP) $(TOML_STAMP) \
            $(PUGIXML_STAMP) $(XML_STAMP) \
            $(INIH_STAMP) $(INI_STAMP) $(PROTOZERO_STAMP) $(PROTOBUF_STAMP) $(UPB_STAMP)

bench-compare: $(TARGET)
	$(Q)command -v $(LLVM22_CONFIG) >/dev/null || { echo "bench-compare: $(LLVM22_CONFIG) not found; install clang 22 (apt.llvm.org's llvm.sh 22)" >&2; exit 1; }
	$(Q)$(BENCH_ENV) python3 bench/compare/run.py --check $(LLVM_BINDIR)/clang++
	$(Q)$(MAKE) PROFILE=release ROOT_BUILDDIR=$(ROOT_BUILDDIR)/compare-clang22 LLVM_BINDIR=$$($(LLVM22_CONFIG) --bindir) >&2
	$(Q)$(BENCH_ENV) python3 bench/compare/run.py $(abspath $(TARGET)) $(LLVM_BINDIR)/clang++ $(abspath $(ROOT_BUILDDIR)/compare-clang22/release/cove)

# Google's conformance suite for Protocol Buffers: its runner and protoc, built from protobuf's release, and its tests of
# the binary format against tests/conformance/main.cove, a program on the modules that the plugin writes for the suite's
# schemas. It needs CMake, a C++ compiler of C++17 and the network: CMake fetches Abseil and jsoncpp, by the tags that
# protobuf's release names. Nothing is installed. Never part of make test. The runner fails at a test that fails and is
# not in failures.txt, and at one there that passes.
CONFORMANCE_DIR    := $(ROOT_BUILDDIR)/conformance
CONFORMANCE_SOURCE := $(CONFORMANCE_DIR)/protobuf-$(UPB_VERSION)
CONFORMANCE_STAMP  := $(CONFORMANCE_DIR)/built-$(UPB_VERSION)
CONFORMANCE_PROTOS := conformance/conformance.proto \
                      $(addprefix conformance/test_protos/test_messages_,edition2023.proto edition2026.proto) \
                      $(addprefix editions/golden/test_messages_,proto2_editions.proto proto3_editions.proto) \
                      $(addprefix google/protobuf/,any.proto duration.proto empty.proto field_mask.proto struct.proto \
                          timestamp.proto wrappers.proto test_messages_proto2.proto test_messages_proto3.proto)

# Half the processor's threads, as for cove: a compile of protobuf's C++ takes up to 1 GB.
$(CONFORMANCE_STAMP): $(UPB_DIR)/$(UPB_ARCHIVE)
	rm -rf $(CONFORMANCE_DIR)
	mkdir -p $(CONFORMANCE_DIR)
	tar -xzf $< -C $(CONFORMANCE_DIR)
	cmake -S $(CONFORMANCE_SOURCE) -B $(CONFORMANCE_DIR)/obj -DCMAKE_BUILD_TYPE=Release \
		-Dprotobuf_BUILD_CONFORMANCE=ON -Dprotobuf_BUILD_TESTS=OFF -Dprotobuf_FORCE_FETCH_DEPENDENCIES=ON \
		-Dprotobuf_INSTALL=OFF
	cmake --build $(CONFORMANCE_DIR)/obj --target conformance_test_runner protoc -j"$$(($$(nproc) / 2 + 1))"
	touch $@

conformance: $(CONFORMANCE_STAMP) $(PLUGIN)
	$(Q)mkdir -p $(CONFORMANCE_DIR)/modules
	$(Q)$(CONFORMANCE_DIR)/obj/protoc --plugin=protoc-gen-cove=$(PLUGIN) --cove_out=$(CONFORMANCE_DIR)/modules \
		-I $(CONFORMANCE_SOURCE)/src -I $(CONFORMANCE_SOURCE) $(CONFORMANCE_PROTOS)
	$(Q)COVE_PATH=$(CONFORMANCE_DIR)/modules $(TARGET) build tests/conformance/main.cove -Werror \
		-d $(CONFORMANCE_DIR)/c -o $(CONFORMANCE_DIR)/testee
	$(Q)$(CONFORMANCE_DIR)/obj/conformance_test_runner --enforce_recommended --maximum_edition 2026 \
		--failure_list tests/conformance/failures.txt --output_dir $(CONFORMANCE_DIR) $(CONFORMANCE_DIR)/testee

# The VS Code extension (docs/editors.md): the grammar, generated from the lexer's keywords when they change, and
# the package, written with Python's standard library, without npm or the network.
GRAMMAR := editors/vscode/syntaxes/cove.tmLanguage.json

$(GRAMMAR): src/lex/lexer.cpp tools/vscode/gen_grammar.py
	python3 tools/vscode/gen_grammar.py src/lex/lexer.cpp > $@.tmp && mv $@.tmp $@

vscode: $(GRAMMAR)
	python3 tools/vscode/package_vsix.py editors/vscode LICENSE $(ROOT_BUILDDIR)/cove.vsix

.PHONY: clean test test-checked lint install protobuf-modules docs docs-serve api-docs vscode simdutf bench-deps \
        bench-compare conformance
