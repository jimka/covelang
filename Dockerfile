# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# Container images for building Cove projects (docs/build/container-images.md). BuildKit builds only the stages
# the chosen target needs.
#
#   docker build -t cove .              cove with clang 20, the default target
#   docker build --target test .        runs the test suite against the installed cove
#
# Ubuntu 24.04 ships what Cove needs: clang 20 and libclang 20, from noble-updates.

# Compiles cove with clang 20 and checks it with clang-tidy 20, the clang++ and clang-tidy of libclang's own LLVM, and
# builds simdutf for std::text::simdutf, which Ubuntu packages without its C API; cmake and git build simdutf, cloned
# from GitHub. Only the installed files reach the images below.
FROM ubuntu:24.04 AS build

RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        ca-certificates clang-20 clang-tidy-20 cmake g++ git libclang-20-dev libclang-common-20-dev llvm-20-dev make \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src
COPY Makefile ./
COPY src ./src
COPY lib ./lib
COPY tools ./tools
RUN make -j"$(nproc)" PROFILE=release && make -j"$(nproc)" PROFILE=release lint \
    && make PROFILE=release DESTDIR=/out install \
    && make simdutf SIMDUTF_PREFIX=/usr/local DESTDIR=/out

# What cove needs to run: clang 20, which brings libclang 20, clang's built-in headers, which libclang reads, the linker
# plugin of -flto, the C library's headers and the C++ runtime that simdutf's static library, under /usr/local, links
# with, and pkg-config. libclang-rt-20-dev holds clang 20's sanitizer runtimes, so -fsanitize=... links. llvm-20 holds
# llvm-objdump, which reads a release build's [[cpu]] copies for the gain warning (spec 7.18). python3 runs the
# installed cove-mcp and cove-perf2cpuprofile. git is for CI checkouts and `cove init`. No ENTRYPOINT, as CI runners
# start a shell in the image.
FROM ubuntu:24.04 AS runtime

LABEL org.opencontainers.image.source="https://github.com/jimka/covelang" \
      org.opencontainers.image.description="The Cove compiler and its standard library, with clang 20, for building Cove projects" \
      org.opencontainers.image.licenses="Apache-2.0 WITH LLVM-exception"

RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        ca-certificates clang-20 git libclang-rt-20-dev llvm-20 pkg-config python3 \
    && rm -rf /var/lib/apt/lists/*

COPY --from=build /out/usr/local/ /usr/local/
COPY LICENSE /usr/local/share/doc/cove/
WORKDIR /work
CMD ["bash"]

# The suite runs unprivileged, against the installed compiler.
FROM runtime AS test

# The cross linkers, C libraries and libgcc of AArch64 and RISC-V 64, so that tests/run.sh runs std's tests for them,
# the host's architecture apart, under QEMU's user mode. That needs QEMU registered with binfmt_misc's fix-binary
# flag on the host, as CI's docker/setup-qemu-action does; elsewhere tests/run.sh prints a SKIP line per run of each
# target. And zlib, which a page of The Book of Cove uses.
RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        binutils-aarch64-linux-gnu binutils-riscv64-linux-gnu \
        libc6-dev-arm64-cross libc6-dev-riscv64-cross libgcc-13-dev-arm64-cross libgcc-13-dev-riscv64-cross \
        zlib1g-dev \
    && rm -rf /var/lib/apt/lists/*

# python3, from the runtime image, runs the profile converter's test, the check of std::fmt's generated table, the prose
# checker's test, the style checker's checks of its fixtures and lib/, the check of the API reference, which reads the
# copy of lib/ below, cove-mcp's test (tests/project/test_query.sh) and the VS Code extension's checks
# (tests/project/test_vscode.sh); without node, gdb or LLDB here, the latter skips its other parts. The tests build
# their C libraries with `cc`, here clang.
RUN ln -s /usr/bin/clang-20 /usr/local/bin/cc

RUN useradd --create-home tester
WORKDIR /home/tester/cove
COPY --chown=tester README.md LICENSE ./
COPY --chown=tester docs ./docs
COPY --chown=tester src/lex/lexer.cpp ./src/lex/
COPY --chown=tester editors ./editors
COPY --chown=tester tools ./tools
COPY --chown=tester lib ./lib
COPY --chown=tester tests ./tests
COPY --chown=tester .agents/ssot ./.agents/ssot
USER tester
# What the image installs works: the Python scripts start, python3 running each and loading its imports,
# protoc-gen-cove answers an empty request, and a program built with the sanitizers docs/build.md and docs/profiling.md
# name links and runs.
RUN echo '{"jsonrpc":"2.0","id":1,"method":"ping"}' | cove-mcp | grep -qx '{"jsonrpc": "2.0", "id": 1, "result": {}}' \
    && cove-perf2cpuprofile </dev/null 2>&1 | grep -q 'no samples in the input' \
    && protoc-gen-cove </dev/null >/dev/null \
    && echo 'int main(void) { return 0; }' | clang-20 -x c -fsanitize=address,undefined -o /tmp/sanitized - \
    && ASAN_OPTIONS=detect_leaks=0 /tmp/sanitized
# Every std run, its target runs included (tests/CLAUDE.md, Container image and CI): CI is the only run of them per
# push, and its Arm runner the only native run of AArch64's target files.
RUN STD_TARGETS=1 bash tests/run.sh /usr/local/bin/cove

# Last, so that it is the default target.
FROM runtime AS cove
