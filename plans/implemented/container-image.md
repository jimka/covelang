# Container Image — Implementation Plan

## Overview

This plan adds container images for building Cove projects without installing Cove or its dependencies, on a developer's machine or in CI (GitHub Actions, GitLab CI). A multi-stage `Dockerfile` at the repo root builds `cove` with `make PROFILE=release`, installs it with the standard library into an Ubuntu 24.04 image that holds what `cove` needs at run time, and offers a clang variant and a `test` stage that runs the whole test suite against the installed compiler. A GitHub Actions workflow, `.github/workflows/ci.yml`, builds the `test` stage on every push and pull request, and on a version tag `vX.Y.Z` publishes both images to `ghcr.io/jimka/cove`. A new section of [docs/build.md](docs/build.md) documents the images, local use, GitHub and GitLab examples, adding C libraries, and static linking for older distributions.

There is no `src/` change. The work touches only tooling and documents: the Dockerfile, `.dockerignore`, the workflow, two lines of [tests/run.sh](tests/run.sh) (so a document may hold `yaml` and `dockerfile` code blocks), and the documents CLAUDE.md names.

**Budget** (lines, comments and blank lines included):

| File | Budget |
|---|---|
| `Dockerfile` (new) | at most 66 |
| `.dockerignore` (new) | 9 |
| `.github/workflows/ci.yml` (new) | at most 65 |
| `tests/run.sh` | 2 lines changed |
| **Tooling, total** | **at most 142** |
| `docs/build.md` | at most 75 added |
| `README.md` | at most 2 added |
| `CLAUDE.md` | 2 lines changed, 1 bullet added |
| `NOTES.md` | 2 clauses |

---

## Decisions Made by the User

- **An image for building Cove projects**, usable locally without installing dependencies and in GitHub and GitLab pipelines.
- **The outline** ("Plan it!"): (1) the image files, a gcc default image plus a clang variant; (2) CI for Cove itself, a GitHub Actions workflow in this repo that builds the image's test stage on every push and pull request; (3) publishing to GHCR, `ghcr.io/jimka/cove`, when a version tag is pushed, so pipelines pin `ghcr.io/jimka/cove:<version>`; (4) a section in `docs/build.md` with GitHub and GitLab examples, local use with `-u` and `-v`, and static-linking advice for older distributions.
- **The repo** is `github.com/jimka/covelang`, private for now, under Apache-2.0 WITH LLVM-exception ([LICENSE](LICENSE)).
- **Keep designs minimal**, with a hard size budget and the simplest design (standing preference).

Everything else in this plan is a proposal of the plan, not a user decision. The prototype this plan grew from was simplified in four places: no base-image digest, no `LANG`, no example files outside the docs, and the image carries `LICENSE`.[^prototype]

---

## Architecture Decisions

### Follow the user's sqladmin release workflow

The publishing job follows the precedent of the user's own project `~/typescript/sqladmin`: [.github/workflows/release.yml](/home/jika/typescript/sqladmin/.github/workflows/release.yml) builds from a checkout with `docker/setup-buildx-action`, logs in to `ghcr.io` with `GITHUB_TOKEN`, pushes with `docker/build-push-action` on a version tag, grants `packages: write` to that job only, and caches layers in GitHub's cache (`type=gha`). Its [Dockerfile](/home/jika/typescript/sqladmin/Dockerfile) uses an unpinned official base image tag. This repo has no container or CI files of its own to follow.[^precedent]

Two deviations from sqladmin, both because this repo needs less:

- no `docker/metadata-action`: the four tags are written out in the workflow, from the tag name without its `v`;[^no-metadata]
- `linux/amd64` only, so no QEMU step.[^amd64]

### One Dockerfile at the repo root with five stages

`Dockerfile` and `.dockerignore` sit at the repo root, so `docker build .` works with no `-f`.[^root] The stages, in this order:

