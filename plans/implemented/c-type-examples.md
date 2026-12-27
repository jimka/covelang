---
depends-on: [hover-one-of-a-group]
---

# Examples for C Types, Variables and Errno Codes — Implementation Plan

## Overview

In `lib/std/libc` and `lib/std/posix`, a doc statement (`[[doc(NAME, …)]];` below a doc comment) documents C names. Those of functions have an `Example:` that `make test` compiles and runs. This plan writes 109 more: for every C struct and union, for the variables, for the typedefs that are no plain number type, and for 15 `errno` codes. A small rule in [tools/docs/gen_api.py](../tools/docs/gen_api.py) then requires one of every struct and union.

| Kind | Examples |
|---|---|
| Structs and unions, 53 statements | 53 |
| The thread types, one statement of 14 names in 9 paragraphs | 9 |
| Other typedefs, 22 statements | 22 |
| Variables, 10 statements | 10 |
| `errno` codes | 15 |

The plan is carried out on the tip of `feature/hover-one-of-a-group` (`8545f9a6`), whose rule lets one name of a group have an example of its own. Line numbers below are of that commit; find a statement by its name, since each example moves the lines after it.

**Size budget (hard)**, lines added by `git diff --patience --numstat`:

| Part | Added |
|---|---|
| `src/`, `editors/` | **0** |
| `tools/docs/gen_api.py` | **8** |
| `tests/` | **15** |
| `lib/` | **2,400**, comments only |

`lib/` is estimated at about 2,130 lines.[^estimate] `docs/api/` is generated and not counted. If a count passes its limit, stop and report.

---

## Architecture Decisions

The user decided on 2026-12-27 that structs, unions, variables, typedefs whose use is not obvious and about 15 `errno` codes get examples that run; that plain number types, fields, the other codes and all other constants get none; and, on 2026-12-24, that hover should hold everything a developer needs, at the price of length. The rest are choices of this plan.

### The precedent is the example of a C function

The examples follow [doc-examples-posix-network](implemented/doc-examples-posix-network.md) and the `Examples and Markdown` section of [docs/conventions.md](../docs/conventions.md). `api/examples` of `make test` already formats, builds and runs an example of any doc statement, so the tests need no new path.

### A type gets its own example even where a function's shows the same thing

Hover on a type does not show a function's example. So each listed name gets one, also where a function of the module has a similar one. Then write the type's as a shorter cut of the function's that puts the type first: how a value is made, what the program reads from it, how it is freed. Do not copy the function's example whole.

### One example for a group, or one per name

- **One for the group,** above the first name's paragraph, where the names are used together or alike: `stdin`, `stdout` and `stderr`; `optarg` and its three siblings; `div_t`, `ldiv_t` and `lldiv_t`; the `cookie_` types; `in6addr_any` and `in6addr_loopback`.
- **One per paragraph,** directly below it, where each name is used in its own way: the `errno` codes and the thread types. The paragraph of `pthread_mutex_t` and `pthread_mutexattr_t` names both, so its one example shows both. The same holds for the other pairs.

| Statement | Place of the example | Hover that shows it |
|---|---|---|
| `[[doc(ENOENT, …)]]` | below `` `ENOENT`: … `` | `ENOENT` only |
| `[[doc(stdin, stdout, stderr)]]` | above `` `stdin`: … `` | all three |
| `[[doc(struct tm)]]` | above `See:` | `struct tm` |

### Which typedefs get one

A **plain number type** is a typedef whose type is an integer, a floating type or an enumeration, and which a program only stores, compares and computes with. It gets no example. Every other typedef gets one. Three cases need a word:

- **`sig_atomic_t`** is an integer, but its use has a rule of its own, `volatile` in a signal handler. It gets one.
- **`pthread_t`, `pthread_spinlock_t`, `pthread_key_t` and `pthread_once_t`** are integers in glibc, but POSIX makes them opaque. They get one.
- **`nullptr_t` and `caddr_t`** are no numbers and get none: a program writes `nullptr`, not its type, and `caddr_t` is an old name of `char *`, in a group of number types.

`sigevent_t`, `sigval_t` and `sighandler_t` are other names of a documented type. They get a short example all the same, since their hover does not show the other's.

### The check requires an example of every struct and union, by its tag

`doc_faults` requires an example of a doc statement when one of its entries is written as `struct NAME` or `union NAME`, without a member behind it. The rule reads the statement's own words, so it gives the same answer in every build, also for a name that this build does not declare. It needs no list of exceptions, and `NO_EXAMPLE` gets no new name.

| Statement | Example required |
|---|---|
| `[[doc(struct tm)]];` | yes |
| `[[doc(struct ucred), optional]];`, hidden without `-D_GNU_SOURCE` | yes |
| `[[doc(pthread_t, …, union pthread_attr_t, …)]];` | yes, at least one |
| `[[doc(struct tm.tm_year)]];` | no |
| `[[doc(size_t)]];`, `[[doc(FILE)]];`, `[[doc(errno)]];` | no; `docs/conventions.md` asks the author |

Tried on all of `lib/`, the rule names exactly the 54 statements of structs and unions in the tables below.

