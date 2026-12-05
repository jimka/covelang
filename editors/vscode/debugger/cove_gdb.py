# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""
gdb support for Cove programs: Cove names in backtraces, and the values of std's Str, String, List, SmallList and Error.

Load it with `source cove_gdb.py`; the VS Code extension adds that command to every cppdbg launch. Every build writes
a names file beside the executable (`<executable>.cove-names`), which lists each function and copy it prints under its
own C name. A frame goes by the names file beside the object that holds its code, a shared library's or the
executable's, and the containers' printers by the executable's; a name the file does not list, and every name of an
object without one, keeps its C name. The printers read the fields of lib/std/string.cove, list.cove and error.cove, so
a change to those layouts changes this file too. It needs Python 3.9 or later: no annotation is evaluated at load.
"""

from __future__ import annotations

import functools
import os
import re
from collections.abc import Iterator

import gdb
import gdb.printing
import gdb.types
from gdb.FrameDecorator import FrameDecorator

# A C name followed by a compiler clone's suffix, such as `.constprop.0` or `.cold`; group 1 is the name. No C
# identifier holds a `.`, so the suffix is taken off before the lookup, as the profile converter does.
CLONE: re.Pattern[str] = re.compile(r"^([A-Za-z_]\w*)\.")
# The Cove names of the instances whose values ElementsPrinter shows.
ELEMENTS: tuple[str, ...] = ("std::list::List<", "std::list::SmallList<")
# How many bytes of a string a value shows: enough to recognize it, little enough to read even from a broken value.
SUMMARY_BYTES: int = 200
# How many elements of a container a value lists: a panel stays fast on a large or corrupted length.
CHILDREN_MAX: int = 1000
# The domains std reserves for an Error, by number (lib/std/error.cove).
DOMAINS: dict[int, str] = {1: "ERRNO", 2: "STD"}


def names_of(objfile: str | None) -> dict[str, dict[str, str]]:
    """
    The `function` and `type` maps of the names file beside an executable or shared library, each from a C name to its
    Cove name, read again when the file's modification time changes; both are empty without one.
    """
    path = f"{objfile}.cove-names" if objfile else ""

    try:
        return read_names(path, os.stat(path).st_mtime_ns)
    except OSError:
        return {"function": {}, "type": {}}


@functools.lru_cache(maxsize=1)  # one program is debugged at a time; another's file is only read again
def read_names(path: str, _stamp: int) -> dict[str, dict[str, str]]:
    """
    The maps of the names file at `path` as it is at the modification time `_stamp`, which keys the cache.
    """
    maps: dict[str, dict[str, str]] = {"function": {}, "type": {}}

    with open(path, encoding="utf-8") as lines:
        for line in lines:
            kind, c_name, cove, _line = line.rstrip("\n").split("\t")
            maps[kind][c_name] = cove

    return maps


def quoted(pointer: gdb.Value, length: int) -> str:
    """
    The first bytes of a string as a quoted literal.

    Args:
        pointer: the address of the first byte.
        length: how many bytes the string has.

    Returns:
        At most SUMMARY_BYTES bytes in quotes, then `...` if there are more, or `<unreadable>`.
    """
    count = min(length, SUMMARY_BYTES)

    try:
        raw = bytes(gdb.selected_inferior().read_memory(pointer, count)) if count else b""
    except gdb.MemoryError:
        return "<unreadable>"

    return '"' + raw.decode("utf-8", "backslashreplace") + '"' + ("..." if length > count else "")


class StrPrinter:
    """
    std::string::Str: its bytes and length.
    """

    def __init__(self, value: gdb.Value) -> None:
        """
        Keep the value to print.
        """
        self.value: gdb.Value = value

    def to_string(self) -> str:
        """
        The bytes in quotes and the length.
        """
        length = int(self.value["len"])

        return f"{quoted(self.value['data'], length)} (len {length})"


class StringPrinter:
    """
    std::string::String: its bytes, length and, on the heap, capacity. Bit 0 of `_alloc` marks the heap layout.
    """

    def __init__(self, value: gdb.Value) -> None:
        """
        Keep the value to print.
        """
        self.value: gdb.Value = value

    def to_string(self) -> str:
        """
        The bytes in quotes, the length and the layout or capacity.
        """
        if int(self.value["_alloc"]) & 1:
            length = int(self.value["_len"])

            return f"{quoted(self.value['_ptr'], length)} (len {length}, cap {int(self.value['_cap'])})"

        length = int(self.value["_tag"])

        return f"{quoted(self.value['_small'].address, length)} (len {length}, inline)"


class ElementsPrinter:
    """
    std::list::List and SmallList: their length and capacity, and their elements as an array. A SmallList
    whose `_cap` is 0 keeps its elements inline in `_small`, else in the block `_heap`.
    """

    def __init__(self, value: gdb.Value) -> None:
        """
        Keep the value to print.
        """
        self.value: gdb.Value = value

    def first(self) -> gdb.Value:
        """
        The address of the first element.
        """
        names = [field.name for field in self.value.type.strip_typedefs().fields()]

        if "_data" in names:
            return self.value["_data"]

        return self.value["_small"][0].address if int(self.value["_cap"]) == 0 else self.value["_heap"]

    def to_string(self) -> str:
        """
        The length and capacity: a SmallList's inline capacity, the length of `_small`, while its elements are inline.
        A SmallList has no `_data`; its `_small` is a member of an anonymous union, which `fields()` does not name.
        """
        length = int(self.value["_len"])
        names = [field.name for field in self.value.type.strip_typedefs().fields()]

        if "_data" not in names and int(self.value["_cap"]) == 0:
            return f"len {length}, cap {self.value['_small'].type.range()[1] + 1}, inline"

        return f"len {length}, cap {int(self.value['_cap'])}"

    def children(self) -> Iterator[tuple[str, gdb.Value]]:
        """
        Each element in use, at most CHILDREN_MAX, named by its index.
        """
        first = self.first()

        for i in range(min(int(self.value["_len"]), CHILDREN_MAX)):
            yield f"[{i}]", (first + i).dereference()

    def display_hint(self) -> str:
        """
        Show the children as an array's elements.
        """
        return "array"


class ErrorPrinter:
    """
    std::error::Error: success, or its code and domain.
    """

    def __init__(self, value: gdb.Value) -> None:
        """
        Keep the value to print.
        """
        self.value: gdb.Value = value

    def to_string(self) -> str:
        """
        `success`, or the code and the domain's name or number.
        """
        code = int(self.value["code"])
        domain = int(self.value["domain"])

        return "success" if code == 0 else f"code {code}, domain {DOMAINS.get(domain, domain)}"


def linkage_name(frame: gdb.Frame) -> str | None:
    """
    The C name of a frame's function as the object spells it. Without debug information gdb names a frame by its
    symbol, which it reads as Ada would, `geo.sum` for `geo__sum`, unless `print demangle` is off.
    """
    demangle = gdb.parameter("print demangle")
    gdb.execute("set print demangle off", to_string=True)

    try:
        return frame.name()
    finally:
        gdb.execute(f"set print demangle {'on' if demangle else 'off'}", to_string=True)


class CoveFrame(FrameDecorator):
    """
    A frame shown with the Cove name of its function.
    """

    def function(self) -> str | int | None:
        """
        The Cove name of the frame's function, from the names file beside the object that holds the frame's code, by
        its linkage name with a compiler clone's suffix taken off, or what gdb gives when that file does not list it.
        """
        name = super().function()

        if not isinstance(name, str):
            return name

        symbol = linkage_name(self.inferior_frame()) or name

        if clone := CLONE.match(symbol):
            symbol = clone[1]

        # solib_name is None for an address of the executable itself.
        objfile = gdb.solib_name(self.inferior_frame().pc()) or gdb.current_progspace().filename

        return names_of(objfile)["function"].get(symbol, name)

    def filename(self) -> str | None:
        """
        The source file as an absolute path: gdb's MI leaves out the fullname of a decorated frame, so VS Code
        opens the source only by an absolute path.
        """
        symtab = self.inferior_frame().find_sal().symtab

        return symtab.fullname() if symtab else super().filename()


class CoveNames:
    """
    The frame filter that decorates every frame with CoveFrame.
    """

    name: str = "cove"
    priority: int = 100  # gdb runs filters from the highest priority; no other filter is expected
    enabled: bool = True

    def filter(self, frames: Iterator[FrameDecorator]) -> Iterator[FrameDecorator]:
        """
        Decorate each frame.
        """
        return map(CoveFrame, frames)


def std_printers() -> gdb.printing.RegexpCollectionPrettyPrinter:
    """
    The printers of std's types whose C names are fixed, chosen by the C name of the struct.
    """
    printers = gdb.printing.RegexpCollectionPrettyPrinter("cove")
    printers.add_printer("Str", "^std__string__Str$", StrPrinter)
    printers.add_printer("String", "^std__string__String$", StringPrinter)
    printers.add_printer("Error", "^std__error__Error$", ErrorPrinter)

    return printers


def elements_printer(value: gdb.Value) -> ElementsPrinter | None:
    """
    ElementsPrinter for an instance of List or SmallList, which the names file lists by its C name; else None.
    """
    tag = gdb.types.get_basic_type(value.type).tag or ""
    cove = names_of(gdb.current_progspace().filename)["type"].get(tag, "")

    return ElementsPrinter(value) if cove.startswith(ELEMENTS) else None


gdb.printing.register_pretty_printer(None, std_printers(), replace=True)
gdb.pretty_printers.append(elements_printer)
gdb.frame_filters[CoveNames.name] = CoveNames()
