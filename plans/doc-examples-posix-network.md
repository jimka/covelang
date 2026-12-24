---
depends-on: [doc-examples-groundwork]
---

# Examples for std::posix Networking, Signals and Spawning — Implementation Plan

## Overview

The functions of six POSIX headers get their examples: 211 doc statements, of which 41 are declared only under `-D_GNU_SOURCE`.

This is a group plan of phase 2. It is carried out as [How a group plan is carried out](implemented/doc-examples-groundwork.md#how-a-group-plan-is-carried-out) says; that section moves with its plan to `plans/implemented/` and is required reading. This plan adds the worklist, the hazards and the budget.

**Budget:** 4,200 lines added under `lib/std`, a hard limit, for 211 examples. The pilot's examples took 17.4 lines each, the three lines around the code included. No line of code changes, and `docs/api/` is generated and not counted.

---

## Architecture Decisions

The precedent is the pilot, [implemented/doc-example-section.md](implemented/doc-example-section.md).

### Sockets stay on the machine

Prefer `socketpair`. Where an address is needed, bind to IPv4 `127.0.0.1` and port 0, and read the port back with `getsockname`. Do not open an IPv6 socket, since a container may have no IPv6.

### Host names are numbers

`gethostbyname("127.0.0.1")`, `getaddrinfo` with `AI_NUMERICHOST` and `getnameinfo` with `NI_NUMERICHOST | NI_NUMERICSERV` ask no server. `getaddrinfo_a` with `GAI_WAIT` was tried so too.

### Three functions need `libresolv`

`inet_net_ntop`, `inet_net_pton` and `inet_neta` are defined there. The example imports `c "arpa/inet.h" link "resolv"` beside `std::posix::inet`. This was tried and links.

### A signal is blocked before it is raised

`sigwait`, `sigwaitinfo`, `sigtimedwait`, `sigsuspend`, `sigpause` and `sigpending` block the signal, raise it, then wait. The signal is pending by then, so the wait ends at once.

### What sets near-identical functions apart

| Family | What each example shows |
| --- | --- |
| `getservbyname`, `getservbyname_r` and the other `_r` forms | the plain one: the static result copied before the next call; the `_r` one: the caller's buffer, and `ERANGE` when it is too small where the doc comment says so |
| `get…ent`, `set…ent`, `end…ent` | `get`: the walk; `set`: the walk begun again; `end`: the database closed after an early stop |
| `inet_addr`, `inet_aton`, `inet_pton`, `inet_network` | `inet_aton`: tells 255.255.255.255 from an error, which `inet_addr` cannot; `inet_pton`: refuses `127.1`; `inet_network`: host byte order |
| `send`, `sendto`, `sendmsg`, `sendmmsg` and the `recv` forms | a connected pair; an address per datagram; two buffers or a passed descriptor; several datagrams in one call |
| `inet6_opt_…` and `inet6_rth_…` | each a step of building or reading one header, with the numbers of RFC 3542 |
| `signal`, `sigaction`, `sigset`, `sysv_signal` | whether the handler stays installed after the first signal |

### Examples that do not run

| Name | Why |
| --- | --- |
| `netdb::rcmd`, `rcmd_af`, `rexec`, `rexec_af` | need a network and a server |
| `netdb::rresvport`, `rresvport_af`, `in::bindresvport` | need a privilege |
| `netdb::ruserok`, `ruserok_af`, `iruserok`, `iruserok_af` | read the machine's trust files, and may ask a name server |
| `netdb::gethostbyaddr`, `gethostbyaddr_r` | may ask a name server |
| `netdb::getnetbyname`, `getnetbyname_r`, `getnetbyaddr`, `getnetbyaddr_r` | may ask a name server |
| `in::getsourcefilter`, `setsourcefilter`, `getipv4sourcefilter`, `setipv4sourcefilter` | need a network interface that has joined a multicast group |

Every other example runs.

---

## Worklist

Counted from the index on 2026-12-24. `--doc-format` prints the names of a module once it is in `EXAMPLE_MODULES`.

| Module | Doc statements | Of these, only under `-D_GNU_SOURCE` |
| --- | --- | --- |
| `std::posix::netdb` | 67 | 4 |
| `std::posix::in` | 32 | 23 |
| `std::posix::inet` | 14 | 0 |
| `std::posix::socket` | 27 | 3 |
| `std::posix::signal` | 42 | 11 |
| `std::posix::spawn` | 29 | 0 |
| **Total** | **211** | 41 |

## Ordered Implementation Steps

1. Take the modules in the order of the worklist. For each: add it to `EXAMPLE_MODULES`, write its examples, and run `make test ONLY='api/examples'`. Check: `python3 -B tools/docs/gen_api.py --doc-format build/release/cove <module>` prints nothing.
2. For each, also run `make test ONLY='api/posix-gnu'`, which requires the hidden names' examples.
3. Do the comment review over all of them.
4. Run `make PROFILE=release api-docs` and commit `docs/api/` alone.
5. Write the Implementation Notes: the comments read and changed, names added to the list above, findings in std.

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Modify | `lib/std/posix/in.cove` |
| Modify | `lib/std/posix/inet.cove` |
| Modify | `lib/std/posix/netdb.cove` |
| Modify | `lib/std/posix/signal.cove` |
| Modify | `lib/std/posix/socket.cove` |
| Modify | `lib/std/posix/spawn.cove` |
| Modify | `tools/docs/gen_api.py`: lines of `EXAMPLE_MODULES`, and of `NO_EXAMPLE` if one is needed |
| Modify | `docs/api/`, by `make api-docs` |

## Verification

- `make test ONLY='api* tools project/test_vscode'` passes.
- `git diff -U0 <start> -- lib | grep '^[-+][^-+]' | grep -v '^+ *\*'` prints nothing but the opening and closing lines of one-line comments that became blocks, so no code changed.
- `git diff --numstat <start> -- lib` against the budget.
- `grep -c 'Example (not run):'` over the files gives 21 in all: the names above.

## Potential Challenges

- **Databases.** `/etc/services`, `/etc/protocols`, `/etc/rpc`, `/etc/networks` and netgroups may be missing. Handle a null result, and assert port 80 or protocol 6 only when the entry was found.
- **Freed memory.** `freeaddrinfo` and `posix_spawnattr_destroy` belong in a `defer`.
- **Deprecated names:** the six `inet6_option_` functions, `inet_neta`, `sigblock`, `siggetmask`, `sighold`, `sigignore`, `siginterrupt`, `sigpause`, `sigrelse`, `sigset`, `sigsetmask` and `sigstack`. Their warning is expected.
- **`sigaltstack` and `sigstack`:** AddressSanitizer has a stack of its own there. Save it and put it back.
- **`sigreturn`** always fails with `ENOSYS`, as its doc comment says; that is what its example shows.
- **`kill` and `killpg`** go to a child, `killpg` to one in a process group of its own.
- **`posix_spawn`** runs `/bin/sh`. The attribute and file-action functions spawn a child where the effect can be tested by its exit status. `posix_spawn_file_actions_addtcsetpgrp_np` and `posix_spawnattr_setcgroup_np` only fill in the object, since a spawn would need a terminal or a cgroup.
- **`pidfd_spawn`** may fail on an older kernel; test its result.
- **Text of `hstrerror` and `gai_strerror`:** assert that it is not empty.

## Critical Files

- [doc-examples-groundwork.md](implemented/doc-examples-groundwork.md): the common part.
- [docs/conventions.md](../docs/conventions.md#examples-and-markdown).
- The pilot: [lib/std/pool.cove](../lib/std/pool.cove), [lib/std/os.cove](../lib/std/os.cove), [lib/std/posix/wait.cove](../lib/std/posix/wait.cove).

## Non-Goals

- Changes to std's behaviour, and changes to other sections of a doc comment.
- Changes to documents other than this plan: `doc-examples-required` updates them once.
- Examples for the modules' C types, constants and trait impls, which need none.