For typedefs, variables and codes the check asks nothing, and `docs/conventions.md` says so. The index cannot tell them apart: it gives every typedef the kind `type`, whether its type is a number or a struct, gives `errno` and `stdin` the kind `macro`, and gives C's enumeration constants the kind of variables.[^index]

### The projects of `api/examples` stay as they are

`lib/` has 1,518 examples in the default projects and 91 in `gnu`, the project built with `-D_GNU_SOURCE`. Afterwards it has about 1,614 and 104. With `PROJECT_EXAMPLES` at 400, that is a fifth project of about 14. Memory is bounded per project and does not grow. The time grows with the examples, by about 7 % of some 45 s.

---

## The Examples

**P** marks an example that was written and run for this plan, under AddressSanitizer and UBSan, as an ordinary user and as root in a network namespace that has only the loopback interface. Six of them are in the [addendum](#addendum-programs-that-ran). **G** marks a statement that only `-D_GNU_SOURCE` declares; its example runs in `gnu`.

### `std::libc`, 38

| File | Name | What the example shows |
|---|---|---|
| `errno.cove` | `errno` | set it to 0 before `strtol`, then test it: 0 for `"42"`, not 0 for a number that is too large |
| | `ENOENT` P | `fopen` of a missing file, then `tmpfile()` as the empty start |
| | `EEXIST` P | `mkdir` of a directory from `mkdtemp` is no failure when the directory may be there already |
| | `ENOSPC` P | writes to `/dev/full`; `fclose` reports the failure. Open it with `"r+"`: `"w"` would make a file where the device is missing |
| | `ENOTEMPTY` P | `rmdir` of a parent that still holds a directory; accept `EEXIST` too, as POSIX does |
| | `EXDEV` P | `rename` of a `mkstemp` file to `/proc/report`, which stands for another file system: copy instead |
| | `EAGAIN` P | `read` of an empty non-blocking pipe |
| | `EINTR` P | addendum |
| | `ECHILD` P | `wait` in a loop until no child is left |
| | `EPIPE` P | `send` with `MSG_NOSIGNAL` to a closed socket pair |
| | `ERANGE` P | `strtol` of a number that is too large, `errno` set to 0 before |
| | `EADDRINUSE` P | a second `bind` to the port that the first socket got; then port 0 |
| | `ECONNREFUSED` P | `connect` to a port that a socket holds without listening |
| | `ECONNRESET` P | addendum |
| | `EINPROGRESS` P | addendum |
| | `ETIMEDOUT` P | `pthread_cond_timedwait` with a deadline of now, which returns the code and does not set `errno` |
| `ctype.cove` | `locale_t` | `newlocale` with `"C"`, one `_l` function, `freelocale` |
| `io.cove` | `FILE` P | `tmpfile`, write, `rewind`, `fscanf`, `fclose` |
| | `fpos_t` | `fgetpos`, read a line, `fsetpos`, read the same line again |
| | `stdin`, `stdout`, `stderr` P | a line from `stdin` to `stdout`, or a message to `stderr` when there is none |
| | `cookie_io_functions_t` and its functions P | a stream whose `write` counts the bytes |
| `math.cove` | `signgam` P | `lgamma(-0.5)`, then `signgam * exp(…)` compared with `tgamma` |
| `stddef.cove` | `max_align_t` P | `alignas(max_align_t) unsigned char room[256]` for a `double` |
| `stdint.cove` | `imaxdiv_t` P | 125 seconds as minutes and seconds |
| `stdlib.cove` | `div_t`, `ldiv_t`, `lldiv_t` | one `div`, both members read |
| | `struct random_data` | zeroed, `initstate_r` with a state array, `random_r`; the same seed gives the same number |
| | `struct drand48_data` | the same with `srand48_r` and `drand48_r` |
| | `fsid_t` P | `import c "sys/statfs.h"`: `statfs` of two paths, the IDs compared with `memcmp`. Assert nothing about the answer |
| | `struct timeval` | the timeout of a `select` on a pipe that holds a byte |
| | `fd_set` | `FD_ZERO`, `FD_SET`, `select`, `FD_ISSET` on a pipe that holds a byte |
| `time.cove` | `struct tm` | a date set by its fields, `tm_year` and `tm_mon` counted as the text says, `timegm`, then `tm_wday` |
| | `struct timespec` | the time between two `clock_gettime`, with the nanoseconds carried |
| | `struct itimerspec` | a first expiry and a period, set and read back with `timer_gettime` |
| | `timer_t` P | `timer_create` with `SIGEV_NONE`, `timer_settime`, `timer_delete` |
| | `tzname` P | `tzset`, then `tzname[0]` |
| | `timezone` | `tzset`, then the offset printed as hours |
| | `daylight` | `tzset`, then `daylight` says whether to print `tzname[1]` |
| `varargs.cove` | `va_list` P | a helper with a `va_list` parameter that calls `vsnprintf`, called from a function with `...values`; both have `[[gnu::format(…)]]`, or `-Wformat=2` fails the build |

### `std::posix`, 71

| File | Name | What the example shows |
|---|---|---|
| `dirent.cove` | `DIR` | `opendir(".")`, `readdir` until null, `closedir` |
| | `struct dirent` | the name copied before the next `readdir` |
| | `struct dirent64` G | `readdir64`, the name and `d_ino` |
| `fcntl.cove` | `struct flock` P | bytes 100 to 149 of a `mkstemp` file locked and unlocked |
| | `struct flock64` G | the same with `F_OFD_SETLK` and `fcntl64` |
| | `struct f_owner_ex` G P | `F_SETOWN_EX` on a pipe, read back with `F_GETOWN_EX` |
| | `struct file_handle` G | allocated with `MAX_HANDLE_SZ` more bytes; `name_to_handle_at` may fail, as its own example shows |
| `in.cove` | `struct in_addr` | `inet_pton`, `s_addr` compared through `ntohl` |
| | `struct in6_addr` | `inet_pton`, `s6_addr[15]`, `IN6_IS_ADDR_LOOPBACK` |
| | `struct sockaddr_in` P | a designated initializer with `htons` and `htonl(INADDR_LOOPBACK)`, cast for `bind` |
| | `struct sockaddr_in6` | the same with `in6addr_loopback`; `bind` may fail where IPv6 is off, so print the failure |
| | `struct ip_mreq` P | join and leave `239.1.2.3` on the loopback interface |
| | `struct ip_mreqn` P | the same, the interface by `if_nametoindex("lo")` of `net/if.h` |
| | `struct ip_mreq_source` | `IP_ADD_SOURCE_MEMBERSHIP` for `232.1.2.3` from `127.0.0.1` |
| | `struct ip_msfilter` P | `calloc` of `IP_MSFILTER_SIZE(1)`, a group whose one source is shut out |
| | `struct group_req` | `MCAST_JOIN_GROUP`; the group's address is set through a `struct sockaddr_in *` |
| | `struct group_source_req` P | `MCAST_JOIN_SOURCE_GROUP` |
| | `struct group_filter` P | as `struct ip_msfilter`, with `MCAST_MSFILTER` |
| | `struct ipv6_mreq` P | `IPV6_JOIN_GROUP` on `lo`; print the failure where IPv6 is off |
| | `struct in_pktinfo` P | addendum |
| | `struct in6_pktinfo` G P | as `struct in_pktinfo`, with `IPV6_RECVPKTINFO`, inside an `if` that `bind` and `sendto` worked |
| | `struct ip_opts` P | `IPOPT_NOP` of `netinet/ip.h` as the options of a socket |
| | `struct ip6_mtuinfo` G P | `IPV6_PATHMTU` of a socket connected to `::1`; print the failure |
| | `in6addr_any`, `in6addr_loopback` | one copied into a `struct sockaddr_in6`, one compared with `memcmp` |
| `netdb.cove` | `struct addrinfo` | hints with `AI_NUMERICHOST`, the list walked, `freeaddrinfo` |
| | `struct hostent` | `gethostbyname("127.0.0.1")`, which looks nothing up; the address copied out |
| | `struct netent`, `struct protoent`, `struct servent`, `struct rpcent` | one each: a lookup by name whose entry may be missing, as in a container; assert only inside `if (entry != nullptr)`. `s_port` goes through `ntohs` |
| | `struct gaicb` G | one numeric lookup with `GAI_WAIT`, `gai_error`, `freeaddrinfo` |
| | `h_errno` P | `gethostbyname("::1")` gives `HOST_NOT_FOUND` without asking a server |
| `poll.cove` | `struct pollfd` | the reading end of a pipe that holds a byte; `revents & POLLIN` |
| `signal.cove` | `pthread_t` | `pthread_create` and `pthread_join`, the result through the pointer |
| | `pthread_attr_t` | a stack size, then the thread is created and the attributes destroyed |
| | `pthread_mutex_t` P | a recursive mutex made with a `pthread_mutexattr_t` |
| | `pthread_cond_t` P | a wait in a loop for a job that another thread makes |
| | `pthread_rwlock_t` | two read locks at once, then `pthread_rwlock_trywrlock` gives `EBUSY` |
| | `pthread_barrier_t` P | two threads that wait for each other |
| | `pthread_spinlock_t` | init, lock, a counter, unlock, destroy |
| | `pthread_key_t` P | a value per thread, freed by the key's destructor |
| | `pthread_once_t` P | two calls, one run |
| | `sig_atomic_t` | a `static volatile` flag that a handler sets and a loop tests; `raise` |
| | `siginfo_t` | `sigqueue` to the own process with the signal blocked, `sigwaitinfo`, `si_pid` |
| | `sigset_t` | block `SIGINT` around some work, then put the old mask back |
| | `stack_t` | `sigaltstack` set and put back; shorter than the function's example, without a handler |
| | `sig_t`, and `sighandler_t` G | one each: `signal` returns the old handler in one, which is put back |
| | `struct sigaction` | a handler with `SA_RESTART` and an empty mask; `raise`; the old action put back |
| | `struct sigevent` P | a timer that sends `SIGRTMIN` with a value |
| | `sigevent_t` | `{ .sigev_notify = SIGEV_NONE }` for `timer_create` |
| | `union sigval` P | `sigqueue` with an `int`, read back from `si_value` |
| | `sigval_t` | the pointer member, set and read |
| | `struct sigstack` | as the function's: only reads the stack; name `sigaltstack` as the call for new code |
| `socket.cove` | `struct cmsghdr` | a descriptor sent over a socket pair with `SCM_RIGHTS`; `CMSG_LEN`, `CMSG_DATA` |
| | `struct iovec` | two pieces written with one `sendmsg` |
| | `struct linger` | `SO_LINGER` set and read back |
| | `struct msghdr` | `recvmsg` with a buffer that is too small: `MSG_TRUNC` in `msg_flags` |
| | `struct sockaddr` | a `struct sockaddr_in` passed to `bind` and read back with `getsockname` through the cast |
| | `struct sockaddr_storage` | `getsockname`, then `ss_family` decides the cast |
| | `struct mmsghdr` G | two datagrams with one `sendmmsg`, `msg_len` |
| | `struct osockaddr` P | the family in network byte order, as `talk`'s messages hold it |
| | `struct sockaddr_at` … `struct sockaddr_un` … G P | addendum: `struct sockaddr_un` of `sys/un.h`, the one of the ten that programs use |
| | `struct ucred` G P | `SO_PEERCRED` of a socket pair gives the own process |
| `spawn.cove` | `posix_spawn_file_actions_t` | the child's output into a pipe; `/bin/sh -c`, as the functions' examples do |
| | `posix_spawnattr_t` | `POSIX_SPAWN_SETSIGMASK` with an empty mask, then `/bin/sh -c "exit 0"` |
| `stat.cove` | `struct stat` P | `stat(".")` and `S_ISDIR` |
| | `struct stat64` G | `fstat64` of a `tmpfile`, `st_size` |
| `unistd.cove` | `optarg`, `opterr`, `optind`, `optopt` P | `getopt` over an array that stands for `argv`; `optind` put back to 1 |
| | `environ` G P | the strings printed until the null pointer |
| `wait.cove` | `struct rusage` | `import c "sys/resource.h"`, `wait4` of a child, `ru_utime` |

### Names that get none

| Names | Why |
|---|---|
| `size_t`, `time_t`, `pid_t`, `clockid_t`, `socklen_t`, `idtype_t`, the types of `stdint.h`, `float_t`, `_Float32` and their kin | plain number types |
| `struct tm.tm_year`, `si_pid`, `sa_handler`, `s6_addr`, `st_atime`, `h_addr`, `d_fileno` and all other members | fields; the struct's example shows the usual ones |
| `math_errhandling`, `L_tmpnam`, `PRId64` and all other object-like macros | constants |
| `EACCES`, `EPERM` | common, but root is refused almost nothing, so no example would hold as root |
| `EWOULDBLOCK` | the value of `EAGAIN` on Linux |
| `EINVAL`, `EBADF`, `EFAULT`, `ENOTSOCK` | they report a mistake in the program, which has no case to handle |
| every other code | a program prints it |

---

## What an Example Must Keep

`docs/conventions.md`, Examples and Markdown, holds the rules. These cases came up while the examples marked P were tried:

- **Do not receive with `MSG_DONTWAIT` right after a send.** On the development machine a loopback datagram arrives a moment later, and the call fails with `EAGAIN` every time. Use a waiting `recvmsg`, and only where the send is known to have worked.
- **Every call that waits needs a reason to end.** Put `accept`, `recv`, `sigwaitinfo`, `pthread_cond_wait` and `pthread_barrier_wait` inside an `if` that tests the call that wakes it.
- **IPv6 may be off,** as in many containers. Such an example prints the failure and asserts nothing outside the branch that worked. IPv4 loopback may be relied on.
- **Files** come from `mkstemp` or `mkdtemp` with a name under `/tmp`, or from `tmpfile`. Remove a file or directory only inside an `if` that the making worked.
- **A signal's old action and mask,** `optind` and an alternate stack are put back at the end.
- **A paragraph above another name's** needs a blank ` *` line before `Example:` and after the closing fence.
- **An example needs a `/** … */` block.** `timer_t` has a `//` line today; turn it into a block with the same words.
- **A comment** says only what its `assert` tests, what the standard or the manual page promises, or what a value stands for.
- `cove fmt` aligns the comments of consecutive lines. Take its output, not your own spacing.

---

## Ordered Implementation Steps

Build once with `make PROFILE=release`. Run `make simdutf` once if `build/simdutf/` is missing, else `api/examples` is skipped. Steps 1 to 6 each write one group from the tables, and can be reviewed alone.

After each of them:

- `python3 tools/docs/gen_api.py --doc-format build/release/cove std::libc std::posix` prints nothing. For `std::posix`, also run it with `--cflag -D_GNU_SOURCE`.
- `make test ONLY='api/examples'` passes. It names the doc comment of an example that fails.
- `git diff -U0 lib | grep '^[-+]' | grep -v '^[-+][-+]' | grep -vE '^[-+]( \*|/\*\*)'` prints nothing but the statement of `timer_t`, so only comments changed.

1. **`errno.cove`,** 16 examples, as the pattern for examples below a name's paragraph. Check by hand: `cove query show ENOENT` in a small project shows ENOENT's example and no other's.
2. **The other files of `lib/std/libc/`,** 22.
3. **`dirent.cove`, `fcntl.cove`, `stat.cove`, `poll.cove`, `spawn.cove`, `unistd.cove`, `wait.cove`,** 15.
4. **`signal.cove`,** 21.
5. **`in.cove`,** 17.
6. **`socket.cove` and `netdb.cove`,** 18.
7. **The rule,** in [tools/docs/gen_api.py](../tools/docs/gen_api.py). Write the test of step 8 first. Add the pattern beside `NO_EXAMPLE`, and use it in `doc_faults` (line 1651):

    ```python
    # A struct or union among the names of a doc statement's heading, but not a member of one.
    C_TAG: re.Pattern[str] = re.compile(r"(?:^|, )(?:struct|union) \w+(?=,|$)")

    needs = any(self.files[path].c_docs[place][1] not in ("-", "?") for place in places) \
        or C_TAG.search(heading) is not None
    ```

    Then `--doc-format` of all of `lib/` prints nothing. Take one example out by hand and see its statement reported.
8. **[tests/project/test_api_docs.sh](../tests/project/test_api_docs.sh),** near line 758, where the rule is on again: add the cases of [Expected Behaviour](#expected-behaviour), and bring the comment above `needed` up to date.
9. **The documents** of [Documentation Impact](#documentation-impact), then `make PROFILE=release api-docs`.
10. **The hostile check** of [Verification](#verification), its fixes, and the full run.

---

## Files to Create / Modify / Delete

| Action | File |
|---|---|
| Modify | `lib/std/libc/`: `ctype.cove`, `errno.cove`, `io.cove`, `math.cove`, `stddef.cove`, `stdint.cove`, `stdlib.cove`, `time.cove`, `varargs.cove` |
| Modify | `lib/std/posix/`: `dirent.cove`, `fcntl.cove`, `in.cove`, `netdb.cove`, `poll.cove`, `signal.cove`, `socket.cove`, `spawn.cove`, `stat.cove`, `unistd.cove`, `wait.cove` |
| Modify | `tools/docs/gen_api.py` |
| Modify | `tests/project/test_api_docs.sh` |
| Modify | `docs/api/` (by `make api-docs`) |
| Modify | the documents of Documentation Impact |

---

## Expected Behaviour

In `test_api_docs.sh`, a statement put into a copy of `bind.cove`, whose header `dt.h` declares `struct pair`:

| Statement, without an example | `--doc-format` prints |
|---|---|
| `[[doc(struct pair)]];` | `struct pair: no Example: section` |
| `[[doc(LIMIT, struct pair)]];` | `LIMIT, struct pair: no Example: section` |
| `[[doc(struct gone), optional]];`, which no header declares | `struct gone: no Example: section` |
| `[[doc(struct pair.b)]];`, in the fixture today | nothing about an example |

With an example that names `pair`, the first is no fault.

The hover of a name of a group, by hand on `ENOENT`, `EPERM`, `stdin` and `pthread_mutex_t`: `ENOENT` shows its own example, `EPERM` none, `stdin` the group's, `pthread_mutex_t` its own and not `pthread_cond_t`'s.

---

## Verification

- `make test ONLY='api* project/test_api_docs project/test_vscode docs/*'` while working. `make test` once before the branch is done. The branch changes nothing under `src/`, so it needs no `make test-checked`.
- **The hostile check.** A reviewer who did not write the examples reads all 109 and tries to make each fail or do harm. For each:
    - Is it what an experienced C programmer would write in Cove, and does it show the documented name rather than its surroundings?
    - Does every `assert` fail when the fact it names does not hold? Would the example still pass if the call it shows did nothing?
    - Is every comment true by C23, POSIX or the manual page?
    - Without its asserts, as in a release build, can it hang, signal another process, or change a file that it did not make?
- **Run by hand,** on the projects that `python3 tools/docs/gen_api.py --examples build/release/cove DIR` writes:

    | Run | How |
    |---|---|
    | ten times in a row | `cove test` in each project that holds new examples |
    | without asserts | `cove test --release`, sanitizers taken out of `cove.project` |
    | as root, with only the loopback interface | `unshare -rn bash -c 'ip link set lo up; cove test'` |
    | in a container | the `test` stage of the `Dockerfile` |
    | no traffic beyond this machine | `strace -f -e trace=connect,sendto,sendmsg cove test` shows only `127.0.0.1`, `::1` and Unix sockets |
    | AArch64, under QEMU | `--target=aarch64-linux-gnu` in both flag lists, `QEMU_LD_PREFIX=/usr/aarch64-linux-gnu`, `QEMU_CPU=max`, `--timeout 60` |

    QEMU 8.2 does not carry out every socket option: the examples of `struct ip_mreqn`, `struct ip_msfilter`, `struct ip_opts`, `struct group_source_req` and `struct group_filter` fail there and only there; `struct group_req` and `struct ip_mreq_source` may, too. CI runs them on a real Arm machine.
- Nothing is left in `/tmp` after a run: `ls /tmp` before and after.
- `git diff --patience --numstat 8545f9a6` against the budget; `git diff --stat 8545f9a6 -- src editors` prints nothing.

---

## Documentation Impact

Another branch splits `docs/conventions.md` into pages. Find each text with `grep -rn` in `docs/conventions*`.

- **`docs/conventions.md`:**
    - "A typedef has one where its use is not obvious, which its author judges" gets the definition of a plain number type, in one sentence.
    - C names, on `Example:`: a statement of a struct or union has one; so do a variable, a typedef that is no plain number type, and an `errno` code that programs handle on their own; a field or another constant has none.
    - "Every public function, struct, union, enum and variable has an `Example:`": add the doc statement of a C struct or union.
    - "It cannot tell": add whether a C typedef, variable or `errno` code should have an example.
- **`docs/std/README.md`,** near line 158, and **`CLAUDE.md`,** the bullet on doc comments: C structs and unions too.
- **`architecture/9-editor-support.md`,** the paragraph on `c_doc_faults`: which statements need an example.
- **`.agents/ssot/c-name-docs.md`, `code-conventions.md`, `std-doc-comments.md`:** the user's decision of 2026-12-27, which replaces "C types, constants and `errno` codes need none for now", and this plan's choices. Their lines in `.agents/ssot/README.md` where they say so.

The spec, the tour and the rationale do not change.

---

## Potential Challenges

- **A test that names a line of `lib/std`** may break, since lines move. `make test` shows it; read the line from the source, as `at_fails` in `tests/project/lib.sh` does.
- **An example that passes here and fails in CI.** Correct what it assumes about the machine. Use `Example (not run):` only where it cannot run anywhere, with the reason in the Implementation Notes; the plan expects none.
- **A documented fact that an example disproves.** Correct the doc text in the same step and note it.

---

## Critical Files

- [docs/conventions.md](../docs/conventions.md): Modules, types and traits; C names; Examples and Markdown.
- [hover-one-of-a-group.md](implemented/hover-one-of-a-group.md), with its Implementation Notes: what belongs to a name.
- [doc-examples-posix-network.md](implemented/doc-examples-posix-network.md) and [doc-examples-libc.md](implemented/doc-examples-libc.md), their Implementation Notes: what earlier reviews found.
- [tools/docs/gen_api.py](../tools/docs/gen_api.py): `doc_faults`, `c_doc_faults`, `example_faults`, `write_examples`.
- `lib/std/posix/socket.cove`, `in.cove` and `signal.cove`: the functions' examples, the nearest patterns.

---

## Non-Goals

- **Examples for the other constants,** such as `O_CREAT` and `AF_INET`, and for fields: the user's decision.
- **A check that every typedef, variable or code on this list keeps its example.** The index cannot tell which need one, and a list of names would have to be kept by hand.
- **A check that an example below a name's paragraph names that name.** The check asks for one of the statement's names; the hostile check reads the rest.
- **Binding `pthread.h`** in std. The thread types' examples write `import c "pthread.h";`.

---

## Addendum: Programs That Ran

Use these as they are, below the label and inside the fence. They may still be improved by the hostile check.

`EINTR`:

```cove
import std::libc::assert;
import std::libc::errno;
import std::posix::signal;
import std::posix::unistd;

static void on_alarm(int) {}

int main() {
    struct sigaction action = {};
    struct sigaction before = {};
    action.sa_handler = on_alarm;    // without SA_RESTART
    signal::sigaction(SIGALRM, &action, &before);

    int ends[2];
    int made = unistd::pipe(ends);
    assert(made == 0);
    unistd::ualarm(20'000, 20'000);

    char byte;
    ssize_t got = unistd::read(ends[0], &byte, 1);    // nothing comes: the signal ends the wait
    assert(got == -1 && errno == EINTR);
    unistd::ualarm(0, 0);

    ssize_t sent = unistd::write(ends[1], "x", 1);
    assert(sent == 1);

    do {
        got = unistd::read(ends[0], &byte, 1);
    } while (got == -1 && errno == EINTR);

    assert(got == 1);
    signal::sigaction(SIGALRM, &before, nullptr);
    unistd::close(ends[0]);
    unistd::close(ends[1]);
}
```

`EINPROGRESS`:

```cove
import std::libc::assert;
import std::libc::errno;
import std::posix::in;
import std::posix::poll;
import std::posix::socket;
import std::posix::unistd;

int listener = socket::socket(AF_INET, SOCK_STREAM, 0);
struct sockaddr_in server = { .sin_family = AF_INET, .sin_addr.s_addr = in::htonl(INADDR_LOOPBACK) };
socklen_t length = sizeof(server);
int bound = socket::bind(listener, (struct sockaddr *)&server, length);
int listening = socket::listen(listener, 1);
int named = socket::getsockname(listener, (struct sockaddr *)&server, &length);
assert(bound == 0 && listening == 0 && named == 0);

int client = socket::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0);
int failed = socket::connect(client, (struct sockaddr *)&server, sizeof(server)) == 0 ? 0 : errno;

if (failed == EINPROGRESS) {
    struct pollfd wait = { .fd = client, .events = POLLOUT };
    poll::poll(&wait, 1, 1000);    // writable once the connection is made or has failed
    length = sizeof(failed);
    socket::getsockopt(client, SOL_SOCKET, SO_ERROR, &failed, &length);
}

assert(failed == 0);
unistd::close(client);
unistd::close(listener);
```

`ECONNRESET`:

```cove
import std::libc::assert;
import std::libc::errno;
import std::posix::in;
import std::posix::socket;
import std::posix::unistd;

int listener = socket::socket(AF_INET, SOCK_STREAM, 0);
struct sockaddr_in server = { .sin_family = AF_INET, .sin_addr.s_addr = in::htonl(INADDR_LOOPBACK) };
socklen_t length = sizeof(server);
socket::bind(listener, (struct sockaddr *)&server, length);
socket::listen(listener, 1);
socket::getsockname(listener, (struct sockaddr *)&server, &length);
int client = socket::socket(AF_INET, SOCK_STREAM, 0);
int connected = socket::connect(client, (struct sockaddr *)&server, sizeof(server));
int peer = connected == 0 ? socket::accept(listener, nullptr, nullptr) : -1;
assert(peer >= 0);

if (peer >= 0) {
    struct linger drop = { .l_onoff = 1, .l_linger = 0 };
    socket::setsockopt(peer, SOL_SOCKET, SO_LINGER, &drop, sizeof(drop));
    unistd::close(peer);    // with this option, close resets the connection
    char byte;
    ssize_t got = socket::recv(client, &byte, 1, 0);
    assert(got == -1 && errno == ECONNRESET);    // no end of the data, which gives 0: open a new connection
}

unistd::close(client);
unistd::close(listener);
```

`struct in_pktinfo`:

```cove
import std::libc::assert;
import std::libc::string;
import std::posix::in;
import std::posix::socket;
import std::posix::unistd;

int fd = socket::socket(AF_INET, SOCK_DGRAM, 0);
int on = 1;
socket::setsockopt(fd, IPPROTO_IP, IP_PKTINFO, &on, sizeof(on));
struct sockaddr_in here = { .sin_family = AF_INET, .sin_addr.s_addr = in::htonl(INADDR_LOOPBACK) };
socklen_t length = sizeof(here);
socket::bind(fd, (struct sockaddr *)&here, length);
socket::getsockname(fd, (struct sockaddr *)&here, &length);
ssize_t sent = socket::sendto(fd, "x", 1, 0, (struct sockaddr *)&here, length);
assert(sent == 1);

char byte;
struct iovec part = { .iov_base = &byte, .iov_len = 1 };
alignas(struct cmsghdr) char control[CMSG_SPACE(sizeof(struct in_pktinfo))] = {};
struct msghdr message = { .msg_iov = &part, .msg_iovlen = 1, .msg_control = control };
message.msg_controllen = sizeof(control);
ssize_t got = socket::recvmsg(fd, &message, 0);
struct cmsghdr *item = CMSG_FIRSTHDR(&message);
assert(got == 1);
assert(item != nullptr);
assert(item.cmsg_type == IP_PKTINFO);

struct in_pktinfo info;
string::memcpy(&info, CMSG_DATA(item), sizeof(info));
assert(info.ipi_addr.s_addr == here.sin_addr.s_addr);    // the address that the packet was sent to
unistd::close(fd);
```

`union sigval`, the pattern for every example that waits for a signal:

```cove
import std::libc::assert;
import std::posix::signal;
import std::posix::unistd;

signal::sigset_t only;
signal::sigset_t before;
signal::sigemptyset(&only);
signal::sigaddset(&only, SIGRTMIN);
signal::sigprocmask(SIG_BLOCK, &only, &before);

union sigval job = { .sival_int = 7 };
int queued = signal::sigqueue(unistd::getpid(), SIGRTMIN, job);
assert(queued == 0);

if (queued == 0) {
    signal::siginfo_t info;
    int got = signal::sigwaitinfo(&only, &info);
    assert(got == SIGRTMIN && info.si_value.sival_int == 7);    // the member that the sender set
}

signal::sigprocmask(SIG_SETMASK, &before, nullptr);
```

`struct sockaddr_un`, in `gnu`:

```cove
import c "sys/un.h";
import std::libc::assert;
import std::libc::io;
import std::libc::stdlib;
import std::posix::socket;
import std::posix::unistd;

char directory[] = "/tmp/chat-XXXXXX";
char *made = stdlib::mkdtemp(directory);
assert(made != nullptr);

if (made != nullptr) {
    struct sockaddr_un address = { .sun_family = AF_UNIX };
    io::snprintf(address.sun_path, sizeof(address.sun_path), "%s/socket", directory);
    int fd = socket::socket(AF_UNIX, SOCK_STREAM, 0);
    int bound = socket::bind(fd, (struct sockaddr *)&address, sizeof(address));    // makes the file
    assert(bound == 0);

    unistd::close(fd);
    unistd::unlink(address.sun_path);
    unistd::rmdir(directory);
}
```

---

## Notes

[^estimate]: 52 of the examples were written for this plan, the harder half. They have 952 lines, and each adds four in its comment: a blank line, the label and the two fence lines, so 1,160 in all. The other 57 are estimated at 17 lines each. The functions' examples take about 20. All 52 passed seven runs under the sanitizers, one of them as root with only the loopback interface, and one release build. 47 pass for AArch64 under QEMU; Verification names the other five. Their files are in `/tmp/claude-1000/s/535170742896/scratchpad/plan-examples/ex` and `exgnu`, if that directory still exists.

[^index]: An exact rule for typedefs would need the compiler to write each typedef's own type into the index, a change under `src/`. It would still not tell that `sig_atomic_t` needs an example and `pid_t` none. A list in `gen_api.py` of the names that need one was rejected as well: it would repeat the tables of this plan, and a new typedef would be missing from it as easily as from `lib/`. Requiring one of every typedef but those on a list was rejected too, since that list would hold about 80 number types.

---

## Implementation Notes

- **The start point is `c851d8b1`,** the rebased tip of `feature/hover-one-of-a-group`, for the plan's `8545f9a6`.
- **Programs of the plan that changed.** All 52 were read again. Most gained comments that say why, or a test that fails when the call does nothing. The larger changes:

    | Example | Change | Why |
    |---|---|---|
    | `max_align_t` | an arena in memory from `malloc` in place of `alignas(max_align_t) unsigned char room[256]` | C23 6.5.1 gives a declared array its declared type, so a `double` in it is undefined behaviour |
    | `struct in_pktinfo` | receives only if the send worked, and binds to every address | in a release build a failed send left it waiting; the option matters where a socket has several addresses |
    | `struct sigevent` | waits with `sigtimedwait` | a timer that fails to start can no longer make it hang |
    | `pthread_key_t`, `pthread_cond_t`, `pthread_barrier_t` | test what the other thread did | their asserts held also when no thread ran |
    | `EINPROGRESS` | reads `SO_ERROR` only when `poll` found the socket ready | after a timeout it would have read 0, no failure |
    | `EXDEV` | makes its file in `/tmp` | the plan's own rule |

- **Attributes of the thread types.** The plan wants each pair's example to show both types. Those of `pthread_mutexattr_t` and `pthread_condattr_t` do. A `pthread_rwlockattr_t` and a `pthread_barrierattr_t` serve almost only to share the object between processes, so those two examples name the attribute type in a comment and pass null, as programs do.
- **`posix_spawnattr_t`** starts the child in a process group of its own, for the plan's empty signal mask: the child can tell whether it leads one, and nothing would show a mask that was not set.
- **`struct timeval`** is the timeout of a `select` without descriptors, and the example measures it: a byte that arrives says nothing of the time.
- **`fd_set`** watches both ends of a socket pair, for the plan's one pipe, so that it shows a descriptor that is not ready too.
- **`struct itimerspec`** does not stop its timer. Linux 6.18 still gives the time left of a stopped timer that has `SIGEV_NONE`, against `timer_gettime(2)`.
- **`tzname`, `timezone` and `daylight`** set `TZ` first, as the example of `tzset` does, so that their asserts can name the result.
- **The definition of a plain number type stands under "C names"** of `docs/conventions.md`, not under "Modules, types and traits", where the plan puts it: there it would ask an example of every typedef of std's own, such as the 50 vector and matrix types, which the user did not decide.

**The first review** (three reviewers, one per part of the modules, who ran each example and broke copies of it) found 19 blocking faults, all fixed. They were of three kinds, and each was looked for in all 109 examples:

- **A failed call left something uninitialised,** which a release build, without asserts, then used. The rule now: `int ends[2] = { -1, -1 };`, so that every later call fails with `EBADF`, and an `if` around `FD_SET` and around the use of a new timer. `struct in_pktinfo`, `struct in6_pktinfo` and `struct cmsghdr` test the item before they read it.
- **An assert that held without the call that it was about:** `pthread_cond_t`, `posix_spawnattr_t`, `struct sigstack`, `struct osockaddr`, `in6addr_any` and `struct cmsghdr`.
- **A comment or a printed text that was wrong:** `struct rusage` (user time alone), `struct dirent` (`readdir(3)`: a name may pass 255 bytes), `fsid_t` (a btrfs subvolume has an ID of its own), `struct iovec`, `struct ip_opts`, `in6addr_any`; and `sigval_t` counted without `atomic` in what a timer runs as a thread. `EAGAIN` replaced the descriptor's flags where it should add one.

**The second review** (two reviewers) found two more asserts that did not test what their comments say, both in `std::posix::socket`: `struct cmsghdr` now sends through the received descriptor and reads the byte at the other end, and `struct osockaddr` sets an address and tests its bytes. The example of `EADDRINUSE` now asserts that the first `bind` failed, and those of `struct hostent` and `pthread_key_t` use nothing after a failed call.

**A corrected fact:** the texts of `struct ip_opts` and of its `ip_dst` said only what glibc's header says. Linux takes and gives the bytes of `ip_opts` alone, and a `setsockopt` with the whole struct fails with `EINVAL`, so the texts say so now. The third review found the struct's own text; it had no other blocking finding.

**A second corrected fact:** the control message that `IP_RECVOPTS` turns on has the type `IP_RECVOPTS`, and that of `IP_RETOPTS` the type `IP_RETOPTS`, not `IP_OPTIONS`, as `ip(7)` says and the texts said. A C program that receives such a packet on Linux 6.18 shows it.

**After the reviews,** the examples of `ENOENT` and `struct dirent64` got an `if` around the use of a pointer that a release build could find null. With these, `lib/` adds 2,414 lines, 14 over the plan's limit.

**Left for the user:** about 40 examples from before this branch declare `int ends[2];` or `int pair[2];` in the same way, and those of `select` and of the timer functions guard with an `assert` alone. `sigstack`'s has the assert that tests nothing.
