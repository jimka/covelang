#!/usr/bin/env python3
# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""
An MCP server over `cove query` (docs/build/queries.md, For AI agents): it reads JSON-RPC messages, one per line, on
stdin and writes its answers, one per line, on stdout, offering a tool per query kind, so that an AI agent asks about
the names of a Cove program in one call instead of grepping and reading files. Installed as cove-mcp; needs Python 3.9
or later and only its standard library.
"""

import json
import os
import shutil
import subprocess
import sys
from typing import Any, Optional

# The MCP revision this server was written against, answered when the client asks for none.
PROTOCOL_VERSION: str = "2025-06-18"
# Seconds a query may take: this only stops a hung cove, since a 40,000-line project answers in under a second.
QUERY_TIMEOUT_S: int = 120
# The JSON-RPC 2.0 error codes MCP answers with: a line that is not JSON, a message that is no request object (a batch
# among them, which MCP does not use), an unknown method, an unknown tool or params of the wrong shape.
PARSE_ERROR: int = -32700
INVALID_REQUEST: int = -32600
METHOD_NOT_FOUND: int = -32601
INVALID_PARAMS: int = -32602
# How each tool but cove_outline describes its subject; a file in it is relative to `path`, as the answers spell it.
SUBJECT: str = (
    " The subject is a name (`twice`), a qualified name (`Point::sum`, `geo::twice`; `Vec3f::sum` through a typedef"
    " of an impl's type, or `float<3>::sum`, the type as answers spell it) or a place (`FILE:LINE` or"
    " `FILE:LINE:COL`, the column in bytes, the file relative to `path` or absolute)."
)
# Each kind of `cove query`, in its order, with its tool's description.
KINDS: dict[str, str] = {
    "def": "Where a Cove declaration is, with its kind and signature. Use instead of grepping for its name.",
    "show": "A Cove declaration's signature, doc comment and source, up to 50 lines. Use instead of reading the file.",
    "refs": "Every place a Cove declaration's name is written in the program and its tests, with the function each is"
    " in, then the calls an operator, a subscript or a conversion makes, marked so. Use instead of grepping for it.",
    "callers": "Which functions call a Cove function, method or pointer to a function, from both the program and"
    " its tests, the calls an operator, a subscript or a conversion makes where no name is written included, and"
    " which take its address, read the pointer or pass it to a macro, which the answer cannot follow further. Use"
    " instead of grepping for the name.",
    "callees": "The functions and methods a Cove function's body calls, with their signatures, those an operator, a"
    " subscript or a conversion makes where no name is written included, and the pointers and macros it calls, which"
    " the answer cannot follow further.",
    "impls": "The impls of a Cove trait or on a type, or the impl functions that define a trait's function.",
    "outline": "The declarations of a Cove file, one line each with its signature. Use instead of reading the file."
    " The subject is the file, relative to `path` or absolute.",
}
# Each tool's name and its kind.
TOOLS: dict[str, str] = {f"cove_{kind}": kind for kind in KINDS}


def cove_path() -> str:
    """
    The server's cove: `$COVE`'s first entry, a path made absolute against the directory the server starts in, since
    each call runs cove in another; else the cove beside this script, where `make install` puts both; else cove on PATH.
    """
    cove = next((each for each in os.environ.get("COVE", "").split(":") if each), "")
    beside = os.path.join(os.path.dirname(os.path.realpath(__file__)), "cove")

    if cove:
        return os.path.abspath(cove) if os.sep in cove else cove

    return beside if os.access(beside, os.X_OK) else shutil.which("cove") or "cove"


COVE: str = cove_path()


def checkout_of(path: str) -> Optional[str]:
    """
    The checkout holding `path`: the nearest directory at or above it with a `.git` entry, a worktree's file included.
    """
    directory = os.path.abspath(path if os.path.isdir(path) else os.path.dirname(os.path.abspath(path)))

    while not os.path.exists(os.path.join(directory, ".git")):
        if directory == os.path.dirname(directory):
            return None

        directory = os.path.dirname(directory)

    return directory


# The coves `$COVE` names, in order of preference: its entries separated by ':', empty ones dropped; and where those
# that are relative are taken from for a call whose checkout has none built.
COVES: list[str] = [cove for cove in os.environ.get("COVE", "").split(":") if cove]
START: str = os.getcwd()


def newest_source(root: str) -> tuple[float, str]:
    """
    The newest source file, `.cpp` or `.h`, under `root`'s `src/`: a cove built there before it changed is one make
    would build again; an editor's swap or backup file there is not.

    Returns:
        Its modification time and path, or (0.0, '') when there is none.
    """
    newest = (0.0, "")

    for directory, _, files in os.walk(os.path.join(root, "src")):
        for path in (os.path.join(directory, name) for name in files if name.endswith((".cpp", ".h"))):
            try:
                newest = max(newest, (os.stat(path).st_mtime, path))
            except OSError:  # removed since the walk listed it, which is no change make would build
                continue

    return newest


def pick(root: str) -> tuple[Optional[str], str]:
    """
    Which of `$COVE`'s coves in `root` a call runs: the first built since `root`'s `src/` last changed, else the newest.

    Returns:
        The cove, None when none is built, and the note to end the answer with, '' for none.
    """
    built = [cove for cove in (os.path.join(root, each) for each in COVES) if os.access(cove, os.X_OK)]
    changed, source = newest_source(root)
    current = [cove for cove in built if os.path.getmtime(cove) >= changed]

    if current or not built:
        return (current[0] if current else None), ""

    newest = max(built, key=os.path.getmtime)

    return newest, (f"note: {newest} was built before {source} changed, so the answer may not be the current"
                    " compiler's; build it again\n")


def cove_for(path: str) -> tuple[str, str]:
    """
    The cove a call on `path` runs. Relative paths in `$COVE`, separated by ':', name coves in each checkout, so the
    checkout holding `path` runs one of its own, with its std, if it has one built (pick); else one of the server's
    START, by the same rule, with a note saying whose the answer is.

    Returns:
        The cove, and the note to end the answer with, '' for none.
    """
    if not COVES or not all(os.sep in cove and not os.path.isabs(cove) for cove in COVES):
        return COVE, ""

    checkout = checkout_of(path)
    own, note = pick(checkout) if checkout is not None else (None, "")

    if own is not None:
        return own, note

    server, note = pick(START)
    server = server or os.path.join(START, COVES[0])

    return server, note + (f"note: answered by {server} and its std, as {checkout} has none built\n"
                           if checkout is not None else "")


def tools() -> list[dict[str, Any]]:
    """
    The tools of `tools/list`, one per kind, each taking a subject and an optional path.
    """
    path = {"type": "string", "description": "The project directory, or a .cove file to query on its own, from its"
            " directory; default: the directory the server runs in."}
    schema = {"type": "object", "properties": {"subject": {"type": "string"}, "path": path}, "required": ["subject"]}

    return [{"name": name, "description": KINDS[kind] + ("" if kind == "outline" else SUBJECT), "inputSchema": schema}
            for name, kind in TOOLS.items()]


def call_tool(kind: str, arguments: dict[str, Any]) -> dict[str, Any]:
    """
    Run `cove query`, with the cove cove_for gives, in the directory `path` names, or on the file it names, from the
    file's directory.

    Returns:
        The tool's result: cove's stdout, followed by its stderr, which holds the diagnostics of a check with errors also
        when cove answers, with `isError` set when it failed.
    """
    path = arguments.get("path", ".")
    cove, note = cove_for(path)
    args = [cove, "query", kind, arguments.get("subject", "")]

    if os.path.isfile(path):
        path, file = os.path.split(os.path.abspath(path))
        args.append(file)

    try:
        # No stdin of its own: the server's stdin is the client's channel, which cove must never read.
        done = subprocess.run(args, cwd=path, stdin=subprocess.DEVNULL, capture_output=True, text=True,
                              timeout=QUERY_TIMEOUT_S)
    except (OSError, subprocess.TimeoutExpired) as e:
        return {"content": [{"type": "text", "text": str(e)}], "isError": True}

    text = done.stdout + done.stderr + note

    return {"content": [{"type": "text", "text": text}], "isError": done.returncode != 0}


def malformed(method: Any, params: Any) -> str:
    """
    Why `params` do not fit `method`: they are no object, or a `tools/call`'s name is no string or its arguments are no
    object whose subject and path are strings, or a known tool's arguments hold no subject.

    Returns:
        The message of the Invalid params error, or '' when they fit.
    """
    if not isinstance(params, dict):
        return "params must be an object"

    arguments = params.get("arguments") or {}

    if method == "tools/call" and not isinstance(params.get("name"), str):
        return "the tool's name must be a string"

    if method == "tools/call" and (not isinstance(arguments, dict) or
                                   not all(isinstance(arguments.get(key, ""), str) for key in ("subject", "path"))):
        return "arguments must be an object whose subject and path are strings"

    if method == "tools/call" and params.get("name") in TOOLS and "subject" not in arguments:
        return "arguments must hold a subject"

    return ""


def handle(message: Any) -> Optional[dict[str, Any]]:
    """
    Answer one JSON-RPC message.

    Returns:
        The answer, or None for a notification, which has no id.
    """
    if not isinstance(message, dict):
        return {"jsonrpc": "2.0", "id": None, "error": {"code": INVALID_REQUEST, "message": "not a request object"}}

    if "id" not in message:
        return None

    method = message.get("method")
    params = message.get("params") or {}
    answer: dict[str, Any] = {"jsonrpc": "2.0", "id": message["id"]}
    problem = malformed(method, params)

    if problem:
        answer["error"] = {"code": INVALID_PARAMS, "message": problem}
    elif method == "initialize":
        answer["result"] = {"protocolVersion": params.get("protocolVersion", PROTOCOL_VERSION),
                            "capabilities": {"tools": {}}, "serverInfo": {"name": "cove", "version": "1"}}
    elif method == "ping":
        answer["result"] = {}
    elif method == "tools/list":
        answer["result"] = {"tools": tools()}
    elif method == "tools/call" and params.get("name") in TOOLS:
        answer["result"] = call_tool(TOOLS[params["name"]], params.get("arguments") or {})
    elif method == "tools/call":
        answer["error"] = {"code": INVALID_PARAMS, "message": f"unknown tool '{params.get('name')}'"}
    else:
        answer["error"] = {"code": METHOD_NOT_FOUND, "message": f"unknown method '{method}'"}

    return answer


def main() -> None:
    """
    Answer each message of stdin on stdout, until stdin ends.
    """
    for line in sys.stdin:
        try:
            answer = handle(json.loads(line))
        except json.JSONDecodeError:
            answer = {"jsonrpc": "2.0", "id": None, "error": {"code": PARSE_ERROR, "message": "not JSON"}}

        if answer is not None:
            print(json.dumps(answer), flush=True)


if __name__ == "__main__":
    main()
