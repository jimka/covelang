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

SRCS := $(shell find $(SRCDIR) -name "*.cpp" -not -path "*.old/*")
OBJS := $(patsubst %,$(BUILDDIR)/%.o,$(basename $(SRCS)))
DEPS := $(OBJS:.o=.d)
INCS := -I$(SRCDIR)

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

$(TARGET): $(OBJS)
	@echo "  $(CXX) $@"
	$(Q)$(CXX) $^ -o $@ $(LDFLAGS) $(LDLIBS)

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
	$(Q)./tests/run.sh $(TARGET)

lint:
	@echo "  $(CXXTIDY) $(SRCS)"
	$(Q)$(CXXTIDY) --quiet --warnings-as-errors='*' $(SRCS) -- $(filter-out -MMD -MP,$(CXXFLAGS)) $(INCS)

.PHONY: clean test lint
