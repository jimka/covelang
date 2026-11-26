# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""
gdb support for Cove programs: Cove names in backtraces, and the values of std's Str, String, Vec, SmallVec and Error.

Load it with `source cove_gdb.py`; the VS Code extension adds that command to every cppdbg launch. The printers read
the fields of lib/std/string.cove, vec.cove and error.cove, so a change to those layouts changes this file too.
"""

import re
from collections.abc import Iterator

import gdb
import gdb.printing
from gdb.FrameDecorator import FrameDecorator

# The suffixes of the copies the backend prints (inline, always-inline, va_list variant), left out of a frame's name.
COPY_SUFFIX: re.Pattern[str] = re.compile(r"__(?:inline|always_inline|va)__$")
# How many bytes of a string a value shows: enough to recognize it, little enough to read even from a broken value.
SUMMARY_BYTES: int = 200
# How many elements of a container a value lists: a panel stays fast on a large or corrupted length.
CHILDREN_MAX: int = 1000
# The domains std reserves for an Error, by number (lib/std/error.cove).
DOMAINS: dict[int, str] = {1: "ERRNO", 2: "STD"}


def cove_name(name: str) -> str:
    """
    The Cove spelling of a mangled C name, `std__vec__Vec__push__int` as `std::vec::Vec::push::int`; any name that
    starts with `_` or holds no `__` stays as it is.
    """
    if name.startswith("_") or "__" not in name:
        return name

    return COPY_SUFFIX.sub("", name).replace("__", "::")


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
    std::vec::Vec and SmallVec: their length and capacity, and their elements as an array. A SmallVec whose `_cap` is 0
    keeps its elements inline in `_small`, else in the block `_heap`.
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
        The length and capacity.
        """
        return f"len {int(self.value['_len'])}, cap {int(self.value['_cap'])}"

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


class CoveFrame(FrameDecorator):
    """
    A frame shown with the Cove name of its function.
    """

    def function(self) -> str | int | None:
        """
        The Cove name of the frame's function, or what gdb gives when it has no name.
        """
        name = super().function()

        return cove_name(name) if isinstance(name, str) else name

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
    The printers of std's types, chosen by the C name of the struct.
    """
    printers = gdb.printing.RegexpCollectionPrettyPrinter("cove")
    printers.add_printer("Str", "^std__string__Str$", StrPrinter)
    printers.add_printer("String", "^std__string__String$", StringPrinter)
    # Every instance of Vec and SmallVec, but not a method's results struct, `std__vec__Vec__pop__int__ret`.
    printers.add_printer("Vec", r"^std__vec__(Small)?Vec__(?!.*__ret$)", ElementsPrinter)
    printers.add_printer("Error", "^std__error__Error$", ErrorPrinter)

    return printers


gdb.printing.register_pretty_printer(None, std_printers(), replace=True)
gdb.frame_filters[CoveNames.name] = CoveNames()
