---
depends-on: [std-net, posix-raw-hover-docs]
---

# std::posix's socket headers — Implementation Plan

## Overview

Four new header-only modules under `lib/std/posix/` pass on the socket headers' raw C names, as the eight modules there
pass on theirs: `std::posix::socket` (`sys/socket.h`), `std::posix::in` (`netinet/in.h`), `std::posix::netdb`
(`netdb.h`) and `std::posix::inet` (`arpa/inet.h`). Each module holds one `import c` line, one `export c` line, a module
doc comment, and a doc statement, `[[doc(names)]];` with its doc comment above it, for every name its header declares
(spec 2.8). Then [lib/std/net.cove:42](../lib/std/net.cove#L42) imports the four modules instead of the headers, and
calls their functions qualified, as `std::fs` calls `fcntl::open`. `tests/project/test_vscode.sh` already checks every
module of `lib/std/posix/`, so the new modules are checked by `make test` without a new coverage check.

The headers declare 605 names, 41 tags and 97 members that no std module documents yet, measured on 2026-12-23 with
glibc 2.39 and clang 20 (Addendum A). That is the size of plan posix-hover-docs, which documented 942 names as one plan,
so the doc-statement approach carries it unchanged. Doc statements emit no C: a program's code, size and speed do not
change, and reading the four modules' comments adds a few milliseconds to a check of a program that loads them.[^cost]

**Budget.** Doc comments are counted with their lines; the code is the statements.

| Part | Budget |
| --- | --- |
| The four new modules, blank lines and comments included | at most 5,100 lines |
| Of those, `[[doc(…)]];` statement lines | at most 480 |
| Of those, `import c` and `export c` lines | 8 |
| `lib/std/net.cove` | at most 32 lines changed, at most 2 added in net |
| `tests/project/test_vscode.sh` | at most 25 code lines added or changed |
| `tests/std/source/net_test.cove`, `error_test.cove` | at most 8 lines changed |
| guides, rationale, ROADMAP and ssot | about 40 lines |

The estimate is about 4,250 lines: 132 function entries of about 18 lines, 6 function-like macro families, about 70
constant families with a paragraph per name, 41 tag entries, 97 member entries, and four module doc comments (Addendum
B). The budget allows the 20 % by which plan posix-hover-docs' text outgrew its estimate. `docs/api/` is regenerated,
not written.

---

## Architecture Decisions

### The user's decisions

- Raw C names stay reachable through a header-only module (ROADMAP principle 3). For the socket headers that is a plan
  of its own after std-net, this one (user, 2026-12-23).
- Every name std makes visible from its own headers is documented as `docs/conventions.md` (C names) says, checked by
  `make test`.
- Performance first, memory second (user, 2026-12-23); the simplest design under a hard size budget.
- Hover and the API reference are exact, or say plainly that they cannot tell.

The decisions recorded in `.agents/ssot/c-standard-library.md` and `.agents/ssot/c-name-docs.md` hold too: the text
lives in the module that imports the header; names a build may not declare take `optional`; functions and
function-like macros take the function layout with a `Cost:` section; everything else is prose ending with `See:`; a
POSIX name cites its POSIX.1-2024 page ("See: POSIX `bind`."); facts are checked against POSIX.1-2024, glibc 2.39 and
the Linux man pages; the text is original and follows WRITING.md; the `E…` codes stay `std::libc::errno`'s.

### Entries follow plans posix-hover-docs and posix-raw-hover-docs

Every rule this plan does not restate comes from plan posix-hover-docs, as implemented in
[lib/std/posix/unistd.cove](../lib/std/posix/unistd.cove), and from plan posix-raw-hover-docs, as implemented in
[lib/std/posix/wait.cove](../lib/std/posix/wait.cove), [fcntl.cove](../lib/std/posix/fcntl.cove) and
[dirent.cove](../lib/std/posix/dirent.cove).[^precedent] That covers:

- the order within a module (posix-hover-docs, "Order within a module"): types; tags, each followed by its members;
  functions; families and constants. POSIX's names come first, then the extras, each part alphabetical;
- families ("Families share one entry"): one entry where one sentence covers each name, or where the names are the
  values of one argument, a paragraph per name; a family never mixes POSIX's names with extras, nor classes;
- one entry per function;
- `Parameters:` names from POSIX's synopsis, or the Linux man page's for an extra; `Returns:` labels as POSIX spells the
  type; one label per name in a family;
- citations: "See: POSIX `getaddrinfo`.", "See: Linux `recvmmsg(2)`.", or "See: glibc's `bits/socket.h`." for a name
  with no man page;
- member entries: a member glibc declares as a field takes the member form, `[[doc(struct msghdr.msg_iov)]];`, in a
  `//` line or a block; a member that glibc defines as a macro, as `s6_addr` and `h_addr`, takes the name form;
- the module doc comment's first paragraph, worded as `unistd.cove`'s and `wait.cove`'s.

### Four modules, named by the header's last path segment

| Module | Header |
| --- | --- |
| `std::posix::socket` | `sys/socket.h` |
| `std::posix::in` | `netinet/in.h` |
| `std::posix::netdb` | `netdb.h` |
| `std::posix::inet` | `arpa/inet.h` |

The name is the header's last segment without `.h`, as `sys/stat.h` gives `std::posix::stat` and `sys/wait.h` gives
`std::posix::wait`. So a call reads `in::htons(port)` and `socket::bind(fd, address, size)`; a module name is looked up
only before `::`, so `socket::socket(…)` is the C function `socket`. A probe compiled `in::htons` and `socket::socket`
from source-root modules named `in` and `socket`.[^naming]

`netinet/tcp.h` gets no module: `std::net` does not use it, and the brief asks for it only if it does.

### Scope: what each header declares itself, as strict visibility keeps it

A name is in a module's scope when a module of the source root holding `import c "<header>";` and
`export c "<header>";` passes it on, under Cove's default flags or with `-D_GNU_SOURCE`, on x86-64, AArch64 or
RISC-V 64. That is the rule `test_vscode.sh` checks (posix-raw-hover-docs, "Scope"), with its exclusions: names starting
with `_` outside POSIX's families (here `_PATH_HOSTS` and its kin, `_SS_SIZE`), and members starting with `_`.

Measured on 2026-12-23 (Addendum A). AArch64 and RISC-V 64 declare the same names as x86-64, so no entry is
architecture-only.

| Module | In scope | Documented elsewhere already | New text here |
| --- | --- | --- | --- |
| socket | 197 names, 21 tags | `socklen_t` (unistd); `time_t` (libc::time); the tag `struct iovec` (mman) and its members (fcntl); `struct sockaddr_in` and `struct sockaddr_in6` (in, below) | 195 names, 18 tags, 22 members |
| in | 282 names, 17 tags | `uint8_t`, `uint16_t`, `uint32_t`, `uint64_t` (libc::stdint); `struct cmsghdr` (socket) | 278 names, 16 tags, 44 members |
| netdb | 127 names, 10 tags | `time_t`, `struct timespec` (libc::time); the `uint` types; `sigevent_t`, `sigev_notify_function`, `sigev_notify_attributes`, `struct sigevent`, `union sigval` and their members (signal); `IPPORT_RESERVED` (in, below) | 118 names, 7 tags, 31 members |
| inet | 14 names | none | 14 names |
| **Total** | | | **605 names, 41 tags, 97 members** |

`SOL_SOCKET` and the `SO_` options are not in `sys/socket.h`'s scope. Under Cove's default flags glibc takes them from
the kernel's `asm/socket.h` through `asm-generic/socket.h`, public headers of their own, so `std::posix::socket` passes
them on without Cove's text, as the precedent leaves `sys/select.h`'s `select` in `std::posix`'s modules. The guides
and the ssot say so (Known gaps); the report asks the user whether to document them.[^so-names]

### Homes: the owner rule of plan posix-raw-hover-docs

A second documentation of one name in a program is an error, so each name the new headers share has one home. The
owner rule decides, with the tie order extended by the new modules: unistd, stat, mman, signal, dirent, fcntl, spawn,
wait, socket, in, netdb, inet.

| Name | Declared by | Rule | Home |
| --- | --- | --- | --- |
| `struct sockaddr_in`, `struct sockaddr_in6` | `netinet/in.h` defines them in every build; `sys/socket.h` forward-declares them under `_GNU_SOURCE` only | 4: more builds | in |
| `struct sockaddr_un`, `struct sockaddr_at` and the eight other forward-declared tags | `sys/socket.h` itself, under `_GNU_SOURCE`, for its transparent union; their own headers have no Cove module | 4 | socket |
| `struct cmsghdr` | `bits/socket.h` ("use <sys/socket.h>"); `netinet/in.h` forward-declares it under `_GNU_SOURCE` | 3 | socket |
| `sa_family_t` | `bits/sockaddr.h` ("use <sys/socket.h>") | 3 | socket |
| `IPPORT_RESERVED` | `netinet/in.h` (an enumerator) and `netdb.h` (a macro), each itself, in every build | 4: a tie, in before netdb | in |
| `htonl`, `htons`, `ntohl`, `ntohs`, `INET_ADDRSTRLEN`, `struct in_addr` | `netinet/in.h` itself; `arpa/inet.h` includes `netinet/in.h`, a public header | 2 | in |
| `socklen_t` | `unistd.h` and `bits/socket.h` | 4: a tie, unistd first | unistd (stays) |

Every home already chosen stays. POSIX puts `htonl` and its kin on `<arpa/inet.h>`'s page; their entries cite it
("See: POSIX `htonl`.") from `in.cove`.

### POSIX's names, checked against POSIX.1-2024

Read on POSIX.1-2024's pages `<sys/socket.h>`, `<netinet/in.h>`, `<netdb.h>` and `<arpa/inet.h>` on 2026-12-23. A name
those pages list is a POSIX name; every other is an extra. Addendum A gives each name's side. Points the text must get
right:

| Name | POSIX.1-2024 | Entry |
| --- | --- | --- |
| `accept4`, `SOCK_CLOEXEC`, `SOCK_NONBLOCK`, `MSG_CMSG_CLOEXEC`, `MSG_NOSIGNAL`, `CMSG_SPACE`, `CMSG_LEN` | POSIX (`accept4`, the `SOCK_` flags and `CMSG_SPACE`/`CMSG_LEN` new in Issue 8) | POSIX entries; `accept4` is class G in glibc 2.39 |
| `CMSG_ALIGN` | not POSIX | an extra apart from the POSIX `CMSG_` family |
| `PF_INET` and the other 49 `PF_` names | not POSIX | extras |
| `inet_addr`, `inet_ntoa` | POSIX, obsolescent | the text says so and names `inet_pton` and `inet_ntop` |
| `gethostbyname`, `gethostbyaddr`, `h_errno`, `HOST_NOT_FOUND`, `NO_DATA`, `NO_RECOVERY`, `TRY_AGAIN` | removed in Issue 7 | extras; the text says POSIX removed them and names `getaddrinfo` |
| `sin_zero` of `struct sockaddr_in` | not POSIX | a member extra |
| `s6_addr` | POSIX's member of `struct in6_addr`; glibc defines it as a macro over a union | the name form, a POSIX entry |

POSIX's names that glibc 2.39 does not declare (`SOCK_CLOFORK`, `MSG_CMSG_CLOFORK`, `NI_NUMERICSCOPE`) are not in
scope: no statement can name them.

### Classes: plain and G

A name Cove's default flags declare on the three architectures is plain. Every other name in scope is declared only
with `-D_GNU_SOURCE`: class G of plan posix-hover-docs, whose entry is `optional` and ends, last before `See:`, with
"Cove's default flags leave it undeclared in glibc 2.39; adding `--cflag -D_GNU_SOURCE` declares it. Cove cannot tell
what another C library declares." There are 52 such names and 15 tags (Addendum A); no name needs LG, XG or ARCH.

### Families for the long runs of constants

The family rule applied to the long runs, so the implementer does not judge them anew:

| Entry | Names | Shape |
| --- | --- | --- |
| POSIX address families | `AF_INET AF_INET6 AF_UNIX AF_UNSPEC` | a paragraph each |
| Linux's other address families | the other 46 `AF_` names, `AF_FILE` and `AF_LOCAL` among them | a paragraph each, one sentence |
| protocol families | the 50 `PF_` names | one sentence covers each: the protocol family of the same name, equal to its `AF_` name on Linux, which `socket` takes either way |
| socket types | POSIX's 4 `SOCK_` types; then `SOCK_CLOEXEC SOCK_NONBLOCK`; then the extras `SOCK_DCCP SOCK_PACKET SOCK_RDM` | three entries, a paragraph each |
| message flags | POSIX's 9 `MSG_` flags; the 12 plain extras; `MSG_TRYHARD` (G) apart | a paragraph each |
| option levels | the 29 `SOL_` names of `sys/socket.h`; `SOL_IP SOL_IPV6 SOL_ICMPV6` in `in` | a paragraph each |
| `IPPROTO_` | POSIX's 6; the 30 extras | a paragraph each |
| `IP_` and `IPV6_` options | POSIX's 7 `IPV6_` options; the extras split into the options of level `IPPROTO_IP`, of `IPPROTO_IPV6`, the `IP_PMTUDISC_` and `IPV6_PMTUDISC_` values, and the `IPV6_RTHDR_` values | a paragraph each |
| `IN6_IS_ADDR_` | POSIX's 12 macros | one function-layout family, a sentence each, as `S_ISDIR` and its siblings |
| `IN_CLASSA` and the other function-like class tests | `IN_CLASSA IN_CLASSB IN_CLASSC IN_CLASSD IN_MULTICAST IN_EXPERIMENTAL IN_BADCLASS` | one function-layout family |
| the 10 forward-declared tags | `struct sockaddr_at` … `struct sockaddr_x25` | one entry, G: tags `sys/socket.h` names only for its transparent union, which their own headers define |
| `h_errno`'s codes | `HOST_NOT_FOUND NO_ADDRESS NO_DATA NO_RECOVERY TRY_AGAIN NETDB_INTERNAL NETDB_SUCCESS` | a paragraph each |
| `EAI_` | POSIX's 10; the 8 G extras | a paragraph each |
| `AI_`, `NI_` | POSIX's; the G extras; `NI_MAXHOST NI_MAXSERV` | a paragraph each |

Functions get one entry each, the `_r` functions of `netdb.h` included, whose parameters differ from their plain
twins'.

### `Returns:` of a macro whose call is an array

`CMSG_DATA(cmsg)` expands to the array member `cmsg->__cmsg_data`, so the index types a call `unsigned char[]`, while
POSIX gives its value as `unsigned char *`. Its label is `unsigned char *`, the type of the call's value after C's
conversion of an array (C23 6.3.2.1). The label check in `test_vscode.sh` applies the same conversion to a macro call's
type before comparing, in one place, `calledType`
([tests/project/test_vscode.sh:1967](../tests/project/test_vscode.sh#L1967)), so it holds for any later macro of this
kind.[^decay]

### `std::net` imports the modules and qualifies their functions

`net.cove` replaces its four `import c` lines with `import std::posix::socket;`, `import std::posix::in;`,
`import std::posix::netdb;` and `import std::posix::inet;`, and passes none of them on, as before. Its calls of the
modules' functions become qualified (`socket::bind`, `netdb::getaddrinfo`, `in::htons`, `inet::inet_pton`), as
`fs.cove` writes `fcntl::open` and `dirent::readdir`, following `docs/conventions.md` ("Import a module whole to qualify
its names"). Constants, types and tags stay unqualified, as in `fs.cove`. The two calls of `accept4` stay unqualified,
since under Cove's default flags they reach `net.cove`'s own declaration of it. The generated C is the same: the same
headers, the same calls.

The two std tests that import a socket header for themselves, `net_test.cove` and `error_test.cove`, import the module
instead.

### `Cost:` from strace

`Cost:` states what strace showed on glibc 2.39 (x86-64), as the precedent did. Addendum C gives the lines measured on
2026-12-23 and lists the functions still to measure. Where the cost depends on the system's name-service configuration,
as for `getaddrinfo` and the `get…by…` functions, the line names what glibc reads and that the configuration decides
the rest.

---

## Public API

Four modules, each of this shape (`socket.cove` shown; `in`, `netdb`, `inet` differ in their header, their module doc
comment and their entries):

```cove
// <license header, three lines>

/**
 * `sys/socket.h`, one POSIX header, for sockets: it passes on every name the header makes visible, such as `socket`,
 * `bind`, `accept`, `struct sockaddr` and the `AF_`, `SOCK_` and `MSG_` names. Cove documents each name; an entry says
 * which feature-test macros declare a name that Cove's default flags hide. …
 *
 * Example:
 * ```cove
 * …
 * ```
 *
 * See: [the std::posix guide](https://covelang.org/std/posix/),
 * [std::posix::socket](https://covelang.org/api/std/posix/socket/).
 */

import c "sys/socket.h";

// Importers get every name its header makes visible here.
export c "sys/socket.h";

/** … See: POSIX `<sys/socket.h>`. */
[[doc(sa_family_t)]];
…
```

The module doc comment's second sentence of `socket.cove` names what it does not document: "`SOL_SOCKET` and the `SO_`
options come with it from the kernel's `asm/socket.h`, whose text Cove does not give." The `Example:` blocks, each
under the 12 lines `gen_api.py` allows and built by `api/examples` with `-Werror`:

```cove
import std::posix::socket;

int connected_pair(int *fds) {
    return socket::socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, fds);
}
```

```cove
import std::posix::in;

bool is_loopback(const struct sockaddr_in6 *address) {
    return IN6_IS_ADDR_LOOPBACK(&address.sin6_addr) != 0;
}

in_port_t port_of(const struct sockaddr_in6 *address) {
    return in::ntohs(address.sin6_port);
}
```

```cove
import std::posix::netdb;

int first_family(const char *host) {
    struct addrinfo *found = nullptr;

    if (netdb::getaddrinfo(host, nullptr, nullptr, &found) != 0) {
        return -1;
    }
    defer netdb::freeaddrinfo(found);
    return found.ai_family;
}
```

```cove
import std::posix::inet;

bool is_ipv4_text(const char *text) {
    struct in_addr address = {};

    return inet::inet_pton(AF_INET, text, &address) == 1;
}
```

---

## Ordered Implementation Steps

Each module step ends with **the module checks**:

- `build/release/cove` exists in the worktree (`flock … make PROFILE=release` once, after `free -m` shows more than
  6 GB available).
- `python3 tools/docs/gen_api.py --doc-format build/release/cove std::posix::<module>` prints no fault, and the same
  with `--cflag -D_GNU_SOURCE` prints none.
- `build/release/cove check --index` of a scratch project whose `main.cove` imports the module, with and without
  `--cflag -D_GNU_SOURCE`, prints no diagnostic.

1. **Check the inventory.** Rebuild Addendum A by Verification's commands with this branch's compiler, over the nine
   builds. Each difference goes into the plan's Implementation Notes, with the treatment Scope and Homes give it.
   Check: the counts match Addendum A, or the notes explain each difference.
2. **Skeletons and the test changes.**
    - Create `lib/std/posix/socket.cove`, `in.cove`, `netdb.cove` and `inet.cove`: the license header, the module doc
      comment of Public API, the `import c` line, a blank line, the comment and `export c` line. No entries yet.
    - In `tests/project/test_vscode.sh`:
        - `calledType` ([:1967](../tests/project/test_vscode.sh#L1967)): for a macro, turn a trailing array type into a
          pointer before comparing: `type.slice(0, -' *'.length).replace(/\[\d*\]$/, ' *')`, with a comment naming
          C23 6.3.2.1.
        - `posixMacroCalls` ([:1974](../tests/project/test_vscode.sh#L1974)) gains:
          `[/^socket::CMSG_(ALIGN|LEN|SPACE)$/, { 1: 'c' }]`, `[/^socket::CMSG_DATA$/, { 1: 'cmsg' }]`,
          `[/^socket::CMSG_FIRSTHDR$/, { 1: '&message' }]`, `[/^socket::CMSG_NXTHDR$/, { 2: '&message, cmsg' }]`,
          `[/^in::IN6_/, { 1: '&a6', 2: '&a6, &a6' }]`, `[/^in::IN_/, { 1: 'c' }]` and
          `[/^in::(GROUP_FILTER|IP_MSFILTER)_SIZE$/, { 1: 'c' }]`.
        - The posix label call's locals ([:2025](../tests/project/test_vscode.sh#L2025)) gain
          `'struct msghdr message = {};'`, `'struct cmsghdr *cmsg = nullptr;'` and `'struct in6_addr a6 = {};'`.
    - Check: running `test_vscode.sh` alone (Verification) fails, naming the new modules' undocumented names. That
      list is the worklist for steps 3 to 6.
3. **socket.** Addendum A's socket list: `sa_family_t`; the tags with their members (`struct sockaddr`,
   `sockaddr_storage`, `msghdr`, `cmsghdr`, `linger` as POSIX; `struct osockaddr`; `struct ucred` and `struct mmsghdr`
   in class G; the ten forward-declared tags as one G entry); the 18 POSIX functions and `accept4` (G); the extras
   `isfdtype`, and `recvmmsg` and `sendmmsg` (G); the `CMSG_` families; then the constant families of the families
   table, `SCM_RIGHTS`, the `SHUT_` names and `SOMAXCONN`, then the extras. Check: the module checks.
4. **in.** Addendum A's in list: `in_addr_t`, `in_port_t`; the tags and members (`struct in_addr`, `sockaddr_in`,
   `sockaddr_in6`, `in6_addr` with no member entry, `ipv6_mreq` as POSIX; the other eleven, `in6_pktinfo` and
   `ip6_mtuinfo` in class G); `htonl htons ntohl ntohs` (one entry each); `bindresvport`, `bindresvport6`; the 23 G
   functions; `in6addr_any`, `in6addr_loopback`, `IN6ADDR_ANY_INIT`, `IN6ADDR_LOOPBACK_INIT`, `INET_ADDRSTRLEN`,
   `INET6_ADDRSTRLEN`, `s6_addr`, `IPPORT_RESERVED`; the macro families; the constant families. Check: the module
   checks.
5. **netdb.** Addendum A's netdb list: the POSIX tags with their members (`struct addrinfo`, `hostent`, `netent`,
   `protoent`, `servent`); `struct rpcent`; `struct gaicb` (G); the 22 POSIX functions; the 41 plain extra functions;
   the 4 G functions; `h_errno`, `h_addr`; the constant families. `IPPORT_RESERVED` gets no entry here (Homes). Check:
   the module checks.
6. **inet.** The 4 POSIX functions, then the 10 extras. Check: the module checks.
7. **Hover.** After the `posixrawhover` call ([:2075](../tests/project/test_vscode.sh#L2075)), add
   `checkHovers('posixnethover', lines, keys)` over the program of Expected Behaviour, with the keys `htons`,
   `inet_pton`, `getaddrinfo`, `AF_INET`, `SOCK_CLOEXEC`, `MSG_NOSIGNAL`, `INET_ADDRSTRLEN`, `struct sockaddr_in`,
   `struct sockaddr_in.sin_port`, `struct addrinfo` and `struct addrinfo.ai_family`. Check: `test_vscode.sh` alone
   passes.
8. **std::net and its tests.**
    - [lib/std/net.cove:42](../lib/std/net.cove#L42) to `:45`: replace the four `import c` lines with the four module
      imports, each with a comment naming what net uses, as now.
    - Qualify each call of a module function: `in::ntohs` (line 220), `inet::inet_ntop` (246, 256), `inet::inet_pton`
      (318, 346), `in::htons` (399, 456), `netdb::getaddrinfo` (436), `netdb::freeaddrinfo` (446), `socket::socket`
      (483), `socket::getsockname` (524), `socket::setsockopt` and `socket::bind` (578), `socket::listen` (579),
      `socket::connect` (655), `socket::send` (682), `socket::shutdown` (711), `socket::bind` (748), `socket::sendto`
      (772, 775), `socket::recvmsg` (803, 806). `accept4` (600, 604) stays unqualified.
    - Rewrite the comment at lines 29 to 31: net reaches C's socket calls through the four `std::posix` modules, which
      it passes on to no importer; the constructors are static functions, so no module-level name of net hides a C
      name; `accept4` is declared below where glibc hides it.
    - `tests/std/source/net_test.cove:16`: `import std::posix::socket;` with its comment; qualify `socket::socket`
      (line 320), `socket::bind` (326), `socket::getsockname` (330).
    - `tests/std/source/error_test.cove:15`: `import std::posix::netdb;`; qualify `netdb::gai_strerror` (lines 100,
      101).
    - Check: `grep -n 'import c' lib/std/net.cove` prints nothing; `cd tests/std && ../../build/release/cove test
      --filter net_test` and `--filter error_test` pass.
9. **Cost lines.** Measure with strace each function Addendum C leaves to measure, under `-D_GNU_SOURCE`, and set its
   line. Check: every `Cost:` of the four modules matches Addendum C or a measurement in the Implementation Notes.
10. **Originality and prose.** Compare each module's text, in runs of six words, with the installed man pages (sections
    2, 3 and 7), glibc's headers and POSIX.1-2024's four pages, and rewrite each run found. Split any sentence over 40
    words. Check: the runs found and rewritten go into the Implementation Notes.
11. **Guides, rationale, roadmap and decisions** (Documentation Impact). Check: `python3 tools/docs/prose_check.py
    docs/std/posix.md docs/std/net.md` lists no new paragraph over 150 words.
12. **Whole check.** `flock … make PROFILE=release api-docs`; `git status docs/api` shows the four new pages and
    `docs/api/README.md`, `docs/api/std/net.md` if a line of `net.cove` moved. Then, as the run's instructions allow,
    the guarded full `make test`; otherwise `test_vscode.sh` alone, `gen_api.py --check`, and `make test
    ONLY='api/* std* site'`.

---

## Files to Create / Modify / Delete

| Action | File |
| --- | --- |
| Create | `lib/std/posix/socket.cove` |
| Create | `lib/std/posix/in.cove` |
| Create | `lib/std/posix/netdb.cove` |
| Create | `lib/std/posix/inet.cove` |
| Modify | `lib/std/net.cove` |
| Modify | `tests/project/test_vscode.sh` |
| Modify | `tests/std/source/net_test.cove` |
| Modify | `tests/std/source/error_test.cove` |
| Create (generated) | `docs/api/std/posix/socket.md`, `in.md`, `netdb.md`, `inet.md` |
| Modify (generated) | `docs/api/README.md`, and any page `make api-docs` rewrites |
| Modify | `docs/std/posix.md` |
| Modify | `docs/std/net.md` |
| Modify | `docs/rationale/networking.md` |
| Modify | `ROADMAP.md` |
| Modify | `.agents/ssot/c-standard-library.md` |
| Modify | `.agents/ssot/std-net.md` |

---

## Expected Behaviour

The hover check's program, `posixnethover`:

```cove
import std::posix::socket;
import std::posix::in;
import std::posix::netdb;
import std::posix::inet;

int main() {
    struct sockaddr_in address = {};
    struct addrinfo *found = nullptr;
    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);

    address.sin_port = htons(8080);
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
    getaddrinfo("localhost", nullptr, nullptr, &found);
    return fd + found.ai_family + INET_ADDRSTRLEN + MSG_NOSIGNAL;
}
```

No key is `socket`: the check hovers the first line that holds the key's last word, which would be the import line.

| Build | Hover on, or does | Shows | How |
| --- | --- | --- | --- |
| default flags | `htons` | in's entry, citing POSIX `htonl` | hover check |
| default flags | `getaddrinfo` | netdb's entry, `Cost:` on its own line | hover check |
| default flags | `AF_INET` | the POSIX address families' entry, not the extras' | hover check |
| default flags | `address.sin_port` | the `struct sockaddr_in.sin_port` entry from in | hover check |
| default flags | `found.ai_family` | the `struct addrinfo.ai_family` entry | hover check |
| `-D_GNU_SOURCE` | `socket::accept4` | the POSIX entry with the G sentence | coverage check's `cdoc` line; manual hover |
| `-D_GNU_SOURCE` | `struct sockaddr_un` after `import std::posix::socket;` | the forward-declared tags' G entry | coverage check |
| default flags | `SO_REUSEADDR` after `import std::posix::socket;` | the kernel header's definition, no Cove text (the recorded gap) | manual |
| default flags | `IPPORT_RESERVED` with only `std::posix::netdb` loaded | the header's comment (the recorded gap) | manual |
| `-D_GNU_SOURCE` | label check of `CMSG_DATA` | passes with the label `unsigned char *` | `test_vscode.sh` |
| `-D_GNU_SOURCE` | label check of `bind`, whose parameter is a transparent union here | passes: `&bind`'s type is `int (int, __CONST_SOCKADDR_ARG, unsigned int) *`, its result `int` | `test_vscode.sh` |
| `make test` | `test_vscode.sh` with one new entry removed | fails, naming that entry's names | manual |
| `make test` | `CMSG_DATA` labelled `unsigned char[]` | fails: the probe cannot declare that label | manual |
| `make test` | `std debug`, the target runs | pass; `net.cove` compiles through the modules on x86-64, AArch64 and RISC-V 64 | `tests/run.sh` |
| `cove build --cflag -D_GNU_SOURCE` | a program importing `std::net` | still fails with `cannot convert 'struct sockaddr *' to '__SOCKADDR_ARG'`, the recorded gap | manual |

---

## Verification

- Inventory (step 1). For each build (default flags, `-D_GNU_SOURCE`, `-D_XOPEN_SOURCE=700`, `-D_LARGEFILE64_SOURCE`
  and `-U_DEFAULT_SOURCE` on x86-64; default and `-D_GNU_SOURCE` with `--cflag --target=aarch64-linux-gnu` and
  `--target=riscv64-linux-gnu`), in a scratch project with `hsocket.cove`, `hin.cove`, `hnetdb.cove` and `hinet.cove`,
  each holding `import c "<header>";` and `export c "<header>";`, and a `main.cove` that imports them:

    ```sh
    build/release/cove check --index [flags] > index.txt
    awk -F'\t' '$1=="export" && $3 !~ /^_/ {print $2, $3, $4, $5}' index.txt | sort -u
    awk -F'\t' '$1=="tag" && $4 !~ /^_/ {print $2, $3, $4, $5}' index.txt | sort -u
    ```

    Members come from a `main.cove` that dots a pointer to each type and tag (`member` lines, the container in field
    11). The documented names come from the `[[doc(…)]]` lists of `lib/std/libc/` and `lib/std/posix/`, read across
    wrapped lines.
- `test_vscode.sh` alone, as `check_project` in `tests/run.sh` runs it: copy `tests/project/fixture/` to a scratch
  directory, then from there `flock … env COVE=<worktree>/build/release/cove bash -e
  <worktree>/tests/project/test_vscode.sh`.
- Layout: `gen_api.py --doc-format build/release/cove std::posix`, with and without `--cflag -D_GNU_SOURCE`, prints no
  fault.
- Size, against the branch's base `753dbe3c`:

    ```sh
    wc -l lib/std/posix/{socket,in,netdb,inet}.cove
    cat lib/std/posix/{socket,in,netdb,inet}.cove | grep -c '^\[\[doc\|^      '
    git diff 753dbe3c --stat -- lib/std/net.cove tests/std/source/
    git diff 753dbe3c -- tests/project/test_vscode.sh | grep '^[+-]' | grep -v '^+++\|^---' \
        | grep -vE '^[+-]\s*($|//)' | wc -l
    ```

    The first gives the total (at most 5,100), the second the statement lines (at most 480), the third net's and the
    tests' lines, the fourth the test lines (at most 25).

---

## Documentation Impact

- **`docs/std/posix.md`:** four rows in the table, in its alphabetical order. In the paragraph after it: the homes of
  this plan (`struct sockaddr_in` and `IPPORT_RESERVED` in `in`; `htonl` and its kin in `in`, though POSIX lists them
  under `arpa/inet.h`; `socklen_t` stays in `unistd`), and that `sys/socket.h` brings `SOL_SOCKET` and the `SO_`
  options from the kernel's `asm/socket.h`, which keep the header's text.
- **`docs/std/net.md`, "C names" (lines 227 to 231):** `std::net` imports the four `std::posix` modules and passes none
  on; a program imports the module it needs (`import std::posix::socket;`) and calls the C function on `s.raw()`;
  `TCP_NODELAY` still needs `import c "netinet/tcp.h";`, which has no module. Drop "A `std::posix` module for these
  headers is to come."
- **`docs/rationale/networking.md`:** remove the not-chosen bullet at lines 69 and 70, which this plan makes false.
- **`ROADMAP.md`:** line 5, `std::posix`'s examples name the socket headers; the `std::net` row (line 112) adds "the
  raw names through `std::posix::socket`, `in`, `netdb` and `inet` (`plans/implemented/posix-net-headers.md`)".
- **`.agents/ssot/c-standard-library.md`:** under Plan choices, a bullet for this plan: the four modules and their
  names, the scope and its counts, the homes with the extended tie order, the families of the long runs, and the label
  of a macro whose call is an array. Under Known gaps: `SOL_SOCKET` and the `SO_` options (and `asm/sockios.h`'s
  `SIOC…` names) come from the kernel's headers without Cove's text; `netinet/tcp.h` has no module; a program that
  loads `std::posix::netdb` or `inet` without `in` sees the header's comment for `in`'s names.
- **`.agents/ssot/std-net.md`:** the plan choice "`net.cove` imports the four headers itself" becomes "imports the four
  `std::posix` modules, passes none on, and qualifies their functions"; remove Known gap 2.
- **`docs/api/`:** regenerated by `make api-docs`.
- No spec, tour, README, `docs/from-c.md` or `docs/conventions.md` change: no language feature changes, and the
  conventions' "C names" section covers doc statements.

---

## Potential Challenges

- **Long families.** The 46 extra address families and the `IP_` and `IPV6_` options each take a paragraph per name;
  write one sentence per name, from the Linux man pages `address_families(7)`, `ip(7)` and `ipv6(7)`.
- **Facts that hold only on Linux.** `SOMAXCONN`'s value, `listen`'s silent cap at `net.core.somaxconn`, `AF_LOCAL`
  being `AF_UNIX`, `MSG_NOSIGNAL`'s effect: an entry citing POSIX states POSIX's facts, and a Linux- or glibc-only
  fact names Linux or glibc (posix-raw-hover-docs, audit round 1).
- **`gethostbyname` and its kin set `h_errno`, not `errno`,** and the `get…by…` functions return pointers into static
  memory; each entry says so, and each `_r` twin says what it writes instead.
- **`inet_ntoa` returns a static buffer** that the next call overwrites; its entry says so beside its obsolescence.
- **A newer glibc declares `SOCK_CLOFORK` or `NI_NUMERICSCOPE`.** The coverage check then fails, naming them, which is
  the intended prompt.
- **ROADMAP's decided "umbrella headers" change** (line 300) would make same-directory files private, so `sys/socket.h`
  would also make `sys/types.h`'s names visible in the source root. They are documented in `std::libc` and `unistd`, so
  the coverage check still passes; that plan rechecks it.

---

## Critical Files

- `plans/implemented/posix-hover-docs.md` ("Names a build may not declare", "Families share one entry", "Tags and
  members", "Order within a module") and `plans/implemented/posix-raw-hover-docs.md` (Scope, Homes, Implementation
  Notes): the precedent for every entry.
- [lib/std/posix/wait.cove](../lib/std/posix/wait.cove), [fcntl.cove](../lib/std/posix/fcntl.cove) and
  [dirent.cove](../lib/std/posix/dirent.cove): entries of each form, G sentences, member entries.
- [tests/project/test_vscode.sh:1822](../tests/project/test_vscode.sh#L1822) to
  [:2081](../tests/project/test_vscode.sh#L2081): the module list read from `lib/std/posix/`, the coverage, label and
  hover checks.
- [lib/std/net.cove](../lib/std/net.cove) and [lib/std/fs.cove:39](../lib/std/fs.cove#L39): the imports to replace,
  and the precedent for qualified calls.
- [docs/conventions.md:481](../docs/conventions.md#L481): C names; [WRITING.md](../WRITING.md).
- [.agents/ssot/c-standard-library.md](../.agents/ssot/c-standard-library.md),
  [.agents/ssot/c-name-docs.md](../.agents/ssot/c-name-docs.md), [.agents/ssot/std-net.md](../.agents/ssot/std-net.md).
- POSIX.1-2024's pages `<sys/socket.h>`, `<netinet/in.h>`, `<netdb.h>`, `<arpa/inet.h>` and each function's page
  (`https://pubs.opengroup.org/onlinepubs/9799919799/`), the man pages and `/usr/include`: facts only, never wording.

---

## Non-Goals

- `SOL_SOCKET`, the `SO_` options and `asm/sockios.h`'s names, which `sys/socket.h` takes from the kernel's headers
  (the report's question).
- `netinet/tcp.h` (`TCP_NODELAY` and its kin), which `std::net` does not use.
- POSIX.1-2024's names that glibc 2.39 does not declare.
- glibc's `_PATH_` macros of `netdb.h` and the other `_` names outside POSIX's families.
- Text in a program that does not load a name's home module.
- The transparent-union gap under `-D_GNU_SOURCE` (plan `transparent-union-parameters`).
- A facade over these headers beyond `std::net`'s.

---

## Addendum A: The inventory

Measured on 2026-12-23 with glibc 2.39 and clang 20, by Verification's commands, with the release cove of branch
`feature/std-net`, after Scope's exclusions and the homes. "Plain" means declared under Cove's default flags on x86-64,
AArch64 and RISC-V 64; "G" means declared only with `-D_GNU_SOURCE`.

### `std::posix::socket`

- POSIX, plain (48 names; 5 tags, 15 members): `sa_family_t accept bind connect getpeername getsockname getsockopt
  listen recv recvfrom recvmsg send sendmsg sendto setsockopt shutdown sockatmark socket socketpair CMSG_DATA
  CMSG_FIRSTHDR CMSG_LEN CMSG_NXTHDR CMSG_SPACE AF_INET AF_INET6 AF_UNIX AF_UNSPEC SOCK_DGRAM SOCK_RAW SOCK_SEQPACKET
  SOCK_STREAM SOCK_CLOEXEC SOCK_NONBLOCK MSG_CMSG_CLOEXEC MSG_CTRUNC MSG_DONTROUTE MSG_EOR MSG_NOSIGNAL MSG_OOB
  MSG_PEEK MSG_TRUNC MSG_WAITALL SCM_RIGHTS SHUT_RD SHUT_RDWR SHUT_WR SOMAXCONN`; `struct sockaddr` with `sa_family
  sa_data`; `struct sockaddr_storage` with `ss_family`; `struct msghdr` with `msg_name msg_namelen msg_iov msg_iovlen
  msg_control msg_controllen msg_flags`; `struct cmsghdr` with `cmsg_len cmsg_level cmsg_type`; `struct linger` with
  `l_onoff l_linger`
- POSIX, G (1): `accept4`
- Extra, plain (140 names; a tag, 2 members): `isfdtype CMSG_ALIGN SOCK_DCCP SOCK_PACKET SOCK_RDM MSG_BATCH
  MSG_CONFIRM MSG_DONTWAIT MSG_ERRQUEUE MSG_FASTOPEN MSG_FIN MSG_MORE MSG_PROXY MSG_RST MSG_SYN MSG_WAITFORONE
  MSG_ZEROCOPY`; the 46 `AF_` names `AF_ALG AF_APPLETALK AF_ASH AF_ATMPVC AF_ATMSVC AF_AX25 AF_BLUETOOTH AF_BRIDGE
  AF_CAIF AF_CAN AF_DECnet AF_ECONET AF_FILE AF_IB AF_IEEE802154 AF_IPX AF_IRDA AF_ISDN AF_IUCV AF_KCM AF_KEY AF_LLC
  AF_LOCAL AF_MAX AF_MCTP AF_MPLS AF_NETBEUI AF_NETLINK AF_NETROM AF_NFC AF_PACKET AF_PHONET AF_PPPOX AF_QIPCRTR AF_RDS
  AF_ROSE AF_ROUTE AF_RXRPC AF_SECURITY AF_SMC AF_SNA AF_TIPC AF_VSOCK AF_WANPIPE AF_X25 AF_XDP`; the 50 `PF_` names,
  one for each `AF_` name above and `PF_INET PF_INET6 PF_UNIX PF_UNSPEC`; the 29 `SOL_` names `SOL_AAL SOL_ALG SOL_ATM
  SOL_BLUETOOTH SOL_CAIF SOL_DCCP SOL_DECNET SOL_IRDA SOL_IUCV SOL_KCM SOL_LLC SOL_MCTP SOL_MPTCP SOL_NETBEUI
  SOL_NETLINK SOL_NFC SOL_PACKET SOL_PNPIPE SOL_PPPOL2TP SOL_RAW SOL_RDS SOL_RXRPC SOL_SMC SOL_TIPC SOL_TLS SOL_X25
  SOL_XDP`; `struct osockaddr` with `sa_family sa_data`
- Extra, G (6 names; 12 tags, 5 members): `recvmmsg sendmmsg MSG_TRYHARD SCM_CREDENTIALS SCM_PIDFD SCM_SECURITY`;
  `struct ucred` with `pid uid gid`; `struct mmsghdr` with `msg_hdr msg_len`; the forward-declared `struct sockaddr_at
  sockaddr_ax25 sockaddr_dl sockaddr_eon sockaddr_inarp sockaddr_ipx sockaddr_iso sockaddr_ns sockaddr_un
  sockaddr_x25`
- Documented elsewhere: `socklen_t` (unistd), `time_t` (libc::time), `struct iovec` (mman, members in fcntl),
  `struct sockaddr_in`, `struct sockaddr_in6` (in).

### `std::posix::in`

- POSIX, plain (41 names; 5 tags, 11 members): `in_addr_t in_port_t htonl htons ntohl ntohs in6addr_any
  in6addr_loopback IN6ADDR_ANY_INIT IN6ADDR_LOOPBACK_INIT INET_ADDRSTRLEN INET6_ADDRSTRLEN s6_addr IPPORT_RESERVED
  IN6_IS_ADDR_UNSPECIFIED IN6_IS_ADDR_LOOPBACK IN6_IS_ADDR_MULTICAST IN6_IS_ADDR_LINKLOCAL IN6_IS_ADDR_SITELOCAL
  IN6_IS_ADDR_V4MAPPED IN6_IS_ADDR_V4COMPAT IN6_IS_ADDR_MC_NODELOCAL IN6_IS_ADDR_MC_LINKLOCAL IN6_IS_ADDR_MC_SITELOCAL
  IN6_IS_ADDR_MC_ORGLOCAL IN6_IS_ADDR_MC_GLOBAL IPPROTO_IP IPPROTO_IPV6 IPPROTO_ICMP IPPROTO_RAW IPPROTO_TCP IPPROTO_UDP
  INADDR_ANY INADDR_BROADCAST IPV6_JOIN_GROUP IPV6_LEAVE_GROUP IPV6_MULTICAST_HOPS IPV6_MULTICAST_IF IPV6_MULTICAST_LOOP
  IPV6_UNICAST_HOPS IPV6_V6ONLY`; `struct in_addr` with `s_addr`; `struct sockaddr_in` with `sin_family sin_port
  sin_addr`; `struct in6_addr` (its members start with `_`); `struct sockaddr_in6` with `sin6_family sin6_port
  sin6_flowinfo sin6_addr sin6_scope_id`; `struct ipv6_mreq` with `ipv6mr_multiaddr ipv6mr_interface`
- Extra, plain (214 names; 9 tags, 29 members, `sin_zero` among them): `bindresvport bindresvport6 s6_addr16 s6_addr32 IN6_ARE_ADDR_EQUAL
  IN_CLASSA IN_CLASSB IN_CLASSC IN_CLASSD IN_MULTICAST IN_EXPERIMENTAL IN_BADCLASS GROUP_FILTER_SIZE IP_MSFILTER_SIZE`;
  the class constants `IN_CLASSA_HOST IN_CLASSA_MAX IN_CLASSA_NET IN_CLASSA_NSHIFT IN_CLASSB_HOST IN_CLASSB_MAX
  IN_CLASSB_NET IN_CLASSB_NSHIFT IN_CLASSC_HOST IN_CLASSC_NET IN_CLASSC_NSHIFT IN_LOOPBACKNET`; `INADDR_ALLHOSTS_GROUP
  INADDR_ALLRTRS_GROUP INADDR_ALLSNOOPERS_GROUP INADDR_DUMMY INADDR_LOOPBACK INADDR_MAX_LOCAL_GROUP INADDR_NONE
  INADDR_UNSPEC_GROUP`; the 25 `IPPORT_` names other than `IPPORT_RESERVED`; the 30 `IPPROTO_` extras (`IPPROTO_AH`
  … `IPPROTO_UDPLITE`, `IPPROTO_MAX`); the 60 `IPV6_` extras, `IPV6_PMTUDISC_` and `IPV6_RTHDR_` values among them;
  the 52 `IP_` names other than `IP_MSFILTER_SIZE`, `IP_PMTUDISC_` values and `IP_DEFAULT_MULTICAST_LOOP IP_DEFAULT_MULTICAST_TTL
  IP_MAX_MEMBERSHIPS` among them; `MCAST_BLOCK_SOURCE MCAST_EXCLUDE MCAST_INCLUDE MCAST_JOIN_GROUP
  MCAST_JOIN_SOURCE_GROUP MCAST_LEAVE_GROUP MCAST_LEAVE_SOURCE_GROUP MCAST_MSFILTER MCAST_UNBLOCK_SOURCE`; `SCM_SRCRT
  SOL_IP SOL_IPV6 SOL_ICMPV6`; `sin_zero` of `struct sockaddr_in`; the tags `struct group_filter` (`gf_interface
  gf_group gf_fmode gf_numsrc gf_slist`), `group_req` (`gr_interface gr_group`), `group_source_req` (`gsr_interface
  gsr_group gsr_source`), `in_pktinfo` (`ipi_ifindex ipi_spec_dst ipi_addr`), `ip_mreq` (`imr_multiaddr
  imr_interface`), `ip_mreq_source` (`imr_multiaddr imr_interface imr_sourceaddr`), `ip_mreqn` (`imr_multiaddr
  imr_address imr_ifindex`), `ip_msfilter` (`imsf_multiaddr imsf_interface imsf_fmode imsf_numsrc imsf_slist`),
  `ip_opts` (`ip_dst ip_opts`)
- Extra, G (23 names; 2 tags, 4 members): `getipv4sourcefilter setipv4sourcefilter getsourcefilter setsourcefilter
  inet6_opt_append inet6_opt_find inet6_opt_finish inet6_opt_get_val inet6_opt_init inet6_opt_next inet6_opt_set_val
  inet6_option_alloc inet6_option_append inet6_option_find inet6_option_init inet6_option_next inet6_option_space
  inet6_rth_add inet6_rth_getaddr inet6_rth_init inet6_rth_reverse inet6_rth_segments inet6_rth_space`;
  `struct in6_pktinfo` (`ipi6_addr ipi6_ifindex`), `struct ip6_mtuinfo` (`ip6m_addr ip6m_mtu`)
- Documented elsewhere: `uint8_t uint16_t uint32_t uint64_t` (libc::stdint); `struct cmsghdr` (socket).

### `std::posix::netdb`

- POSIX, plain (44 names; 5 tags, 24 members): `endhostent endnetent endprotoent endservent freeaddrinfo gai_strerror
  getaddrinfo gethostent getnameinfo getnetbyaddr getnetbyname getnetent getprotobyname getprotobynumber getprotoent
  getservbyname getservbyport getservent sethostent setnetent setprotoent setservent AI_PASSIVE AI_CANONNAME
  AI_NUMERICHOST AI_NUMERICSERV AI_V4MAPPED AI_ALL AI_ADDRCONFIG NI_NOFQDN NI_NUMERICHOST NI_NAMEREQD NI_NUMERICSERV
  NI_DGRAM EAI_AGAIN EAI_BADFLAGS EAI_FAIL EAI_FAMILY EAI_MEMORY EAI_NONAME EAI_SERVICE EAI_SOCKTYPE EAI_SYSTEM
  EAI_OVERFLOW`; `struct addrinfo` with `ai_flags ai_family ai_socktype ai_protocol ai_addrlen ai_addr ai_canonname
  ai_next`; `struct hostent` with `h_name h_aliases h_addrtype h_length h_addr_list`; `struct netent` with `n_name
  n_aliases n_addrtype n_net`; `struct protoent` with `p_name p_aliases p_proto`; `struct servent` with `s_name
  s_aliases s_port s_proto`
- Extra, plain (52 names; a tag, 3 members): `gethostbyaddr gethostbyaddr_r gethostbyname gethostbyname_r
  gethostbyname2 gethostbyname2_r gethostent_r getnetbyaddr_r getnetbyname_r getnetent_r getprotobyname_r
  getprotobynumber_r getprotoent_r getservbyname_r getservbyport_r getservent_r setnetgrent getnetgrent getnetgrent_r
  endnetgrent innetgr setrpcent getrpcent getrpcent_r endrpcent getrpcbyname getrpcbyname_r getrpcbynumber
  getrpcbynumber_r rcmd rcmd_af rexec rexec_af rresvport rresvport_af ruserok ruserok_af iruserok iruserok_af herror
  hstrerror h_errno h_addr HOST_NOT_FOUND NO_ADDRESS NO_DATA NO_RECOVERY TRY_AGAIN NETDB_INTERNAL NETDB_SUCCESS
  NI_MAXHOST NI_MAXSERV`; `struct rpcent` (from `rpc/netdb.h`, which glibc includes as a private file) with `r_name
  r_aliases r_number`
- Extra, G (22 names; a tag, 4 members): `getaddrinfo_a gai_cancel gai_error gai_suspend GAI_WAIT GAI_NOWAIT AI_IDN
  AI_CANONIDN AI_IDN_ALLOW_UNASSIGNED AI_IDN_USE_STD3_ASCII_RULES NI_IDN NI_IDN_ALLOW_UNASSIGNED
  NI_IDN_USE_STD3_ASCII_RULES EAI_ADDRFAMILY EAI_NODATA EAI_INPROGRESS EAI_CANCELED EAI_NOTCANCELED EAI_ALLDONE EAI_INTR
  EAI_IDN_ENCODE SCOPE_DELIMITER`; `struct gaicb` with `ar_name ar_service ar_request ar_result`
- Documented elsewhere: `IPPORT_RESERVED` (in); `time_t`, `struct timespec` (libc::time); `uint8_t uint16_t uint32_t
  uint64_t` (libc::stdint); `sigevent_t sigev_notify_function sigev_notify_attributes`, `struct sigevent`,
  `union sigval` and their members (signal).

### `std::posix::inet`

- POSIX, plain (4): `inet_addr inet_ntoa inet_ntop inet_pton` (`inet_addr` and `inet_ntoa` obsolescent)
- Extra, plain (10): `inet_aton inet_lnaof inet_makeaddr inet_net_ntop inet_net_pton inet_neta inet_netof
  inet_network inet_nsap_addr inet_nsap_ntoa`

---

## Addendum B: The estimate per module

| Module | Function entries | Macro families | Other entries | Lines with blank lines, about | Statement lines, about |
| --- | --- | --- | --- | --- | --- |
| socket | 22 | 2 (`CMSG_`) | 16 families and constants, 18 tags, 22 members | 980 | 95 |
| in | 29 | 4 (`IN6_IS_ADDR_`, `IN6_ARE_ADDR_EQUAL`, the class tests, the size macros) | 25 families and constants, 16 tags, 44 members | 1,490 | 135 |
| netdb | 67 | none | 14 families and constants, 7 tags, 31 members | 1,500 | 130 |
| inet | 14 | none | none | 280 | 15 |
| **Total** | **132** | **6** | | **about 4,250** | **about 375** |

A function entry runs about 18 lines with its `Cost:` and the blank line after it, as in the precedent's modules; a
family runs about two lines per name; a member entry is a `//` line where its text fits.

---

## Addendum C: `Cost:` lines

Measured with strace on glibc 2.39, x86-64, on 2026-12-23, over a C program built with `-D_GNU_SOURCE`:

| Functions | `Cost:` |
| --- | --- |
| `socket socketpair bind listen connect accept accept4 shutdown getsockname getpeername getsockopt setsockopt recvmsg sendmsg recvmmsg sendmmsg sendto recvfrom` | One system call of the same name; `accept`, `accept4`, `connect` and the receives may wait. |
| `send` | One system call, `sendto`. |
| `recv` | One system call, `recvfrom`. |
| `sockatmark` | One system call, `ioctl` (`SIOCATMARK`). |
| `isfdtype` | One system call, `fstat`. |
| `htonl htons ntohl ntohs` | No system call: a byte swap on a little-endian target, which the C compiler inlines when optimizing. |
| the `CMSG_`, `IN6_IS_ADDR_` and `IN_CLASS…` macros, `IN6_ARE_ADDR_EQUAL`, the size macros | No call: a few operations, which the C compiler inlines. |
| `inet_pton inet_ntop inet_aton inet_ntoa inet_addr` | No system call. |
| `getnameinfo` with `NI_NUMERICHOST` alone, `gai_strerror` | No system call. |
| `getaddrinfo` with `AI_NUMERICHOST` | No system call; one allocation for the list. |
| `getaddrinfo` of a name | glibc reads the name service's configuration and the sources it names, such as `/etc/nsswitch.conf`, `/etc/hosts` and `/etc/gai.conf`, and may query DNS servers over the network; with `AI_ADDRCONFIG`, which glibc assumes when `hints` is null, it also asks the kernel over a netlink socket which address families are configured; one allocation per address. A later call reads less. |
| `freeaddrinfo` | No system call; frees the list. |
| `gethostbyname` (after an earlier lookup) | Reads `/etc/hosts` again through the name service: `newfstatat`, `openat`, `fstat`, `lseek`, `read`, `close`. |
| `getservbyname getprotobyname` (first call) | Reads `/etc/nsswitch.conf`, tries `nscd`, and loads the NSS modules the configuration names, then reads `/etc/services` or `/etc/protocols`; later calls read only the file. |

Still to measure in step 9: `getnameinfo` with a name lookup, `gethostbyaddr` and the other `_r` functions,
`getaddrinfo_a gai_suspend gai_error gai_cancel`, the netgroup functions, the `rcmd` family, the `getrpc…`
functions, `bindresvport`, the `inet6_` functions, the source-filter functions and the remaining `inet_` extras.

---

## Notes

[^precedent]: The search for precedent found one kind of module for a POSIX header's raw names: the eight modules of
    `lib/std/posix/`, one header each, `import c` and `export c` and doc statements, no Cove code. Plans
    posix-hover-docs and posix-raw-hover-docs set their rules, and `test_vscode.sh` checks every module of the
    directory under both flag sets since posix-raw-hover-docs. The four new modules are the same kind, so no new
    pattern is needed; the one change to the check, the array conversion in `calledType`, follows from a macro kind no
    earlier header had.

[^cost]: Doc statements produce no C: `cove build` writes the same C for `net.cove` as before, with the same headers.
    Measured on 2026-12-23 with a release cove: `cove check` of a program importing `std::posix::unistd`, `signal`,
    `fcntl` and `stat` (6,849 lines, nearly all doc comments) took 0.04 s and 91.0 MB, against 0.03 to 0.04 s and
    90.4 MB for the same program importing the four headers directly, five runs each, warm header cache. The four new
    modules add about 4,250 lines to every program that loads `std::net`, the same order.

[^naming]: `std::posix::netinet_in` was considered, since `in` is a short word. The existing modules all take the last
    segment (`sys/stat.h` gives `stat`, not `sys_stat`), and the guide states that rule, so a reader finds a header's
    module without a table. `in` is no Cove or C keyword, and the lexer's keyword table (`src/lex/words.h`) has no
    plan for one.

[^so-names]: POSIX.1-2024's `<sys/socket.h>` lists `SOL_SOCKET` and 18 `SO_` options. glibc 2.39's `bits/socket.h`
    includes `asm/socket.h` under `__USE_MISC`, which Cove's `-D_DEFAULT_SOURCE` sets, and only otherwise defines a
    POSIX subset in its private `bits/socket-constants.h`. `asm/socket.h` holds only `#include <asm-generic/socket.h>`,
    which declares about 85 names (`SO_REUSEPORT`, `SO_BINDTODEVICE`, the timestamp options among them) and includes
    `asm/sockios.h` (9 `SIOC…` and `FIO…` names). A probe of a source-root module importing `asm/socket.h` made no
    name visible, since `asm-generic/socket.h` is not one of its private files. Documenting them would need a second
    `import c "asm-generic/socket.h";` line in `socket.cove`, the test's map reading every `import c` line of a module
    instead of asserting one, about 85 more entries (about 600 lines), and a tie to the kernel's generic layout, which
    x86-64, AArch64 and RISC-V 64 share and some other Linux architectures do not. The plan follows the recorded gap
    instead and asks the user.

[^decay]: Hover's "Type of this call" for `CMSG_DATA` still shows `unsigned char[]`, the type of the expansion, which
    is exact. The label describes the value a caller gets, which C converts to a pointer in every use but `sizeof`,
    `typeof` and `&`. The alternative, a label of `unsigned char[]`, cannot be checked: the probe would declare
    `unsigned char[] *q`, which is no C.

---

## Implementation Notes

- **Inventory (step 1).** Rebuilt over the nine builds with this branch's release cove: socket 197 names and 21 tags,
  in 282 and 17, netdb 127 and 10, inet 14, with 97 undocumented members under `-D_GNU_SOURCE`, as Addendum A gives.
  AArch64 and RISC-V 64 match x86-64; `-D_XOPEN_SOURCE=700`, `-D_LARGEFILE64_SOURCE` and `-U_DEFAULT_SOURCE` add no
  name. One difference: under Cove's default flags (and the three builds without `_GNU_SOURCE`), `struct iovec` and
  its members `iov_base` and `iov_len` come through `sys/socket.h` with no text, since `std::posix::mman`'s tag entry
  and `std::posix::fcntl`'s member entry are `optional` and their headers declare `struct iovec` only under
  `-D_GNU_SOURCE`. Addendum A counted them as documented elsewhere from the `-D_GNU_SOURCE` build alone.
- **`struct iovec` moved to `socket` (deviation; pending user review).** The plan said every earlier home stays; that
  would leave the coverage check failing under default flags and hover on `msg_iov`'s elements without Cove's text.
  The owner rule's step 4 (the header that declares it under the most builds) gives `sys/socket.h`, which includes
  `bits/types/struct_iovec.h` in every build, against `sys/mman.h` and `fcntl.h` under `-D_GNU_SOURCE` only. So the
  tag and its two members now have plain entries in `socket.cove`, citing POSIX `<sys/uio.h>`, and mman's and fcntl's
  optional entries are removed; the ssot's plan choice says so. A program that imports `mman` or `fcntl` without
  `socket` sees glibc's comment for `struct iovec`, as for any shared name whose home it does not load.
- **Families as written.** `sys/socket.h` declares 27 `SOL_` names, not 29 (the plan's list has 27). The `CMSG_`
  macros take separate entries for `CMSG_DATA`, `CMSG_FIRSTHDR` and `CMSG_NXTHDR`, one for `CMSG_SPACE` and
  `CMSG_LEN`, and `CMSG_ALIGN` apart, since one family entry must give every name the same parameters. The G members
  of `struct in6_pktinfo`, `struct ip6_mtuinfo`, `struct ucred` and `struct mmsghdr` share an entry per tag, as
  `struct dirent64`'s do. Inside the long option families of `in`, names are alphabetical; the extra `AF_` and `PF_`
  names follow the header's numeric order.
- **Facts the plan did not foresee.**
    - `bindresvport6`: glibc 2.39 declares it, but `libc.so.6` defines no such symbol on x86-64, AArch64 or RISC-V
      64, so a call fails to link; its entry says so.
    - `SCM_SRCRT`: glibc defines it as `IPV6_RXSRCRT`, which no header defines, so a use fails to compile; its entry
      says so.
    - `inet_net_ntop`, `inet_net_pton` and `inet_neta` live in `libresolv.so.2`, not `libc.so.6`; their entries say
      that a program calling them links it (`libs = ["resolv"]`). `inet.cove` links nothing, so `std::net` does not
      pull `libresolv` in.
    - `IPPORT_RESERVED`: POSIX defines it in `<netdb.h>` as the highest reserved port; glibc and Linux reserve the
      ports below it. The entry, in `in`, states both and cites POSIX `<netdb.h>`.
    - The `inet6_` and source-filter functions have no installed Linux man page; they cite glibc's `netinet/in.h` and
      name RFC 3542 or 3678.
- **Cost lines measured in step 9** (strace, glibc 2.39, x86-64, `-D_GNU_SOURCE`), where they add to Addendum C:
    - `bindresvport`: one `bind` per port tried, the first call of a process adding a `getpid`; glibc holds a lock.
      The source-filter functions: one `getsockopt` or `setsockopt` each (`IP_MSFILTER`, `MCAST_MSFILTER`). The
      `inet6_` functions and every `arpa/inet.h` function: no system call.
    - `getprotobyname` and the other `getproto…` functions do not try `nscd`, unlike Addendum C's line; they read
      `/etc/nsswitch.conf`, load its modules, then `/etc/protocols`. The `getrpc…` functions likewise, with
      `/etc/rpc`.
    - The host lookups (`gethostbyname`, `gethostbyaddr`, `gethostbyname2`, their `_r` twins, `gethostent`, and
      `getnameinfo` with a name lookup): the first call reads `/etc/host.conf`, `/etc/resolv.conf` and
      `/etc/nsswitch.conf` and tries `nscd`, then reads `/etc/hosts`; later calls read `/etc/hosts` again.
      `getnameinfo` without `NI_NUMERICSERV` also reads `/etc/services`. The `getnet…` functions read
      `/etc/networks`.
    - The netgroup functions try `nscd`, then load the netgroup modules; `herror` makes one `writev`; `rresvport` a
      `socket` and a `bind` per port tried; `rcmd` and `rexec` a host lookup, then a socket and `connect` (`rexec`
      reads `~/.netrc` first); `ruserok` and `iruserok` read `/etc/hosts.equiv` and look up the user.
    - `getaddrinfo_a` starts a helper thread (`mmap` of its stack, `clone3`); `gai_suspend` waits on a futex;
      `gai_error` and `gai_cancel` make no system call.
    - `CMSG_NXTHDR` calls a glibc function, which the header defines inline when the C compiler optimizes.
- **Originality (step 10).** Six-word runs compared with the installed man pages (sections 2, 3 and 7) and glibc's
  headers; POSIX.1-2024's pages were not compared, having no local copy. Rewritten: in socket, `listen`'s
  `somaxconn` sentence, `MSG_OOB`, `MSG_TRUNC`, `recvmmsg` and `sendmmsg`'s `vlen`, and `msg_namelen` and
  `msg_controllen`; in in, `IP_RETOPTS` and `ipi6_ifindex`; in netdb, `EAI_FAMILY`, `EAI_AGAIN`, `EAI_FAIL`,
  `AI_ADDRCONFIG`, `innetgr`, `NI_NAMEREQD`, the four "official name" member lines, `rresvport`'s port range and
  `gai_suspend`. Kept as fixed terms: "from host byte order to network byte order".
- **Size.** The four modules hold 5,013 lines, within 5,100; the doc statements take 341 lines, continuation lines
  included (the Verification grep, which looks for six spaces, counts 71 for socket). `net.cove` changes 28 lines, none
  added. The two std tests change 9 lines against 8: aligning `net_test.cove`'s import comments after the longer
  module name, as `make test`'s comment-gap rule asks four spaces. `test_vscode.sh` adds 21 code lines.
- **Checks run** (targeted, as the run's instructions say): `gen_api.py --doc-format` of the four modules, mman and
  fcntl with and without `-D_GNU_SOURCE`; `test_vscode.sh` (`make test ONLY='project/test_vscode'`); `cove test
  --filter net_test` and `error_test` in debug and `--release`; `make test ONLY='api* tools …'` and `std*`; `make docs`.
- **Manual checks of Expected Behaviour.** With `inet_nsap_ntoa`'s entry removed, `test_vscode.sh` fails naming
  `inet_nsap_ntoa`. `import std::net;` built with `--cflag -D_GNU_SOURCE` still fails with `cannot convert 'struct
  sockaddr *' to '__SOCKADDR_ARG'`, the recorded gap. `SO_REUSEADDR` after `import std::posix::socket;` has no `cdoc`
  line, the recorded gap. The G entries (`accept4`, the forward-declared tags) are checked by the coverage check's
  `-D_GNU_SOURCE` pass rather than by a hover in an editor.
- **Audit round 1 fixes.** Invariant: an entry states only what glibc 2.39, Linux or POSIX.1-2024 does, checked by a
  run or a source; a claim no source or run confirms is dropped, not kept. Each fix was checked by a C program on glibc
  2.39 or against the kernel's headers.
    - `gai_cancel` takes no null request (glibc returns `EAI_ALLDONE` for it and cancels nothing), and a canceled
      request gets no notification and keeps the status `EAI_INPROGRESS`; `gai_cancel` and `gai_error` now say so,
      and `gai_error`'s `Returns:` no longer names `EAI_CANCELED`.
    - `inet_nsap_addr("47.0005.80", …)` gives four bytes, not three.
    - `inet_neta` skips every byte of value 0, not only those that end the number: `10.0.2.0` gives `"10.2"`.
    - Beside them, two advisories of the same kind, fixed for accuracy: `IPV6_PMTUDISC_DONT` no longer claims
      fragmenting at 1,280 bytes, which no source gave; `PF_MAX` is said to name no family, as `AF_MAX` is; the
      `IP_PMTUDISC_` entry cites `linux/in.h`, which documents `IP_PMTUDISC_INTERFACE` and `IP_PMTUDISC_OMIT`.
- **Audit round 2 fixes.** Invariant: what the `getaddrinfo_a` family's entries say about a request's status and
  notification is glibc 2.39's behaviour, run on it, not `getaddrinfo_a(3)`'s, which differs. Every entry that reads
  it was rewritten together: `getaddrinfo_a` notifies by `sevp` once per call, when all its requests are done, not per
  request; `gai_cancel` says the call's notification then never comes, and that the man page describes otherwise;
  the `EAI_` codes' entry gives `EAI_INPROGRESS` for a canceled request too and `EAI_CANCELED` as `gai_cancel`'s
  result; `gai_suspend`'s and the codes' `EAI_ALLDONE` count a canceled request as none.
- **Fixes after the audit's cap** (round 3 reviewed the round 2 fixes and found one BLOCKING and one FOUND LATER
  item; both are one-clause corrections, each confirmed by a run on glibc 2.39, made with no further review round,
  pending the user's review). Invariant: as round 2's.
    - `gai_cancel`: a canceled request keeps its call from ending, so a `GAI_WAIT` call waiting in another thread
      never returns, as well as a `GAI_NOWAIT` call never notifying; `getaddrinfo_a`'s `mode` says so too.
    - `gai_suspend` returns -11, `EAI_SYSTEM`'s value, with `errno` not set, when its time runs out, not `EAI_AGAIN`
      as `getaddrinfo_a(3)` says (glibc returns `-EAGAIN`).
