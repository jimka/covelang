# Agent queries

`cove query` answers seven kinds from both builds' indexes, checking again for each query; `cove-mcp`, a Python MCP server, offers them to agents.

## Decisions

- 2026-11-29, the user's request ("Yes, add the agent-queries plan"): a codegraph-like query interface over Cove's own index, for more efficient AI-agent token use. The design details of the brief (an index stored on disk, the query kinds, the MCP server's language) were proposals, not the user's decisions.
- 2026-11-30, user decision: when the checks give no index, `cove query` shows the errors that stopped them, as `cove check` prints them, a missing entry file and malformed `--unsaved` text among them, and its own line only when they reported none; a project with neither `source/main.cove` nor a test file gets the program's check, which says the entry file is missing.
- 2026-11-30, user decision: `cove-mcp` answers a message that is not a JSON object, a batch included, with Invalid Request (-32600, id null), a call whose `params`, tool name or `arguments` are of the wrong shape with Invalid params (-32602), and runs cove with its stdin closed.
- 2026-11-30, user decision: a file in an MCP subject stays relative to `path`, as the answers spell it (a plan choice the user kept).
- 2026-11-29, accepted the recommendation: this repository's own agents use `cove-mcp`, through a `.mcp.json` at the repository root and a section of `CLAUDE.md` telling them to use the `cove_*` tools for `.cove` files instead of grep and reading files.

## Plan choices

Plan choices, not the user's and open to change: a command, `cove query <kind> <subject> [<file>]`, not an option of `cove check`, which runs the checks of `cove check --index` with the index in a string and answers from that text (`answer_query`, `src/sema/query.cpp`); in a project, the program when `source/main.cove` exists and the test build when a test file exists, both answered from together; nothing stored between queries, each checking again; the checks' diagnostics held back (`set_diagnostics_quiet`, `take_held_diagnostics`), a note when they counted an error, and the first reporting check's diagnostics when neither printed an index; a subject is a place when it ends in `:<line>` or `:<line>:<col>`, else a name, `Q::…::name` matching the end of the scope path (the file's path segments, then the impl or the field's type, then the name); seven kinds, `def`, `show`, `refs`, `callers`, `callees`, `impls` and `outline`, in grep-like lines that start with a place; the group, call and implementation rules of the VS Code extension's navigation written again in C++, the extension keeping its own JavaScript; `show` capped at 50 source lines; the MCP server a Python script over `cove query` (`tools/cove_mcp.py`, installed as `cove-mcp`), a tool per kind taking `subject` and an optional `path`, not a server inside cove; this repository's `.mcp.json` running the script and `build/debug_checked/cove` of the checkout; `cove query` kept apart from `cove check --extract`; a later LSP wrapper calling `cove query`. From the editor-accuracy plan (2026-12-01): a note after the answer for each body with a syntax error, `note: <place>: the body of '<name>' does not parse, so its calls and uses are left out`, before the note for a check with errors; a subject whose Cove file no `scope` line names is an error saying why: `cannot read '<file>'`, `no index holds '<file>': '<command>' stopped before name resolution; run it to see why` when a build gave no index (`Query::stopped`), else `'<file>' is in no build: neither 'cove check' nor 'cove check --tests' loads it`, naming the checks that ran (`Query::checks`), one alone as `'cove check one.cove' does not load it`; a relative `$COVE` resolved in the checkout of each call's `path`, the nearest directory with a `.git` entry, else the server's own, with a note naming it.

## Known gaps

- A C declaration, like a local, is found by its place only, not by its name.
- A field is qualified by its type only when that type has `member` lines, which come from the types the index's details name; a trait's function is printed and matched without its trait (`area`, not `Area::area`).
- A qualifier matches path segments, so `source::geo::twice` names `twice` too.
- A declaration line is cut at its first `//`, a `//` in a string included; `show` counts brackets without skipping strings and comments outside function bodies, up to 50 lines.
- `callers` counts any use of a function as a call, its address taken too, and lists no call through a function pointer or a function-like macro; a use outside every function body has no caller.
- While a check gives an index, its diagnostics show only as the note.
- Two checks per query take twice a check's time, about 0.6 s at 40,000 lines in a release build, and one to a few seconds under the debug build's sanitizers.
