#!/usr/bin/env python3
# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""
Measures std against C, C++, Rust and Zig doing the same work and prints the results as Markdown
(docs/performance.md): `run.py --check <clang++>`, then `run.py <cove> <clang++> <clang 22 cove>`, which
`make bench-compare` runs. The first checks the dependencies before the clang 22 cove is built and exits. The second
checks them again, builds the C++, Rust and Zig contenders, runs the same-answer tests, then the benchmarks, of each
variant of each flag set in the release build that is measured, and prints a header and one table per flag set on
standard output; build steps and cove's output go to standard error. It needs no network and only Python's standard
library.
"""

import concurrent.futures
import datetime
import hashlib
import os
import pathlib
import platform
import re
import shutil
import subprocess
import sys
import textwrap
from typing import NamedTuple, NoReturn

HERE: pathlib.Path = pathlib.Path(__file__).resolve().parent
RAPIDHASH: pathlib.Path = HERE / "source/third_party/rapidhash.h"
# The vendored reference: the file of this commit of github.com/Nicoshev/rapidhash, as downloaded on 2026-12-05.
RAPIDHASH_SHA256: str = "de0a6acd5e7901470f348c6de4634be076f39c4dc190e02e724eaff52040baac"
RAPIDHASH_COMMIT: str = "1ae7842f59f25929a338e5a76e3fa350673e48e1"
CXX_FLAGS: list[str] = ["-std=c++20", "-O2", "-Wall", "-Wextra", "-Werror"]  # -O2, as Cove's release profile
LLVM20_TOOLCHAIN: str = "1.89"  # the last Rust release on LLVM 20 (20.1.7), for the Rust LLVM 20 columns
ZIG_NAME: str = os.environ.get("ZIG", "zig")  # make bench-compare passes its ZIG
# A path is made absolute here, at the repository root where make runs this script, since zig runs in bench/compare.
ZIG: str = os.path.abspath(ZIG_NAME) if os.sep in ZIG_NAME else ZIG_NAME
ZIG_VERSION: str = "0.17.1"  # zig/compare.zig is written against this release's standard library
ZIG_FLAGS: list[str] = ["-OReleaseFast", "-fPIC", "-lc"]  # LLVM -O3, no safety checks; a PIE links it; c_allocator
# The /proc/cpuinfo flags that -march=x86-64-v3 -mpclmul lets the compiler use, as tests/run.sh lists them.
V3_CPU_FLAGS: list[str] = (
    "cx16 lahf_lm popcnt pni sse4_1 sse4_2 ssse3 avx avx2 bmi1 bmi2 f16c fma abm movbe xsave pclmulqdq".split()
)
# A line std::bench prints for a variant with a time: its name, median and spread, then, for the second of a
# comparison, its median as a multiple of the first's and the first's name.
FIGURE: re.Pattern[str] = re.compile(r"^(.+?)\s+(\d+\.\d+) ns/op  ±(\d+\.\d+)%(?:  ([0-9.e+-]+)x (.+))?$")
SUMMARY: re.Pattern[str] = re.compile(r"^\d+ passed, \d+ failed, \d+ skipped$")  # cove test's last line
RUNS: list[str] = ["O2", "O3", "clang22", "rust20"]  # the variants measured per flag set; -O2 gives the rows
# glm's SIMD configuration: math_glm.cpp compiled again, glm's namespace renamed so the two link into one program.
GLM_SIMD_FLAGS: list[str] = ["-DGLM_FORCE_INTRINSICS", "-DGLM_FORCE_DEFAULT_ALIGNED_GENTYPES", "-Dglm=glm_simd",
                             "-DGLM_LOOP_PREFIX=cxx_math_glm_simd_"]
# Where make bench-deps puts yyjson and the JSON documents, each named by its pinned commit; json_test.cove reads
# JSON_DIR from the environment too.
YYJSON_DIR: pathlib.Path = pathlib.Path(os.environ.get("YYJSON_DIR", ""))
JSON_DIR: pathlib.Path = pathlib.Path(os.environ.get("JSON_DIR", ""))
# The same for zsv and the CSV files, which csv_test.cove reads by CSV_DIR.
ZSV_DIR: pathlib.Path = pathlib.Path(os.environ.get("ZSV_DIR", ""))
CSV_DIR: pathlib.Path = pathlib.Path(os.environ.get("CSV_DIR", ""))
ZSV_FLAGS: list[str] = ["-O3", "-DNDEBUG", '-DZSV_VERSION="x"']  # -O3 as its own release build; it needs some version
# The same for tomlc17, whose directory's name ends in its commit, and for toml_test.cove's documents.
TOMLC17_DIR: pathlib.Path = pathlib.Path(os.environ.get("TOMLC17_DIR", ""))
TOML_DIR: pathlib.Path = pathlib.Path(os.environ.get("TOML_DIR", ""))
# The same for pugixml and xml_test.cove's documents.
PUGIXML_DIR: pathlib.Path = pathlib.Path(os.environ.get("PUGIXML_DIR", ""))
XML_DIR: pathlib.Path = pathlib.Path(os.environ.get("XML_DIR", ""))
# The same for inih, whose directory's name ends in its commit, and for ini_test.cove's files.
INIH_DIR: pathlib.Path = pathlib.Path(os.environ.get("INIH_DIR", ""))
INI_DIR: pathlib.Path = pathlib.Path(os.environ.get("INI_DIR", ""))
# std::ini's default dialect, and lines of any usual length, in memory that inih takes from malloc; 100000: longer than
# any line of the texts.
INIH_FLAGS: list[str] = ["-O2", "-DNDEBUG", "-DINI_ALLOW_MULTILINE=0", "-DINI_ALLOW_INLINE_COMMENTS=0",
                         "-DINI_USE_STACK=0", "-DINI_ALLOW_REALLOC=1", "-DINI_MAX_LINE=100000"]
# The same for protozero and protobuf_test.cove's map tile.
PROTOZERO_DIR: pathlib.Path = pathlib.Path(os.environ.get("PROTOZERO_DIR", ""))
PROTOBUF_DIR: pathlib.Path = pathlib.Path(os.environ.get("PROTOBUF_DIR", ""))
# The same for upb, whose directory's name ends in protobuf's version. -O3 and its fast decoder, whose tail calls it
# leaves out unless asked. Its JSON and text formats and its tests are not compiled.
UPB_DIR: pathlib.Path = pathlib.Path(os.environ.get("UPB_DIR", ""))
UPB_FLAGS: list[str] = ["-O3", "-DNDEBUG", "-DUPB_ENABLE_FASTTABLE"]
UPB_LEFT_OUT: set[str] = {"conformance", "json", "stage0", "text"}  # stage0: for a build without cmake/'s tables
DIRECTXMATH_TAG: str = "oct2024"  # the release of the headers in cxx/third_party/DirectXMath
GLM_VERSION: re.Pattern[str] = re.compile(r"#define GLM_VERSION_(MAJOR|MINOR|PATCH|REVISION) (\d+)")


class FlagSet(NamedTuple):
    """
    Target flags for every language: a name, Cove's and C++'s flags, Rust's RUSTFLAGS and Zig's -mcpu.
    """

    name: str
    cflags: list[str]
    rustflags: str
    zigcpu: str


class Pair(NamedTuple):
    """
    One comparison as std::bench printed it: the two names, each figure as `median ±spread%`, and the multiple.
    """

    work: str
    contender: str
    std: str
    other: str
    ratio: str


def stop(message: str) -> NoReturn:
    """
    Prints `bench-compare: <message>` on standard error and exits with status 1.
    """
    print(f"bench-compare: {message}", file=sys.stderr)
    sys.exit(1)


def succeeds(command: list[str]) -> bool:
    """
    Whether command runs and exits with status 0, its output discarded.
    """
    try:
        return subprocess.run(command, capture_output=True).returncode == 0
    except OSError:
        return False


def output_of(command: list[str]) -> str:
    """
    The standard output of command, run in this directory, which must succeed.
    """
    return subprocess.run(command, cwd=HERE, capture_output=True, text=True, check=True).stdout


def check_dependencies(cxx: str) -> None:
    """
    Stops at the first dependency missing, with what is missing and the fix, before anything is built.
    """
    checks = [
        ([cxx, "--version"], f"{cxx} not found; install clang 20 (clang-20)"),
        (["cargo", "--version"], "cargo not found; install Rust with rustup"),
        (["cargo", f"+{LLVM20_TOOLCHAIN}", "--version"],
         f"Rust toolchain {LLVM20_TOOLCHAIN} not found; rustup toolchain install {LLVM20_TOOLCHAIN}"),
        ([ZIG, "version"], f"{ZIG} not found; install Zig {ZIG_VERSION} and pass ZIG=<its zig> to make"),
        (["pkg-config", "--version"], "pkg-config not found; install pkg-config"),
        (["pkg-config", "--exists", "zlib", "libdeflate"],
         "zlib or libdeflate not found by pkg-config; install zlib1g-dev and libdeflate-dev"),
        (["pkg-config", "--exists", "expat"], "expat not found by pkg-config; install libexpat1-dev"),
        (["pkg-config", "--exists", "absl_flat_hash_map", "absl_btree"],
         "Abseil not found by pkg-config (absl_flat_hash_map, absl_btree); install libabsl-dev"),
        (["pkg-config", "--exists", "fmt", "absl_strings"],
         "{fmt} or absl_strings not found by pkg-config; install libfmt-dev and libabsl-dev"),
        (["pkg-config", "--atleast-version=9.5", "simdutf"], "simdutf 9.5 or later not found by pkg-config; run "
         "make simdutf (SIMDUTF_REPO=<local clone> builds it without the network)"),
        (["pkg-config", "--exists", "cglm"], "cglm not found by pkg-config; run make bench-deps"),
    ]

    for command, failure in checks:
        if not succeeds(command):
            stop(failure)

    if not glm_version(cxx):
        stop("glm not found; run make bench-deps")

    for name, directory in (("yyjson", YYJSON_DIR), ("the JSON documents", JSON_DIR), ("zsv", ZSV_DIR),
                            ("the CSV files", CSV_DIR), ("tomlc17", TOMLC17_DIR),
                            ("the TOML documents", TOML_DIR), ("pugixml", PUGIXML_DIR),
                            ("the XML documents", XML_DIR), ("inih", INIH_DIR), ("the INI files", INI_DIR),
                            ("protozero", PROTOZERO_DIR), ("the map tile", PROTOBUF_DIR), ("upb", UPB_DIR)):
        if not (directory / "fetched").is_file():  # the stamp make bench-deps leaves once it has checked them
            stop(f"{name} not found in '{directory}'; run make bench-deps")

    found = output_of([ZIG, "version"]).strip()

    if found != ZIG_VERSION:
        stop(f"Zig {ZIG_VERSION} needed, {ZIG} is {found}; pass ZIG=<the zig of Zig {ZIG_VERSION}> to make")

    if hashlib.sha256(RAPIDHASH.read_bytes()).hexdigest() != RAPIDHASH_SHA256:
        stop(f"source/third_party/rapidhash.h is not the file of rapidhash commit {RAPIDHASH_COMMIT[:8]}; download it "
             "again (docs/performance.md, Running it)")


def glm_version(cxx: str) -> str:
    """
    The version of the glm headers cxx finds, as major.minor.patch, with the revision after a fourth dot when it is not
    0; "" when cxx cannot preprocess <glm/glm.hpp>.
    """
    result = subprocess.run([cxx, "-std=c++20", "-x", "c++", "-E", "-dM", "-"], input="#include <glm/glm.hpp>\n",
                            capture_output=True, text=True)
    parts = dict(GLM_VERSION.findall(result.stdout)) if result.returncode == 0 else {}

    if len(parts) != 4:  # GLM_VERSION's four names
        return ""

    revision = f".{parts['REVISION']}" if parts["REVISION"] != "0" else ""

    return f"{parts['MAJOR']}.{parts['MINOR']}.{parts['PATCH']}{revision}"


def flag_sets() -> tuple[list[FlagSet], str]:
    """
    The flag sets this machine runs: the default, and x86-64-v3 where the processor has every flag it needs.

    Returns:
        The sets, and the header's line on x86-64-v3: its flags, or why it was not run.
    """
    default = FlagSet("default", [], "", "baseline")

    if platform.machine() != "x86_64":
        return [default], f"x86-64-v3: not run on {platform.machine()}."

    flags = next(line for line in pathlib.Path("/proc/cpuinfo").read_text().splitlines() if line.startswith("flags"))
    missing = [flag for flag in V3_CPU_FLAGS if flag not in flags.split()]

    if missing:
        return [default], f"x86-64-v3: not run, this processor lacks {' '.join(missing)}."

    v3 = FlagSet("x86-64-v3", ["-march=x86-64-v3", "-mpclmul"], "-C target-cpu=x86-64-v3 -C target-feature=+pclmulqdq",
                 "x86_64_v3+pclmul")

    return [default, v3], (f"x86-64-v3: {' '.join(v3.cflags)} (Cove, C++), {v3.rustflags} (Rust), -mcpu={v3.zigcpu} "
                           "(Zig).")


def run(command: list[str], cwd: pathlib.Path = HERE, env: dict[str, str] | None = None) -> None:
    """
    Runs a build step, its output on standard error; a failure stops the script after the step's own message.
    """
    print(f"bench-compare: {' '.join(command)}", file=sys.stderr)

    if subprocess.run(command, cwd=cwd, env=env, stdout=sys.stderr).returncode != 0:
        stop(f"{command[0]} failed")


def build_foreign(flag_set: FlagSet, cxx: str, toolchain: str = "") -> None:
    """
    Builds the C++, Rust and Zig archives with the set's flags into build/foreign, where every cove run links them
    from.

    Args:
        flag_set: the target flags.
        cxx: the C++ compiler.
        toolchain: the rustup toolchain of the Rust archive, or "" for cargo's default.
    """
    foreign = HERE / "build/foreign"
    foreign.mkdir(parents=True, exist_ok=True)
    packages = output_of(["pkg-config", "--cflags", "absl_flat_hash_map", "absl_btree", "absl_strings", "fmt"]).split()
    math = [*CXX_FLAGS, *flag_set.cflags, "-DNDEBUG"]  # no asserts in the math libraries, as in Cove's release build
    objects = [str(foreign / name) for name in ("compare_cxx.o", "math_glm.o", "math_glm_simd.o", "math_dxm.o",
                                                "json.o", "yyjson.o", "csv.o", "zsv.o", "toml.o", "tomlc17.o",
                                                "xml.o", "pugixml.o", "ini.o", "inih.o",
                                                "protobuf.o")]
    run([cxx, *CXX_FLAGS, *packages, *flag_set.cflags, "-c", "cxx/compare.cpp", "-o", objects[0]])
    run([cxx, *math, "-c", "cxx/math_glm.cpp", "-o", objects[1]])
    run([cxx, *math, *GLM_SIMD_FLAGS, "-c", "cxx/math_glm.cpp", "-o", objects[2]])
    run([cxx, *math, "-Icxx/third_party/DirectXMath", "-c", "cxx/math_dxm.cpp", "-o", objects[3]])
    include = f"-I{YYJSON_DIR / 'src'}"
    run([cxx, *CXX_FLAGS, include, *flag_set.cflags, "-c", "cxx/json.cpp", "-o", objects[4]])
    clang = str(pathlib.Path(cxx).with_name("clang"))  # yyjson, zsv, tomlc17 and inih are C
    run([clang, "-std=c11", "-O2", "-DNDEBUG", include, *flag_set.cflags, "-c", str(YYJSON_DIR / "src/yyjson.c"),
         "-o", objects[5]])
    include = f"-I{ZSV_DIR / 'include'}"
    run([cxx, *CXX_FLAGS, include, *flag_set.cflags, "-c", "cxx/csv.cpp", "-o", objects[6]])
    run([clang, *ZSV_FLAGS, include, *flag_set.cflags, "-c", str(ZSV_DIR / "src/zsv.c"), "-o", objects[7]])
    include = f"-I{TOMLC17_DIR / 'src'}"
    run([cxx, *CXX_FLAGS, include, *flag_set.cflags, "-c", "cxx/toml.cpp", "-o", objects[8]])
    run([clang, "-std=c17", "-O2", "-DNDEBUG", include, *flag_set.cflags, "-c", str(TOMLC17_DIR / "src/tomlc17.c"),
         "-o", objects[9]])
    include = f"-I{PUGIXML_DIR / 'src'}"
    run([cxx, *CXX_FLAGS, include, *flag_set.cflags, "-c", "cxx/xml.cpp", "-o", objects[10]])
    run([cxx, "-std=c++20", "-O2", "-DNDEBUG", include, *flag_set.cflags, "-c", str(PUGIXML_DIR / "src/pugixml.cpp"),
         "-o", objects[11]])
    include = f"-I{INIH_DIR}"
    run([cxx, *CXX_FLAGS, include, *flag_set.cflags, "-c", "cxx/ini.cpp", "-o", objects[12]])
    run([clang, "-std=c17", *INIH_FLAGS, *flag_set.cflags, "-c", str(INIH_DIR / "ini.c"), "-o", objects[13]])
    run([cxx, *CXX_FLAGS, f"-I{PROTOZERO_DIR / 'include'}", *flag_set.cflags, "-c", "cxx/protobuf.cpp", "-o",
         objects[14]])
    objects += build_upb(clang, flag_set, foreign)
    (foreign / "libcompare_cxx.a").unlink(missing_ok=True)
    run(["ar", "rcs", str(foreign / "libcompare_cxx.a"), *objects])
    target = HERE / "build" / (f"rust-{flag_set.name}" + ("-llvm20" if toolchain else ""))
    env = {**os.environ, "CARGO_TARGET_DIR": str(target), "RUSTFLAGS": flag_set.rustflags}
    cargo = ["cargo", f"+{toolchain}"] if toolchain else ["cargo"]
    run([*cargo, "build", "--offline", "--locked", "--release"], cwd=HERE / "rust", env=env)
    shutil.copyfile(target / "release/libcompare_rust.a", foreign / "libcompare_rust.a")
    run([ZIG, "build-lib", *ZIG_FLAGS, f"-mcpu={flag_set.zigcpu}", "--cache-dir", str(HERE / "build/zig-cache"),
         "zig/compare.zig", f"-femit-bin={foreign / 'libcompare_zig.a'}"])


def build_upb(clang: str, flag_set: FlagSet, foreign: pathlib.Path) -> list[str]:
    """
    Compiles upb and its loops (cxx/upb.c), several files at a time.

    Args:
        clang: the C compiler.
        flag_set: the target flags.
        foreign: where the objects go.

    Returns:
        The objects' paths.
    """
    sources = [path for path in sorted((UPB_DIR / "upb").rglob("*.c")) if not UPB_LEFT_OUT & set(path.parts)]
    sources += [UPB_DIR / "third_party/utf8_range/utf8_range.c", HERE / "cxx/upb.c"]
    include = [f"-I{UPB_DIR / name}" for name in ("", "upb/reflection/cmake", "third_party/utf8_range")]
    objects = [str(foreign / ("upb_" + "_".join(path.parts[-3:]) + ".o")) for path in sources]  # [-3:] tells all apart

    def compile_one(source: pathlib.Path, target: str) -> None:
        run([clang, "-std=c17", *UPB_FLAGS, *include, *flag_set.cflags, "-c", str(source), "-o", target])

    with concurrent.futures.ThreadPoolExecutor(os.cpu_count()) as pool:
        list(pool.map(compile_one, sources, objects))  # list, so that a failure stops here

    return objects


def o3_project() -> pathlib.Path:
    """
    A copy of the project whose release profile compiles and links at -O3, with LTO still on: the link needs the
    level too, as the link-time optimization runs at the level the link command gives, LLVM's default 2 without one.

    Returns:
        The copy's directory, build/o3, its sources fresh from source/.
    """
    copy = HERE / "build/o3"
    shutil.rmtree(copy / "source", ignore_errors=True)
    shutil.copytree(HERE / "source", copy / "source")
    (copy / "cove.project").write_text(
        f'[project]\nname = "compare"\n\n[build]\nldflags = ["-L{HERE / "build/foreign"}"]\n\n'
        '[profile.release]\ncflags = ["-O3"]\nldflags = ["-O3"]\n'
    )

    return copy


def run_cove(cove: str, args: list[str], project: pathlib.Path = HERE, env: dict[str, str] | None = None) -> str:
    """
    Runs cove in project, its output echoed on standard error; a failure exits with cove's status. The test executables
    are removed first, so the run links the archives again: cove does not track a library's contents.

    Returns:
        What cove printed on standard output.
    """
    for build in ("debug-test", "release-test"):
        (project / "build" / build / "compare").unlink(missing_ok=True)

    print(f"bench-compare: {cove} {' '.join(args)} in {project}", file=sys.stderr)
    lines = []

    with subprocess.Popen([cove, *args], cwd=project, env=env, stdout=subprocess.PIPE, text=True) as process:
        for line in process.stdout or []:
            sys.stderr.write(line)
            lines.append(line)

    if process.returncode != 0:
        sys.exit(process.returncode)

    return "".join(lines)


def measure(cove: str, flags: list[str], project: pathlib.Path = HERE, env: dict[str, str] | None = None) -> list[Pair]:
    """
    One variant's same-answer tests, then its benchmarks with the same `--cflag`s, both in the release build measured.

    Args:
        cove: the cove that builds the variant, the clang 22 one for its columns.
        flags: the flag set's target flags, each after a `--cflag`.
        project: the project to test, bench/compare or its -O3 copy (o3_project).
        env: cove's environment, or None for this process's.

    Returns:
        The benchmark run's comparisons, in order (parse_pairs).
    """
    run_cove(cove, ["test", "--release", *flags], project, env)

    return parse_pairs(run_cove(cove, ["test", "--bench", *flags], project, env))


def parse_pairs(output: str) -> list[Pair]:
    """
    The comparisons of a `cove test --bench` run, in order; stops at a line it cannot read, such as `no time`.

    Args:
        output: what cove printed: each benchmark's `ok` line, then two std::bench lines per comparison.
    """
    pairs: list[Pair] = []
    first: tuple[str, str] | None = None

    for line in output.splitlines():
        if line.startswith("ok   ") or SUMMARY.match(line):
            continue

        match = FIGURE.match(line)

        if not match or (match[4] is None) != (first is None) or (first and match[5] != first[0]):
            stop(f"cannot read std::bench's line: {line}")

        figure = f"{match[2]} ±{match[3]}%"

        if first is None:
            first = (match[1], figure)
        else:
            pairs.append(Pair(first[0], match[1], first[1], figure, match[4]))
            first = None

    if first is not None:
        stop(f"cannot read std::bench's output: no second line after {first[0]}")

    return pairs


def compiler_line(compiler: str | pathlib.Path) -> str:
    """
    The first line of a compiler's --version.
    """
    return output_of([str(compiler), "--version"]).splitlines()[0]


def rustc_line(toolchain: str = "") -> str:
    """
    `rustc <release> (LLVM <version>)` of the toolchain, or of the default one for "".
    """
    info = output_of(["rustc", *([f"+{toolchain}"] if toolchain else []), "-vV"])
    fields = dict(line.split(": ", 1) for line in info.splitlines() if ": " in line)

    return f"rustc {fields['release']} (LLVM {fields['LLVM version']})"


def describe_setup(cxx: str, v3_line: str) -> str:
    """
    The header: when, at which commit and where the figures were measured, the tools, libraries and flags, and how
    to read a figure.

    Args:
        cxx: the C++ compiler, beside the clang that cove compiles with.
        v3_line: flag_sets()'s line on x86-64-v3.
    """
    commit = output_of(["git", "rev-parse", "--short", "HEAD"]).strip()
    tracked = output_of(["git", "status", "--porcelain", "--untracked-files=no"])  # a change to any tracked file
    untracked = output_of(["git", "status", "--porcelain", ":/bench/compare", ":/lib", ":/src"])  # where builds glob
    commit += " (with uncommitted changes)" if (tracked + untracked).strip() else ""
    cpu = next(line for line in pathlib.Path("/proc/cpuinfo").read_text().splitlines() if line.startswith("model name"))
    selected = re.search(r"Selected GCC installation: (.+)", subprocess.run([cxx, "-v"], capture_output=True,
                                                                            text=True).stderr)
    libstdcxx = pathlib.Path(selected[1]).name if selected else "of no GCC installation clang++ names"
    clang22 = pathlib.Path(output_of([os.environ.get("LLVM22_CONFIG", "llvm-config-22"), "--bindir"]).strip()) / "clang"
    versions = output_of(["pkg-config", "--modversion", "zlib", "libdeflate", "simdutf", "absl_flat_hash_map",
                          "fmt", "cglm", "expat"]).split()
    zig_llvm = re.search(r"clang version (\d+\.\d+\.\d+)", output_of([ZIG, "cc", "--version"]).splitlines()[0])

    if not zig_llvm:
        stop("cannot read zig's LLVM version from zig cc --version")

    # The crates the build compiles, which cargo tree resolves; Cargo.lock also lists optional ones it never builds.
    tree = output_of(["cargo", "tree", "--offline", "--locked", "-e", "normal", "--prefix", "none",
                      "--manifest-path", str(HERE / "rust/Cargo.toml")])
    crates = sorted(set(re.findall(r"^(\S+) v(\S+)$", tree, re.M)))
    header = (YYJSON_DIR / "src/yyjson.h").read_text()
    yyjson = re.search(r'#define YYJSON_VERSION_STRING "(.+)"', header)
    pugixml = re.search(r"define PUGIXML_VERSION (\d+)", (PUGIXML_DIR / "src/pugixml.hpp").read_text())
    pugixml_version = f"{int(pugixml[1]) // 1000}.{int(pugixml[1]) % 1000 // 10}" if pugixml else "of no known version"
    protozero = re.search(r'define PROTOZERO_VERSION_STRING "(.+)"',
                          (PROTOZERO_DIR / "include/protozero/version.hpp").read_text())
    bullets = [
        f"Measured {datetime.date.today()} at commit {commit} on {cpu.split(': ', 1)[1]}, Linux "
        f"{platform.release()}.",
        f"Cove: release profile (-O2, LTO, no asserts), and again compiled and linked at -O3 (the std -O3 columns), "
        f"{compiler_line(pathlib.Path(cxx).with_name('clang'))}; and compiled by {compiler_line(clang22)} (the std "
        f"clang 22 columns). C++: {compiler_line(cxx)}, {' '.join(CXX_FLAGS[:2])}, libstdc++ {libstdcxx}. Rust: "
        f"{rustc_line()}, and {rustc_line(LLVM20_TOOLCHAIN)} for the Rust LLVM 20 columns; opt-level 3, fat LTO, "
        f"one codegen unit. Zig: zig {ZIG_VERSION} (LLVM {zig_llvm[1]}), ReleaseFast (LLVM's -O3 pipeline, no safety "
        "checks), its standard library compiled from source with the loops, std.heap.c_allocator.",
        f"Libraries: {os.confstr('CS_GNU_LIBC_VERSION')}, zlib {versions[0]}, libdeflate {versions[1]}, simdutf "
        f"{versions[2]}, Abseil {versions[3]}, {{fmt}} {versions[4]} (header-only), rapidhash.h at "
        f"{RAPIDHASH_COMMIT[:8]}, yyjson {yyjson[1] if yyjson else 'of no known version'}, pugixml {pugixml_version}, "
        f"tomlc17 at {TOMLC17_DIR.name.removeprefix('tomlc17-')[:8]} and inih at "
        f"{INIH_DIR.name.removeprefix('inih-')[:8]} (all four compiled by clang at -O2 with the run's flags), "
        f"expat {versions[6]} (Ubuntu's library), protozero "
        f"{protozero[1] if protozero else 'of no known version'} (headers), upb of protobuf "
        f"{UPB_DIR.name.removeprefix('upb-')} (compiled by clang at -O3 with the run's flags), zsv at "
        f"{ZSV_DIR.name.removeprefix('zsv-')[:8]} (compiled by clang at -O3 with the run's flags); crates "
        + ", ".join(f"{name} {version}" for name, version in crates if name not in ("compare_rust", "cfg-if"))
        + ".",
        f"Math: cglm {versions[5]} (C headers compiled with Cove's flags), glm {glm_version(cxx)} in its default "
        "configuration and, as glm SIMD, with GLM_FORCE_INTRINSICS and GLM_FORCE_DEFAULT_ALIGNED_GENTYPES, "
        f"DirectXMath {DIRECTXMATH_TAG} (vendored headers), glam (Rust, its version among the crates).",
        f"default: no target flags, -mcpu=baseline for Zig. {v3_line}",
        "Each figure: ns per operation, std::bench's median of 21 samples ± half the interquartile range. std is "
        "measured anew in each pair, its samples interleaved with the contender's. Ratio: the contender's time ÷ "
        "std's; above 1, std is faster.",
    ]

    wrap = textwrap.TextWrapper(width=120, subsequent_indent="  ", break_on_hyphens=False)  # the docs' line length

    return "\n".join(wrap.fill(f"- {bullet}") for bullet in bullets)


def format_table(name: str, runs: dict[str, list[Pair]]) -> str:
    """
    One flag set's table: a row per pair of the -O2 run, beside the same pair of the -O3 and clang 22 runs and, for a
    Rust contender, of the Rust LLVM 20 run; stops when a run's pairs are not the -O2 run's.

    Args:
        name: the flag set's name, the line above the table.
        runs: each variant's pairs, by the names of RUNS.
    """
    for run_name in RUNS[1:]:
        if [pair[:2] for pair in runs[run_name]] != [pair[:2] for pair in runs["O2"]]:
            stop(f"the {run_name} run of {name} gave other comparisons than its -O2 run")

    lines = [
        name,
        "",
        "| Work | Contender | std | std -O3 | std clang 22 | Contender | Rust LLVM 20 | Ratio | Ratio -O3 "
        "| Ratio clang 22 | Ratio Rust LLVM 20 |",
        "| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |",
    ]

    for o2, o3, clang22, rust20 in zip(*(runs[run_name] for run_name in RUNS)):
        rust = o2.contender.endswith("(Rust)")
        cells = [o2.work, o2.contender, o2.std, o3.std, clang22.std, o2.other, rust20.other if rust else "–",
                 o2.ratio, o3.ratio, clang22.ratio, rust20.ratio if rust else "–"]
        lines.append("| " + " | ".join(cells) + " |")

    return "\n".join(lines)


def main() -> None:
    """
    With --check, checks the dependencies alone; otherwise checks, builds, tests, measures every flag set and
    variant, then prints the header and the tables.
    """
    if len(sys.argv) == 3 and sys.argv[1] == "--check":
        check_dependencies(sys.argv[2])

        return

    if len(sys.argv) != 4:
        stop("usage: run.py --check <clang++>, then run.py <cove> <clang++> <clang 22 cove>")

    cove, cxx, cove22 = sys.argv[1:]
    check_dependencies(cxx)

    if not succeeds([cove22, "help"]):
        stop(f"the clang 22 cove {cove22} not found; run make bench-compare, which builds it")

    sets, v3_line = flag_sets()
    header = describe_setup(cxx, v3_line)  # before the build and the runs, so it names the tree they used
    clang22_env = {**os.environ, "COVE_HOME": str(HERE.parent.parent / "lib")}  # its own build has no lib/cove link
    tables = []

    for flag_set in sets:
        flags = [arg for flag in flag_set.cflags for arg in ("--cflag", flag)]
        build_foreign(flag_set, cxx)
        runs = {"O2": measure(cove, flags), "O3": measure(cove, flags, o3_project())}
        runs["clang22"] = measure(cove22, flags, env=clang22_env)
        build_foreign(flag_set, cxx, LLVM20_TOOLCHAIN)
        runs["rust20"] = measure(cove, flags)
        tables.append(format_table(flag_set.name, runs))

    print(header)

    for table in tables:
        print()
        print(table)


if __name__ == "__main__":
    main()
