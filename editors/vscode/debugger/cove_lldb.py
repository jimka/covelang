# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""
LLDB support for Cove programs: the values of std's Str, String, Vec, SmallVec and Error.

Load it with `command script import cove_lldb.py`; the VS Code extension adds that command to every CodeLLDB launch.
The summaries read the fields of lib/std/string.cove, vec.cove and error.cove, so a change to those layouts changes
this file too.
"""

import re

import lldb

# How many bytes of a string a value shows: enough to recognize it, little enough to read even from a broken value.
SUMMARY_BYTES: int = 200
# How many elements of a container a value lists: a panel stays fast on a large or corrupted length.
CHILDREN_MAX: int = 1000
# The domains std reserves for an Error, by number (lib/std/error.cove).
DOMAINS: dict[int, str] = {1: "ERRNO", 2: "STD"}
# Every instance of Vec and SmallVec, but not a method's results struct, `std__vec__Vec__pop__int__ret`. LLDB's own
# type regexes have no lookahead, so is_elements applies this one.
ELEMENTS: re.Pattern[str] = re.compile(r"^(struct )?std__vec__(Small)?Vec__(?!.*__ret$)")


def field(value: lldb.SBValue, name: str) -> int:
    """
    The unsigned value of the field `name` of `value`.
    """
    return value.GetChildMemberWithName(name).GetValueAsUnsigned()


def quoted(value: lldb.SBValue, address: int, length: int) -> str:
    """
    The first bytes of a string as a quoted literal.

    Args:
        value: any value of the process that holds the string.
        address: the address of the first byte.
        length: how many bytes the string has.

    Returns:
        At most SUMMARY_BYTES bytes in quotes, then `...` if there are more, or `<unreadable>`.
    """
    count = min(length, SUMMARY_BYTES)

    if count == 0:
        return '""'

    error = lldb.SBError()
    raw = value.GetProcess().ReadMemory(address, count, error)

    if not error.Success():
        return "<unreadable>"

    return '"' + raw.decode("utf-8", "backslashreplace") + '"' + ("..." if length > count else "")


def is_elements(sbtype: lldb.SBType, _: dict) -> bool:
    """
    Whether a type is an instance of std::vec::Vec or SmallVec, by its C name.
    """
    return ELEMENTS.match(sbtype.GetName()) is not None


def str_summary(value: lldb.SBValue, _: dict) -> str:
    """
    std::string::Str: its bytes and length.
    """
    length = field(value, "len")

    return f"{quoted(value, field(value, 'data'), length)} (len {length})"


def string_summary(value: lldb.SBValue, _: dict) -> str:
    """
    std::string::String: its bytes, length and, on the heap, capacity. Bit 0 of `_alloc` marks the heap layout.
    """
    if field(value, "_alloc") & 1:
        length = field(value, "_len")

        return f"{quoted(value, field(value, '_ptr'), length)} (len {length}, cap {field(value, '_cap')})"

    length = field(value, "_tag")
    small = value.GetChildMemberWithName("_small").GetLoadAddress()

    return f"{quoted(value, small, length)} (len {length}, inline)"


def elements_summary(value: lldb.SBValue, _: dict) -> str:
    """
    std::vec::Vec and SmallVec: their length and capacity.
    """
    raw = value.GetNonSyntheticValue()

    return f"len {field(raw, '_len')}, cap {field(raw, '_cap')}"


def error_summary(value: lldb.SBValue, _: dict) -> str:
    """
    std::error::Error: success, or its code and domain.
    """
    code = value.GetChildMemberWithName("code").GetValueAsSigned()
    domain = field(value, "domain")

    return "success" if code == 0 else f"code {code}, domain {DOMAINS.get(domain, domain)}"


class Elements:
    """
    The elements of a std::vec::Vec or SmallVec as children. A SmallVec whose `_cap` is 0 keeps its elements inline in
    the array `_small`, else in the block `_heap`.
    """

    def __init__(self, value: lldb.SBValue, _: dict) -> None:
        """
        Keep the value and read its elements' place.
        """
        self.value: lldb.SBValue = value
        self.address: int = 0
        self.item: lldb.SBType = lldb.SBType()
        self.count: int = 0
        self.update()

    def update(self) -> bool:
        """
        Read where the elements are, their type and how many to show.
        """
        data = self.value.GetChildMemberWithName("_data")

        if not data.IsValid():
            data = self.value.GetChildMemberWithName("_small" if field(self.value, "_cap") == 0 else "_heap")

        if data.GetType().IsArrayType():
            self.address = data.GetLoadAddress()
            self.item = data.GetType().GetArrayElementType()
        else:
            self.address = data.GetValueAsUnsigned()
            self.item = data.GetType().GetPointeeType()

        self.count = min(field(self.value, "_len"), CHILDREN_MAX)

        return False  # LLDB asks again at the next stop, so the children are never stale

    def num_children(self) -> int:
        """
        How many elements to show.
        """
        return self.count

    def has_children(self) -> bool:
        """
        A vector always offers children, so that it can be opened.
        """
        return True

    def get_child_index(self, name: str) -> int:
        """
        The index of the child named `[index]`.
        """
        return int(name.strip("[]"))

    def get_child_at_index(self, index: int) -> lldb.SBValue:
        """
        The element at `index`, read from the process.
        """
        return self.value.CreateValueFromAddress(f"[{index}]", self.address + index * self.item.GetByteSize(), self.item)


def __lldb_init_module(debugger: lldb.SBDebugger, _: dict) -> None:
    """
    Register the summaries and the children in the category `cove`, chosen by the C name of the struct.
    """
    elements = f"--recognizer-function {__name__}.is_elements"

    for command in (
        f'type summary add -w cove -F {__name__}.str_summary -x "^(struct )?std__string__Str$"',
        f'type summary add -w cove -F {__name__}.string_summary -x "^(struct )?std__string__String$"',
        f'type summary add -w cove -F {__name__}.error_summary -x "^(struct )?std__error__Error$"',
        f"type summary add -e -w cove -F {__name__}.elements_summary {elements}",
        f"type synthetic add -w cove -l {__name__}.Elements {elements}",
        "type category enable cove",
    ):
        debugger.HandleCommand(command)
