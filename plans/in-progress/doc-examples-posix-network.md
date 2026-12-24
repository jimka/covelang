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

## Implementation Notes

Deviations, each open to the user's review:

- **Five more names do not run:** `netdb::setnetgrent`, `getnetgrent`, `getnetgrent_r`, `endnetgrent` and `innetgr`. The plan's list does not name them. Their doc comments say that they may ask NIS servers over the network, and Debian's and Ubuntu's `/etc/nsswitch.conf` names `nis` for netgroups. So 26 examples do not run, not 21.
- **The examples add 4,301 lines** to `lib/std`, against 4,200: 20.4 lines each. `git diff --patience --numstat` counts them, and no removed line. What is left to cut is the clean-up and the tests of results, which the conventions ask for.
- **`socket::bind`'s example makes a Unix socket** in the working directory, since a path is what `bind` alone creates. It unlinks the path only where its own `bind` succeeded, which fails on a path that exists.
- **`signal::siginterrupt`'s example reads the flag back with `sigaction`,** instead of interrupting a call: a signal that arrives in the middle of a wait needs a timer or a second process.
- **`signal::sigstack`'s example only reads the stack,** as the call takes no size to set one safely.
- **Every example that signals a child** first tests with `if` that there is one, since a release build drops `assert`, and `kill(-1)` signals every process of the user.

Findings, each left as it is, for the user to decide:

- **`in::inet6_rth_segments`:** its doc comment says that it counts the addresses in the header. glibc 2.39 counts the room that `inet6_rth_init` was given: 3 for a new header with room for 3 and no address. The example fills the header first.
- **`in::inet6_option_next`:** its doc comment says that it skips padding, and that `*tptrp` is null after the last option. glibc 2.39 gives each padding option (types 0 and 1) as an option, and leaves `*tptrp` as it was at the end. The example looks for its option's type, and asserts nothing about the pointer.
- **`signal::sigqueue`:** its doc comment says that two signals sent before the first is delivered arrive as two. On Linux that holds for the real-time signals only: of two `SIGUSR1` sent with the values 7 and 8, the first alone arrives. The example uses `SIGRTMIN`.
- **`IN6ADDR_LOOPBACK_INIT` as the initializer of a `struct in6_addr`** compiles, with a warning that Cove cannot tell the type of the operand, which `-Werror` turns into an error. The examples use `in6addr_loopback`.
- **`char control[CMSG_SPACE(sizeof(int))]`,** the usual way to size such a buffer in C, gets a warning too, as Cove does not evaluate the macro call. The examples name the length with an enum constant, as the warning advises.
- **`NO_EXAMPLE` got no new name.**
- **Five examples of earlier plans call `kill(child, SIGKILL)` behind `assert(child >= 0)` alone:** `std::posix::wait::waitpid`, two of `std::posix::mman` and two of `std::posix::unistd`. In a release build a failed `fork` turns that into `kill(-1, SIGKILL)`. This plan does not change them.

All examples were also run eight times in a row, once built with `--release`, and once under `strace`: the only addresses were 127.0.0.1, `control.sock` and the socket of `nscd`, and every signal went to the example's own process, its child or its child's own group.

The comment review read the 342 comment lines of the examples, those that do not run and the six module examples included, and changed 5. The audit read them all again, and its fixes changed 2 and added 2; there are 344 now.

The first audit round had two blocking findings, both fixed in the examples:

- A comment in `inet6_opt_find` and in `inet6_opt_next` gave the header 4 bytes of padding; it holds 6.
- `sockatmark` waited for a connection, and `sendto` for a datagram, before they tested the call that brings it. A machine whose loopback interface is down left them waiting. These two now test the call before the wait, and so do `recvfrom`, `shutdown`, `socketpair` and `pthread_kill`.

Of its other remarks, three are fixed: `sigwaitinfo` no longer relies on an inherited action of `SIGCHLD`, the child of `socketpair` closes the parent's end, and the `inet6_option_` examples test `calloc` before they use its memory. Two are left as they are:

- In a release build, `waitpid` after a failed `posix_spawn` or `fork` would wait for any child of the group. The pilot has the same shape, and no signal is sent.
- `killpg` would leave its paused child running if `setpgid` failed on it.

The second round had no blocking finding. It found that `kill` and `killpg` would wait for ever where the program inherited an ignored or blocked `SIGTERM`; they now send `SIGKILL`. A few examples test other results wrongly under an unusual inherited state, as `waitpid` gives no status where `SIGCHLD` is ignored; they are left as they are.