| Stage | From | Holds | Built by |
|---|---|---|---|
| `build` | `ubuntu:24.04` | clang, clang-tidy, g++, libclang-18-dev, libclang-common-18-dev, llvm-18-dev, make; runs `make PROFILE=release` and `make install` into `/out` | every other stage, through `runtime` |
| `runtime` | `ubuntu:24.04` | ca-certificates, gcc, git, libc6-dev, libclang1-18, libclang-common-18-dev, pkg-config; `/out/usr/local` and `LICENSE` copied in | `cove` |
| `cove-clang` | `runtime` | adds clang and llvm-18-linker-tools | `--target cove-clang` |
| `test` | `cove-clang` | README.md, docs and tests as user `tester`; runs `tests/run.sh /usr/local/bin/cove` | `--target test`, CI |
| `cove` | `runtime` | nothing more | the default target, being last |

Each package has a reason:

- `libclang-common-18-dev` holds clang's built-in headers (`stddef.h`), which libclang needs to read any C header.[^builtin-headers]
- `git` serves CI checkouts and `cove init`; `ca-certificates` lets git fetch over HTTPS.
- `llvm-18-linker-tools` holds the linker plugin that clang's `-flto` needs, and the release profile's `lto` is on by default.

The images have no `ENTRYPOINT`, `WORKDIR /work` and `CMD ["bash"]`.[^no-entrypoint] The clang image does not set `CC`: a project selects clang with `cc = "clang"` or `--cc clang`, as anywhere else.[^no-cc]

`runtime` carries three OCI labels: `org.opencontainers.image.source=https://github.com/jimka/covelang`, which links the GHCR package to the repository, a one-line `description`, and `licenses="Apache-2.0 WITH LLVM-exception"`. The image ships `LICENSE` at `/usr/local/share/doc/cove/LICENSE`, as Apache-2.0 asks of anyone who passes the work on.

`.dockerignore` is an allowlist: everything is ignored except `LICENSE`, `Makefile`, `README.md`, `docs/`, `lib/`, `src/` and `tests/`, so a local `build/`, `.worktrees/` or `.git` never enters the context.

The `test` stage runs as an unprivileged user, because root passes permission checks that a user fails. It runs with both C compilers installed, so the project tests that use clang run.

### One workflow, two jobs

`.github/workflows/ci.yml` has a `test` job and a `publish` job.

| Event | `test` | `publish` | Tags pushed |
|---|---|---|---|
| push to any branch, such as `main` or `feature/x` | runs | skipped | none |
| pull request | runs | skipped | none |
| push of tag `v0.1.0` | runs | runs after `test` passes | `0.1.0`, `latest`, `0.1.0-clang`, `clang` |
| push of tag `v0.2.0-rc1` or `release-1` | no run | no run | none |

- **Triggers:** `push` with `branches: ["**"]` and `tags: ["v[0-9]+.[0-9]+.[0-9]+"]`, and `pull_request`. A `push` filter that names only `tags` would stop branch pushes from running at all, so both lists are needed.[^filters]
- **Permissions:** `contents: read` at the top; `publish` adds `packages: write`.
- **`test`:** checkout, buildx, then `build-push-action` with `target: test`, no push, `cache-from: type=gha` and `cache-to: type=gha,mode=max`. A failing test fails the `RUN` of the `test` stage, and so the job.
- **`publish`:** `needs: test` and `if: startsWith(github.ref, 'refs/tags/v')`. Checkout, buildx, `docker/login-action` to `ghcr.io` with `github.actor` and `secrets.GITHUB_TOKEN`, a step that writes `version=${GITHUB_REF_NAME#v}` to `$GITHUB_OUTPUT`, then two `build-push-action` steps with `push: true` and `cache-from: type=gha`: target `cove` tagged `<version>` and `latest`, target `cove-clang` tagged `<version>-clang` and `clang`. The `test` job filled the cache, so they rebuild nothing.
- **Action versions:** the current majors on 2026-11-25: `actions/checkout@v7`, `docker/setup-buildx-action@v4`, `docker/login-action@v4`, `docker/build-push-action@v7`.

The image name is written out as `ghcr.io/jimka/cove`, since the repository is named `covelang`.

Tag names, with release `v0.1.0`:

