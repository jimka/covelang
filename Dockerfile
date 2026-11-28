# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

# Container images for building Cove projects (docs/build.md, Container images). BuildKit builds only the stages
# the chosen target needs.
#
#   docker build -t cove .                             cove with gcc, the default target
#   docker build --target cove-clang -t cove:clang .   the same, plus clang
#   docker build --target test .                       runs the test suite against the installed cove
#
# Ubuntu 24.04 ships what Cove needs: libclang 18, and gcc 13 for C23's auto and typeof_unqual.

# Compiles cove. Only the installed files reach the images below.
FROM ubuntu:24.04 AS build

RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        clang clang-tidy g++ libclang-18-dev libclang-common-18-dev llvm-18-dev make \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src
COPY Makefile ./
COPY src ./src
COPY lib ./lib
COPY tools/perf2cpuprofile.py ./tools/
RUN make -j"$(nproc)" PROFILE=release && make PROFILE=release DESTDIR=/out install

# What cove needs to run: a C compiler, pkg-config, libclang and clang's built-in headers, which libclang reads.
# git is for CI checkouts and `cove init`. No ENTRYPOINT, as CI runners start a shell in the image.
FROM ubuntu:24.04 AS runtime

LABEL org.opencontainers.image.source="https://github.com/jimka/covelang" \
      org.opencontainers.image.description="The Cove compiler and its standard library, with gcc, for building Cove projects" \
      org.opencontainers.image.licenses="Apache-2.0 WITH LLVM-exception"

RUN apt-get update \
    && apt-get install -y --no-install-recommends \
        ca-certificates gcc git libc6-dev libclang1-18 libclang-common-18-dev pkg-config \
    && rm -rf /var/lib/apt/lists/*

COPY --from=build /out/usr/local/ /usr/local/
COPY LICENSE /usr/local/share/doc/cove/
WORKDIR /work
CMD ["bash"]

# For projects with cc = "clang". llvm-18-linker-tools has the linker plugin that clang's -flto needs.
FROM runtime AS cove-clang

RUN apt-get update \
    && apt-get install -y --no-install-recommends clang llvm-18-linker-tools \
    && rm -rf /var/lib/apt/lists/*

# The suite runs unprivileged, against the installed compiler, with both C compilers present.
FROM cove-clang AS test

# python3 runs the profile converter's test and the VS Code extension's checks (tests/project/test_vscode.sh); without
# node, gdb or LLDB here, the latter skips its other parts.
RUN apt-get update \
    && apt-get install -y --no-install-recommends python3 \
    && rm -rf /var/lib/apt/lists/*

RUN useradd --create-home tester
WORKDIR /home/tester/cove
COPY --chown=tester README.md LICENSE ./
COPY --chown=tester docs ./docs
COPY --chown=tester src/lex/lexer.cpp ./src/lex/
COPY --chown=tester editors ./editors
COPY --chown=tester tools/vscode ./tools/vscode
COPY --chown=tester tools/perf2cpuprofile.py ./tools/
COPY --chown=tester tests ./tests
USER tester
RUN bash tests/run.sh /usr/local/bin/cove

# Last, so that it is the default target.
FROM runtime AS cove
