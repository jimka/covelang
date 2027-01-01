# Container images

Each release publishes a container image that holds `cove` with everything it needs, so a project builds without installing Cove, on your machine or in CI:

| Image | Holds |
|---|---|
| `ghcr.io/jimka/cove:<version>`, `latest` | `cove` and the standard library, the MCP server `cove-mcp` and the profile converter `cove-perf2cpuprofile` with Python 3, `protoc`'s plugin `protoc-gen-cove` ([Generating a module](../std/protobuf.md#generating-a-module)) without `protoc` itself, clang 20 and libclang 20 with clang's sanitizer runtimes, llvm-objdump, pkg-config and git, and simdutf 9.5.1's static library for `std::text::simdutf`, on Ubuntu 24.04 |

`<version>` is the release without its `v`, such as `0.1.0`. In CI, name a version, so that a new release does not change your build; `latest` moves with each release. The image is for x86-64 only. It has no entrypoint, its working directory is `/work`, and with no command it starts `bash`. To build the project in the current directory, or to work in a shell there:

```sh
docker run --rm -u "$(id -u):$(id -g)" -v "$PWD:/work" ghcr.io/jimka/cove:0.1.0 cove build
docker run --rm -it -u "$(id -u):$(id -g)" -v "$PWD:/work" ghcr.io/jimka/cove:0.1.0
```

`-v` mounts the project at `/work`, and `-u` makes the files `cove` writes yours instead of root's. `cove run file.cove` keeps its build, and every `cove` its C header cache, in the home directory, which does not outlast the container (with `-u`, often one it cannot write), so it compiles everything every time ([Scripts](commands.md#scripts)). A project's header cache then falls back to `build/<profile>/c/` ([The C header cache](compiling.md#the-c-header-cache)).

In CI, the jobs below run as root, and an error, or a warning under `-Werror`, fails the job; once the project has tests, add `cove test` before the build (with none it fails, see [Testing](testing.md#testing)). In GitHub Actions, a job runs its steps in the image, in `.github/workflows/build.yml`:

```yaml
on: [push, pull_request]
permissions:
  contents: read
jobs:
  build:
    runs-on: ubuntu-latest
    container: ghcr.io/jimka/cove:0.1.0
    steps:
      - uses: actions/checkout@v7
      - run: cove build --release -Werror
```

In GitLab CI, in `.gitlab-ci.yml`, here for a project named `hello`:

```yaml
build:
  image: ghcr.io/jimka/cove:0.1.0
  script: [cove build --release -Werror]
  artifacts:
    paths: [build/release/hello]
```

The image holds only the C standard library's development files and simdutf's. A project that imports another C library needs that library's: install them in the job, before the build (`apt-get update && apt-get install -y zlib1g-dev`), or derive an image of your own; without them, `cove` reports the missing header, or the package that pkg-config cannot find ([Packages](projects.md#packages)):

```dockerfile
FROM ghcr.io/jimka/cove:0.1.0
RUN apt-get update && apt-get install -y --no-install-recommends zlib1g-dev && rm -rf /var/lib/apt/lists/*
```

A program built in the image links glibc 2.39 and needs glibc 2.38 or later wherever it runs, because under C23 glibc binds `strtol`, `scanf` and similar functions to their `__isoc23_` versions, new in 2.38. On Debian 12 or Ubuntu 22.04 it fails with ``version `GLIBC_2.38' not found``. To run a release on older systems, link it statically. A static program needs each library's static archive (`libz.a` is in `zlib1g-dev`), and glibc's functions that load modules at run time, such as `getaddrinfo` and `getpwnam`, still need the shared glibc of the system it runs on; the linker warns about them.

```toml
[profile.release]
ldflags = ["-static"]
```

To build the image from a clone of the repository, the last command checking that the installed `cove-mcp`, `cove-perf2cpuprofile` and `protoc-gen-cove` start and that a program built with `-fsanitize=address,undefined` links and runs, then running the test suite against the installed `cove` as an unprivileged user, as CI does, without the website check:

```sh
docker build -t cove .              # cove with clang 20
docker build --target test .        # runs tests/run.sh against the installed cove
```

The test stage runs every configuration of std's tests, those `make test` leaves out included. It runs std's tests for the architectures other than the host's ([Instruction sets](compiling.md#instruction-sets)),
AArch64 and RISC-V 64 on an x86-64 host and RISC-V 64 on an Arm one, only where the host registers QEMU with
`binfmt_misc`'s fix-binary flag, as `docker/setup-qemu-action` does in CI; elsewhere it prints a `SKIP` line for each of their runs.