| Tag | Image | Moves on the next release |
|---|---|---|
| `ghcr.io/jimka/cove:0.1.0` | gcc | no |
| `ghcr.io/jimka/cove:latest` | gcc | yes |
| `ghcr.io/jimka/cove:0.1.0-clang` | clang | no |
| `ghcr.io/jimka/cove:clang` | clang | yes |

`latest` exists so that `docker run ghcr.io/jimka/cove` works with no tag; the docs tell CI to pin the version.[^tags]

### The examples live in the docs only

The GitHub and GitLab examples, a derived image's Dockerfile and the static-linking `cove.project` lines are code blocks in `docs/build.md`, not files in the repo.[^examples] The implementer checks the two CI examples once with actionlint and GitLab's schema (Verification).

A document's code fences may name only the languages that `tests/run.sh` lists. The plan adds `yaml` and `dockerfile` to that list and to CLAUDE.md's copy of it, so the examples are highlighted on GitHub and on the website.[^languages]

### No Makefile target

The docs give the `docker build` commands. A `make image` target would not help the readers who need the image: the [Makefile:39-41](Makefile#L39-L41) stops with an error when `llvm-config-18` is missing, before any target runs.

### The Dockerfile gets the license header

The Dockerfile runs commands, as the Makefile does, so it starts with the three-line license header, and CLAUDE.md's list of files that carry it gains "the Dockerfile". `.dockerignore` and the workflow are configuration, like [mkdocs.yml](mkdocs.yml), and carry none.

---

## Internal Structure

The Dockerfile, in full apart from the wording of comments. Built on `be88490`, its `test` stage passed the whole suite there (`341 passed, 0 failed`).

```dockerfile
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

RUN useradd --create-home tester
WORKDIR /home/tester/cove
COPY --chown=tester README.md ./
COPY --chown=tester docs ./docs
COPY --chown=tester tests ./tests
USER tester
RUN bash tests/run.sh /usr/local/bin/cove

# Last, so that it is the default target.
FROM runtime AS cove
```

The workflow, in full (62 lines; actionlint 1.7.12 reports nothing):

```yaml
# Builds the container images of the Dockerfile and runs the test suite in them; a version tag also publishes them
# to ghcr.io/jimka/cove (docs/build.md, Container images).
name: CI

on:
  push:
    branches: ["**"]
    tags: ["v[0-9]+.[0-9]+.[0-9]+"]
  pull_request:

permissions:
  contents: read

jobs:
  test:
    runs-on: ubuntu-latest
    steps:
      - uses: actions/checkout@v7
      - uses: docker/setup-buildx-action@v4
      - uses: docker/build-push-action@v7
        with:
          context: .
          target: test
          cache-from: type=gha
          cache-to: type=gha,mode=max

  publish:
    needs: test
    if: startsWith(github.ref, 'refs/tags/v')
    runs-on: ubuntu-latest
    permissions:
      contents: read
      packages: write
    steps:
      - uses: actions/checkout@v7
      - uses: docker/setup-buildx-action@v4
      - uses: docker/login-action@v4
        with:
          registry: ghcr.io
          username: ${{ github.actor }}
          password: ${{ secrets.GITHUB_TOKEN }}
      # The release without its v: tag v0.1.0 publishes cove:0.1.0.
      - id: version
        run: echo "version=${GITHUB_REF_NAME#v}" >> "$GITHUB_OUTPUT"
      - uses: docker/build-push-action@v7
        with:
          context: .
          target: cove
          push: true
          tags: |
            ghcr.io/jimka/cove:${{ steps.version.outputs.version }}
            ghcr.io/jimka/cove:latest
          cache-from: type=gha
      - uses: docker/build-push-action@v7
        with:
          context: .
          target: cove-clang
          push: true
          tags: |
            ghcr.io/jimka/cove:${{ steps.version.outputs.version }}-clang
            ghcr.io/jimka/cove:clang
          cache-from: type=gha
```

---

## Ordered Implementation Steps

1. **`.dockerignore`** (new): the nine lines `*`, `!LICENSE`, `!Makefile`, `!README.md`, `!docs/`, `!lib/`, `!src/`, `!tests/`, and a first comment line saying it is an allowlist of what the Dockerfile copies. Check: `wc -l .dockerignore` gives 9.

2. **`Dockerfile`** (new): as in Internal Structure. Check: `docker build --progress=plain --target test -t cove-ci:test .` ends with the suite's `<n> passed, 0 failed` line and exits 0; `wc -l Dockerfile` is at most 66.

3. **`.github/workflows/ci.yml`** (new): `name: CI`, the triggers, permissions and two jobs of "One workflow, two jobs", as in Internal Structure. Check: actionlint reports nothing (Verification); `wc -l` is at most 65.

4. **`tests/run.sh`**: in `extract_whole_files` ([tests/run.sh:59](tests/run.sh#L59)) add `yaml|dockerfile` to the language pattern, giving `/^(cove|c|sh|console|toml|text|yaml|dockerfile)$/`, and in the message at [tests/run.sh:182](tests/run.sh#L182) list them: `cove, c, sh, console, toml, text, yaml or dockerfile`. Check: `grep -c 'yaml' tests/run.sh` gives 2.

5. **`docs/build.md`**: append a section `## Container images` after "The C header cache" ([docs/build.md:241](docs/build.md#L241)), with the content of Documentation Impact. Check: `make test` passes (fence languages, and the website when `make docs` has run) and `make docs` builds with `--strict`.

6. **`README.md`**: after the paragraph at [README.md:99](README.md#L99), add one paragraph: the container images `ghcr.io/jimka/cove` hold `cove` with everything it needs, for use without installing it and in CI, linked to `docs/build.md#container-images`. Check: `make docs` resolves the anchor.

7. **`CLAUDE.md`**:
    - line 7: the language list becomes `` (`cove`, `c`, `sh`, `console`, `toml`, `text`, `yaml`, `dockerfile`) ``;
    - line 8: the list of files with the license header gains `the Dockerfile` after `the Makefile`;
    - after the `make docs` bullet (line 15), add one bullet: `Dockerfile` builds the container images (`docs/build.md`, Container images): a release build of `cove` on Ubuntu 24.04 with gcc, `--target cove-clang` adding clang, and `--target test` running `tests/run.sh` against the installed compiler as an unprivileged user; `.github/workflows/ci.yml` builds the `test` stage on every push and pull request, and a tag `vX.Y.Z` publishes `ghcr.io/jimka/cove:X.Y.Z`, `latest`, `X.Y.Z-clang` and `clang`.

    Check: `grep -ni 'dockerfile' CLAUDE.md` shows lines 7, 8 and 16.

8. **`NOTES.md`**: in the status paragraph ([NOTES.md:7](NOTES.md#L7)), after "and `make docs` builds the documents into a website", add ", and CI builds and tests the container images on every push and publishes them for a version tag (`.github/workflows/ci.yml`)"; in Working conventions ([NOTES.md:176](NOTES.md#L176)), extend the line to "Branches are merged by the user, never pushed or merged by Claude, and only the user pushes a version tag, which publishes the images."

9. **Verify** as the Verification section says, then report what could not be run here (hosted runners, publishing).

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Create | `Dockerfile` |
| Create | `.dockerignore` |
| Create | `.github/workflows/ci.yml` |
| Modify | `tests/run.sh` |
| Modify | `docs/build.md` |
| Modify | `README.md` |
| Modify | `CLAUDE.md` |
| Modify | `NOTES.md` |

---

## Expected Behaviour

The workflow's triggers and tags are the tables in "One workflow, two jobs". The images:

| Case | Command (image built locally as `cove-ci`) | Result |
|---|---|---|
| default command | `docker run --rm cove-ci cove help` | exits 0 |
| no command | `docker run --rm -it cove-ci` | a bash prompt in `/work` |
| local project, as the user | `docker run --rm -u "$(id -u):$(id -g)" -v "$PWD:/work" cove-ci cove build` in a `cove init` project | `build/debug/hello` exists, owned by the user |
| arbitrary user, read-only, offline | `docker run --rm -u 12345:12345 --read-only --tmpfs /tmp --network none -v "$P:/work" cove-ci sh -c 'cove init hello && cd hello && cove run'` (`$P` writable by 12345) | prints `hello cove` |
| no C compiler but gcc | `docker run --rm cove-ci sh -c 'command -v clang'` | exits 1 |
| clang image with LTO | `cove build --release --cc clang` in a project, in `cove-ci:clang` | builds |
| missing C library | a project with `import c "zlib.h" pkg "zlib";` in `cove-ci` | fails with "cannot get the flags of package 'zlib' from pkg-config; …" |
| derived image | the docs' `FROM` + `apt-get install zlib1g-dev`, built on `cove-ci` | the same project builds |
| older distribution | a release build that calls `strtol`, run in `debian:12` | fails: `GLIBC_2.38' not found` |
| static release | the same with `[profile.release] ldflags = ["-static"]`, run in `debian:12`, `ubuntu:22.04` and `alpine` | runs |
| broken source in CI | a GitLab-style run (`bash -e` script as root) of `cove build --release -Werror` on a project with an error | exits non-zero |
| licence | `docker run --rm cove-ci cat /usr/local/share/doc/cove/LICENSE` | prints `LICENSE` |

All need manual runs; none is part of `make test`.

---

## Verification

This machine's Docker is the snap package, whose daemon cannot read `/tmp` or the scratchpad: build from the worktree, and keep test projects under the worktree's `build/` (which `.dockerignore` keeps out of the context) or elsewhere under `/home`. Push nothing: no image, no tag.

1. **Images:** from the worktree, `docker build -t cove-ci .`, `docker build --target cove-clang -t cove-ci:clang .` and `docker build --progress=plain --target test .`. The last ends with `<n> passed, 0 failed`; on `be88490`, with the Dockerfile above, it gave `341 passed, 0 failed` after about 10 minutes cold, most of it apt downloads.
2. **Expected Behaviour:** run each case of the table. For the older-distribution rows, copy the executable out (`-v`) and run it with `docker run --rm -v "$DIR:/x" debian:12 /x/hello`.
3. **CI simulations,** as the prototype did:
    - GitHub container job: copy a project to a directory owned by uid 1001, then `docker run -d --name gh -v "$P:/__w/p/p" -w /__w/p/p -e HOME=/github/home --entrypoint tail cove-ci -f /dev/null`, `docker exec gh cove build --release -Werror`, `docker rm -f gh`;
    - GitLab docker executor: `docker run --rm -i -v "$P:/builds/p" -w /builds/p cove-ci bash -e < script.sh`, with the example's `script` lines in `script.sh`;
    - each with a project that builds (exit 0) and one with a type error (non-zero).
4. **Workflow and examples:** `docker run --rm -v "$PWD:/repo" -w /repo rhysd/actionlint:1.7.12 .github/workflows/ci.yml` prints nothing. Extract the docs' GitHub example to `build/lint/build.yml` and run actionlint on it the same way. Extract the GitLab example to `build/lint/gitlab-ci.yml` and check it with `check-jsonschema --builtin-schema vendor.gitlab-ci build/lint/gitlab-ci.yml`, installed with `python3 -m venv build/lint/venv && build/lint/venv/bin/pip install check-jsonschema`.
5. **Repo checks:** `make test` passes, including the new section's fences; `make docs` builds with `--strict` (the anchor `#container-images` from the README resolves). `git diff --stat main -- src/` prints nothing. `wc -l` on the three new files meets the budget.
6. **Not run here:** real GitHub and GitLab runners, and publishing. The first push of the branch runs the `test` job for real; the first tag runs `publish` (After Merging).

---

## Documentation Impact

**`docs/build.md`, new section `## Container images`** (at most 75 lines), in this order:

1. What each release publishes, as a table: `ghcr.io/jimka/cove:<version>` and `latest`, holding `cove`, the standard library, gcc 13 as `cc`, libclang 18, pkg-config and git on Ubuntu 24.04; `<version>-clang` and `clang`, the same plus clang 18. `<version>` is the release without its `v`, such as `0.1.0`. In CI, name a version, so a new release does not change the build. x86-64 only. The clang image does not change `cc`: use `cc = "clang"` or `--cc clang`.
2. No entrypoint, working directory `/work`, `bash` without a command. Local use, as an `sh` block:

    ```sh
    docker run --rm -u "$(id -u):$(id -g)" -v "$PWD:/work" ghcr.io/jimka/cove:0.1.0 cove build
    docker run --rm -it -u "$(id -u):$(id -g)" -v "$PWD:/work" ghcr.io/jimka/cove:0.1.0
    ```

    `-v` mounts the project at `/work`; `-u` makes the files `cove` writes yours instead of root's. Such a user has no writable home, so `cove run file.cove` reads the C headers every time instead of caching them (The C header cache); a project keeps its cache in `build/`.
3. GitHub Actions, a `yaml` block for a project's `.github/workflows/build.yml`: `on: [push, pull_request]`, `permissions: contents: read`, one job on `ubuntu-latest` with `container: ghcr.io/jimka/cove:0.1.0`, steps `actions/checkout@v7` and `run: cove build --release -Werror`.
4. GitLab CI, a `yaml` block for `.gitlab-ci.yml`: a job `build` with `image: ghcr.io/jimka/cove:0.1.0`, `script: [cove build --release -Werror]` and `artifacts: paths: [build/release/hello]` for a project named `hello`.
5. One paragraph: add `cove test` before the build once the project has tests (with none it fails, see Testing); both jobs run as root, and an error fails the job.
6. C libraries: the image has only the C standard library's development files. Install a library's in the job (`apt-get update && apt-get install -y zlib1g-dev`), or derive an image, as a `dockerfile` block: `FROM ghcr.io/jimka/cove:0.1.0` and one `RUN apt-get update && apt-get install -y --no-install-recommends zlib1g-dev && rm -rf /var/lib/apt/lists/*`. Without them, `cove` reports the missing header or package (Packages).
7. Running the programs elsewhere: a program built in the image links glibc 2.39 and needs glibc 2.38 or later, because under C23 glibc binds `strtol`, `scanf` and similar functions to their `__isoc23_` versions, new in 2.38; on Debian 12 or Ubuntu 22.04 it fails with `version 'GLIBC_2.38' not found`. Link releases statically, as a `toml` block:

    ```toml
    [profile.release]
    ldflags = ["-static"]
    ```

    A static program needs each library's static archive (`libz.a` is in `zlib1g-dev`), and glibc's functions that load modules at run time, such as `getaddrinfo` and `getpwnam`, still need the target's shared glibc; the linker warns about them.
8. Building the images from a clone, an `sh` block: `docker build -t cove .`, `docker build --target cove-clang -t cove:clang .`, and `docker build --target test .`, which runs `tests/run.sh` against the installed `cove`, as CI does, without the website check.

Keep the section free of Markdown lists, or follow CLAUDE.md's list rules for the website (a blank line before a list, four spaces for blocks inside an item).

**README.md:** one paragraph in Install, step 6.

**CLAUDE.md** and **NOTES.md:** steps 7 and 8.

**Unchanged:** the spec, tour, rationale and from-c (no language change); [ROADMAP.md](ROADMAP.md), which covers only the standard library; `docs/std/`; `mkdocs.yml` (no new page). The README's "there are no releases yet" stays until the user tags the first release.

---

## Potential Challenges

- **CI minutes on a private repository:** each push and each pull request builds the images, and a branch with an open pull request runs twice. The GHA layer cache keeps unchanged stages cheap; if minutes run short, the user can restrict `push` to `main`.
- **The cache misses after any change to `src/`, `lib/` or the `Makefile`:** the `build` stage then compiles everything, with clang-tidy on every file. Expect several minutes on a hosted runner; no mitigation is needed.
- **GHCR package visibility:** a package that `GITHUB_TOKEN` creates is private while the repository is private, so a CI job elsewhere cannot pull it without credentials. The user makes it public (After Merging).
- **Docker's build cache on this machine** may evict records after big builds; rebuild with `--no-cache` if a stage looks stale.
- **A tar context ignores `.dockerignore`:** build from the directory (`docker build .`), never from a piped tar.

---

## After Merging (the user's steps)

1. Push `main`: the first run of `ci.yml` builds and tests the images on a hosted runner. Check it is green.
2. For a release, `git tag v0.1.0 && git push origin v0.1.0`. The `publish` job pushes the four tags; check with `docker pull ghcr.io/jimka/cove:0.1.0`. A failed run leaves the tag; fix forward with a new tag. Then change the README's "there are no releases yet".
3. On the package's page (github.com/users/jimka/packages/container/cove), check it is linked to `covelang`; when the repository goes public, set the package's visibility to public, so pipelines can pull it without logging in.

---

## Critical Files

- [Makefile](Makefile): the release build and `install` with `DESTDIR` that the `build` stage runs; the `llvm-config-18` check.
- [tests/run.sh](tests/run.sh): the suite the `test` stage runs, the files it reads (README.md, docs, tests), and the fence-language check.
- [docs/build.md](docs/build.md): the section's neighbours (Packages, Testing, The C header cache), which it links to.
- [CLAUDE.md](CLAUDE.md): the license-header rule, the fence-language rule and the website's list rules.
- `/home/jika/typescript/sqladmin/.github/workflows/release.yml`: the precedent for publishing.
- The prototype in `/tmp/claude-1000/-home-jika-cpp-covelang/ec031b7c-4ff9-4dd4-97e0-b04054813a57/scratchpad/cove-docker/` (it may have been cleared; this plan holds everything needed).

---

## Non-Goals

- **arm64 images:** untested, and building through QEMU would be slow; add `platforms` later.
- **Publishing from `main`** (an `edge` tag): pipelines pin versions, so only tags publish.
- **Pre-release tags** (`v0.2.0-rc1`): they match no filter and publish nothing.
- **Floating `X.Y` tags,** as sqladmin has: Cove changes between minor releases, and the docs tell users to pin.
- **Cancelling superseded runs** (`concurrency`), Dependabot for the actions, and actionlint in CI.
- **An image of the debug compiler** with sanitizers: CI tests the release compiler that ships.
- **The website check** in the `test` stage: it needs MkDocs from the network, and `make docs` covers it locally.
- **Other distributions or an older glibc:** no older Ubuntu has gcc 13 and libclang 18 together; static linking covers older targets.

---

## Notes

[^prototype]: A prototype of the Dockerfile, `.dockerignore` and two CI examples was built and tested on 2026-11-22 (all images built, the suite passed, gcc and clang release builds with LTO worked, GitHub and GitLab runs were simulated). This plan keeps its stage layout and package lists. It drops the `ubuntu:24.04@sha256:…` digest and `ARG BASE_IMAGE`, since the apt packages are not pinned either and sqladmin uses plain tags; drops `ENV LANG=C.UTF-8`, which nothing needs (the suite passed without it on `be88490`); keeps the examples in the docs instead of `examples/`; and adds `LICENSE` to the image and the allowlist. Re-checked on `be88490` (2026-11-25), after `cove test`, mocks and the license headers landed: the `test` stage passed (`341 passed, 0 failed`); in a `cove init` project built through `-u` and `-v`, the files were the user's; a release build calling `strtol` failed on `debian:12` and `ubuntu:22.04` with `GLIBC_2.38' not found`, and with `[profile.release] ldflags = ["-static"]`, LTO on, it ran on both.

[^precedent]: Searched the repo for `.github/`, `Dockerfile`, `docker` and `ghcr` (none), then the user's other projects for workflows that publish to GHCR: `~/typescript/sqladmin` publishes `ghcr.io/jimka/sqladmin` on `v*.*.*` tags, built from `.github/workflows/release.yml`.

[^no-metadata]: `docker/metadata-action` computes tags from the ref. For the clang image it would need a second call with `suffix=-clang,onlatest=true` to give `clang` instead of a second `latest`. One shell step that strips the `v` and four tags written out are shorter and easier to read.

[^amd64]: The prototype tested only amd64. An arm64 build would run the C++ compile with clang-tidy under QEMU, which takes far longer, and nobody has asked for it.

[^root]: The usual place, found without `-f`. A `docker/` directory would need `-f docker/Dockerfile` in every command and a `Dockerfile.dockerignore` beside it.

[^builtin-headers]: The prototype found that without `libclang-common-18-dev`, `cove build` fails with `'stddef.h' file not found`.

[^no-entrypoint]: GitHub container jobs replace the entrypoint with `tail -f /dev/null` and run steps with `docker exec`; GitLab's docker executor pipes its script into a shell it detects. An `ENTRYPOINT` of `cove` would break both, and `docker run IMAGE cove build` reads as well as `docker run IMAGE build`.

[^no-cc]: Setting `ENV CC=clang` in `cove-clang` would also reach the `test` stage, and NOTES.md's known bugs record that `CC=clang make test` fails two tests through `-Wformat-nonliteral`.

[^filters]: GitHub runs a `push` workflow for a branch only if a `branches` filter matches it or neither `branches` nor `branches-ignore` is given; once `tags` is given alone, branch pushes run nothing. `[0-9]+` in a filter means one or more digits and `.` is literal, so the tag filter takes `v0.1.0` and `v12.3.45` but not `v0.2.0-rc1`.

[^tags]: Without a `latest` tag, `docker pull ghcr.io/jimka/cove` fails. `clang` follows the same idea for the variant, so the two floating tags never collide.

[^examples]: Files such as `examples/github-workflow.yml` would repeat the docs and need a check of their own to stay equal to them. Each example is a few lines, and the docs are where readers look.

[^languages]: The alternative is to label the blocks `text`, which loses highlighting in exactly the blocks readers copy. Pygments, which the website uses, knows both names (`yaml`, and `dockerfile` as an alias of `docker`), as GitHub does.

---

## Implementation Notes

- **The home directory under `-u`** (Documentation Impact, item 2): the plan's sentence "Such a user has no writable home" holds for most uids, whose `HOME` is `/`, but not for uid 1000, which Ubuntu 24.04's image names `ubuntu` with a writable `/home/ubuntu`, the usual uid of a single-user Linux machine. The docs say instead that `cove run file.cove` keeps its header cache in the home directory, which does not outlast the container (with `-u`, often one it cannot write), so it reads the headers every time: true for every uid.
- **`command -v clang` in the gcc image** (Expected Behaviour, "no C compiler but gcc"): `sh` is dash, whose `command -v` exits 127 for a missing command, not 1. Any non-zero status shows that clang is absent.
- **The `docs/build.md` section** came to 65 lines within the 75 budget by folding short paragraphs into their neighbours (the static-linking caveats before the `toml` block, the CI paragraph before the GitHub example) and writing the GitLab example's lists in flow style; the content is item by item that of Documentation Impact.
- **The version label** (audit round 1): every image inherited Ubuntu's `org.opencontainers.image.version=24.04`, so a published `cove:0.1.0` would have stated its version as 24.04. In sqladmin, `docker/metadata-action`'s labels override it; the plan dropped that action for the tags alone. Each of the two publish steps now passes `labels: org.opencontainers.image.version=<version>`, the release the tags name (ci.yml grows from 62 to 64 lines, within 65). Invariant: a published image's version label is the release its tags name. Readers are GHCR's package page and tools that read OCI labels; the `test` job pushes nothing, so the inherited label there is never seen, and a label set at build time overrides the base image's, so no other stage can bring 24.04 back.
- **Verification** on 1facd77's tree (the plan commit changes nothing the build context holds): the `test` stage gave `341 passed, 0 failed`; every Expected Behaviour case gave the planned result; the GitHub container-job and GitLab simulations exited 0 for a project that builds and 1 for one with a Cove error (`int a, b;`; a C warning such as `return "x";` from `main` does not fail `-Werror`, which covers Cove's warnings); actionlint reported nothing on `ci.yml` and on the docs' GitHub example, and check-jsonschema accepted the GitLab example; `make test` gave `342 passed, 0 failed` with the website check, and `make docs` built with `--strict`. Not run here: real GitHub and GitLab runners, and publishing.
- **CI triggers** (user decision after the implementation, replacing the outline's "every push"): `push` runs for `main` and the version tags only, and `pull_request` for every pull request, as the user's typescript-ui workflows do, so a branch with an open pull request no longer builds twice, and pushes to other branches, which no pull request reviews, fill no GHA cache that could evict main's.
