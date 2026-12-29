# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"
ulimit -c 0

# Mocks and access to statics in cove test (spec 7.8, 7.9, docs/std/test.md). The totals are fixed. The last part
# removes the mocks from the same tests, so that a test that would pass without its mock fails here.
mkdir sensor
cat >sensor/sensor.h <<'C'
#pragma once
int sensor_read(int id);
extern int sensor_count;
int sensor_twice(int id);
int sensor_log(const char *format, ...);
__attribute__((const)) int sensor_scale(int x);
void sensor_fatal(void) __attribute__((noreturn));
_Noreturn void sensor_stop(void);
[[noreturn]] void sensor_halt(void);
[[gnu::noreturn]] void sensor_park(void);
#define SENSOR_READ(id) sensor_read(id)
static inline int sensor_peek(int id) { return sensor_read(id) + 1; }
C
cat >sensor/sensor.c <<'C'
#include "sensor.h"
#include <stdlib.h>
int sensor_read(int id) { return id; }
int sensor_twice(int id) { return sensor_read(id) * 2; }
int sensor_log(const char *format, ...) { (void)format; return 1; }
int sensor_version(void) { return 1; }    // declared only by dep.cove's binding
int sensor_scale(int x) { return x; }
void sensor_fatal(void) { exit(3); }
void sensor_stop(void) { exit(3); }
void sensor_halt(void) { exit(3); }
void sensor_park(void) { exit(3); }
C
"${CC:-cc}" -std=c2x -c sensor/sensor.c -o sensor/sensor.o
cat >cove.project <<'TOML'
[project]
name = "app"
[build]
cflags = ["-Isensor"]
ldflags = ["sensor/sensor.o"]
TOML

cat >source/dep.cove <<'COVE'
import std::io;
import std::ops;
import std::list;
import std::bitset;
import std::heap;
import std::libc::varargs;
import c "sensor.h";
import c "stdio.h";
import c "stdlib.h";
import c "string.h";
import c "time.h";
import c "unistd.h";
import c "sys/stat.h";
import c "pthread.h" link "pthread";

struct Conn {
    int fd;
}

impl Conn {
    int send(int n) { return self.fd + n; }
    int send_twice(int n) { return self.send(n) + self.send(n); }
}

trait Read { int take() const; }
trait Peek { int take() const; }

impl Read for Conn { int take() const { return 1; } }
impl Peek for Conn { int take() const { return 2; } }
impl ops::Eq for Conn { bool equals(const Self *other) const { return self.fd == other.fd; } }

trait Pick { U pick<U>(U x) const; }

impl Pick for Conn { U pick<U>(U x) const { return x; } }

struct B<T> {
    T value;
}

impl<T> B<T> {
    U conv<U>(U x) const { return x; }
}

typedef const char *Text;

impl Text {
    int width() { return *self == nullptr ? 0 : 1; }
}

struct Box<T> {
    T value;
}

impl<T> Box<T> {
    T get() const { return self.value; }
    (T, bool) checked() const { return self.value, true; }
}

impl Box<char> {
    char get() const { return 'o'; }
}

int plain(int x) { return x + 1; }
inline int hinted(int x) { return x + 1; }
(int, bool) parse(int x) { return x, true; }
int unnamed(int) { return 1; }
int calls;
void effect(int n) { calls += n; }
T twice<T>(T x) { return x; }
T apply<T>(T x, inline T (*f)(T)) { return f(x); }
(T, bool) pair<T>(T x) { return x, true; }
int read_of<T: Read>(const T *x) { return x.take(); }
T held<T>(const Box<T> *box) { return box.get(); }
(int, bool) maybe(int) { return 1, true; }
[[export("sensor_version")]] int version();

static int seen;
static int hidden(int x) { return x + 1; }
static inline int hidden_inline(int x) { return hidden(x); }
static int squared(int x) { return x * x; }
static (int, bool) hidden_pair(int x) { return x, true; }
static int hidden_count(const char *format, ...args) {
    (void)args;

    return (int)strlen(format);
}
static T hidden_same<T>(T x) {
    seen++;

    return x;
}
static int limit = 5;
static const int weights[] = { 1, 2, 3 };
static int grid[2][3] = { { 1, 2, 3 }, { 4, 5, 6 } };
static const int cap = 4;
static thread_local int depth = 1;
static int (*const table[])(int) = { plain };

int via_plain() { return plain(1); }
int via_hinted() { return hinted(14); }
int via_table() { return table[0](1); }
int via_pointer() {
    int (*f)(int) = &plain;

    return f(1);
}
int via_forced() {
    [[inline]] int a = plain(1);
    [[inline]] int b = squared(2);

    return a + b - 4;
}
int via_hidden() { return hidden(1); }
int via_hidden_inline() { return hidden_inline(1); }
int via_hidden_same() { return hidden_same<int>(3); }
bool in_limit(int n) { return n <= limit && n < cap * grid[1][2] && depth > 0 && n < weights[2] * 8; }
int via_method() {
    Conn c = { 3 };

    return c.send_twice(1);
}
int via_bound() {
    Conn c = { 3 };

    return read_of<Conn>(&c);
}
bool via_operator() {
    Conn a = { 1 };
    Conn b = { 1 };

    return a == b;
}
int via_conv() {
    B<long> b = { 1 };

    return b.conv<int>(5);
}
int via_pick() {
    Conn c = { 3 };

    return c.pick<int>(5);
}
int via_text() {
    Text t = "x";

    return t.width();
}
int via_twice() { return twice<int>(7); }
int via_twice_forced() {
    [[inline]] int a = twice<int>(7);

    return a;
}
int via_apply() { return apply<int>(1, plain); }
int via_box() {
    Box<int> b = { 4 };

    return b.get();
}
char via_box_char() {
    Box<char> b = { 'b' };

    return held<char>(&b);
}
int via_checked() {
    Box<int> b = { 4 };
    [[inline]] int v, bool ok = b.checked();

    return ok ? v : -1;
}
int via_parse() {
    int v, bool ok = parse(3);

    return ok ? v : -1;
}
int via_parse_forced() {
    [[inline]] int v, bool ok = parse(3);

    return ok ? v : -1;
}
int via_pair() {
    int v, bool ok = pair<int>(3);

    return ok ? v : -1;
}
int via_hidden_pair() {
    int v, bool ok = hidden_pair(3);

    return ok ? v : -1;
}
int via_unnamed() { return unnamed(0); }
int via_maybe() {
    int v, bool ok = maybe(0);

    return ok ? v : -1;
}
[[gnu::format(printf, 2, 0)]] int vformat(char *out, const char *format, va_list args) {
    return vsnprintf(out, 8, format, args);
}
[[gnu::format(printf, 2, 3)]] int formatted(char *out, const char *format, ...args) {
    return vformat(out, format, args);
}
int via_format() {
    char out[8];

    return formatted(out, "%d", 5);
}
int via_version() { return version(); }
int via_atoi() { return atoi("1"); }
inline int via_abs(int x) { return abs(x); }
long via_time() { return (long)time(nullptr); }
int via_write() { return (int)write(1, "", 0); }
int via_strlen(const char *s) { return (int)(strlen(s) + strlen(s)); }
int via_scale(int x) { return sensor_scale(x) + sensor_scale(x); }
int via_log() { return sensor_log("%d", 1); }
int via_peek() { return sensor_peek(1); }
int via_macro() { return SENSOR_READ(1); }
int via_library() { return sensor_twice(1); }
int via_stat() {
    struct stat info = {};

    return stat("/", &info);
}
int shadow(int time) { return time; }
bool can_open() {
    io::File *f, io::Error e = io::open_file("/dev/null", io::READ);

    if (e.failed()) {
        return false;
    }

    (void)f.close();

    return true;
}
bool can_push() {
    list::List<int> v = {};
    bool pushed = !v.push(1).failed();
    v.free();

    return pushed;
}
// Each calls a function of std that has a twin for the caller's line, which a mock of the function replaces too.
int via_at(const list::List<int> *v) { return *v.at(0); }
int via_subscript(const list::List<int> *fixed) { return (*fixed)[0]; }
int via_at_mut(list::List<int> *v) { return (*v)[0]; }
int via_forced_at(const list::List<int> *v) {
    [[inline]] const int *p = v.at(0);

    return *p;
}
T first_of<T>(const list::List<T> *v) { return (*v)[0]; }
bool via_insert_at(list::List<int> *v) { return v.insert(0, 1).failed(); }
int via_remove(list::List<int> *v) { return v.remove(0); }
int via_swap_remove(list::List<int> *v) { return v.swap_remove(0); }
void via_set_insert(bitset::BitSet *s) { s.insert(3); }
void via_push_last(heap::Slice<int> items) { heap::push_last<int>(items); }
static void *thread_body([[maybe_unused]] void *arg) {
    calls = plain(1);

    return nullptr;
}
int via_thread() {
    pthread_t thread;

    if (pthread_create(&thread, nullptr, thread_body, nullptr) != 0) {
        return -1;
    }

    pthread_join(thread, nullptr);

    return calls;
}
COVE

cat >source/names.cove <<'COVE'
import c "stdlib.h";
import c "time.h";
import c "unistd.h";

struct Reading {
    int time;
}

int atoi(const char *text) { return text[0] - '0'; }

int same_names() {
    enum { abs = 3 };
    int write = 1;
    Reading reading = { .time = 7 };

    return abs + write + reading.time + atoi("4");
}
COVE

cat >source/mocking.cove <<'COVE'
import dep;
import std::test;

static int eight([[maybe_unused]] int x) { return 8; }

// A helper module of the tests may mock too.
void mock_plain() { test::mock(dep::plain, eight); }
COVE

cat >source/untouched.cove <<'COVE'
static int step(int x) { return x * 3; }

int untouched(int x) { return step(x) + 1; }
COVE

cat >source/statics_test.cove <<'COVE'
import dep { hidden, hidden_pair };
import untouched;
import names;
import std::mem;
import std::test;

// Passes with and without hooks: the statics, and every function as it is when no test has mocked it.
[[test]] void statics() {
    test::equal<int>(hidden(41), 42);
    test::equal<int>(dep::hidden_inline(1), 2);
    test::equal<int>(dep::hidden_count("ab"), 2);
    int v, bool ok = hidden_pair(5);
    test::check(ok && v == 5);
    test::equal<int>(dep::squared(4), 16);
    int before = dep::seen;
    test::equal<int>(dep::hidden_same<int>(3), 3);
    test::equal<int>(dep::seen, before + 1);
    test::equal<int>(dep::weights[2] + dep::grid[1][0] + dep::cap + dep::depth, 12);
    dep::limit = 1;
    test::check(!dep::in_limit(2));
    test::equal<int>(untouched::untouched(1), 4);
    test::equal<int>(names::same_names(), 15);
    test::check(mem::heap_functions.allocate == mem::_heap_allocate);
    test::check(mem::failing_functions.allocate == mem::failing_allocate);
}

[[test]] void nothing_leaks() {
    test::equal<int>(dep::via_plain() + dep::via_method() + dep::via_twice() + dep::via_parse(), 20);
    test::equal<int>(dep::via_version() + dep::via_atoi() + dep::via_abs(-1), 3);
    test::equal<int>(dep::shadow(7), 7);
}
COVE

cat >source/mocks_test.cove <<'COVE'
import dep;
import mocking;
import names;
import std::test;
import std::error;
import std::bitset;
import std::heap;
import std::io;
import std::list;
import c "stdarg.h";
import c "sensor.h";
import c "stdio.h";
import c "stdlib.h";
import c "string.h";
import c "time.h";
import c "unistd.h";
import c "sys/stat.h";

typedef const char *CText;

static int fake_calls;

static int no_format([[maybe_unused]] char *out, [[maybe_unused]] size_t n, [[maybe_unused]] const char *format, [[maybe_unused]] va_list args) { return 0; }
static int vformat_nine([[maybe_unused]] char *out, [[maybe_unused]] const char *format, [[maybe_unused]] va_list args) { return 9; }
static int nine([[maybe_unused]] int x) { return 9; }
static int apply_nine([[maybe_unused]] int x, [[maybe_unused]] int (*f)(int)) { return 9; }
static int (*const nine_ptr)(int) = nine;
static int nine_of_none() { return 9; }
static int counted([[maybe_unused]] int x) {
    fake_calls++;

    return 9;
}
static int hundred([[maybe_unused]] dep::Conn *c, [[maybe_unused]] int n) { return 100; }
static int conv_nine([[maybe_unused]] const dep::B<long> *b, [[maybe_unused]] int x) { return 9; }
static int pick_nine([[maybe_unused]] const dep::Conn *c, [[maybe_unused]] int x) { return 9; }
static int forty([[maybe_unused]] const dep::Conn *c) { return 40; }
static bool never([[maybe_unused]] const dep::Conn *a, [[maybe_unused]] const dep::Conn *b) { return false; }
static int wide([[maybe_unused]] CText *text) { return 80; }
static int box_forty([[maybe_unused]] const dep::Box<int> *b) { return 40; }
static char box_x([[maybe_unused]] const dep::Box<char> *b) { return 'x'; }
static (int, bool) box_fake([[maybe_unused]] const dep::Box<int> *b) { return 40, true; }
static (int, bool) refuses([[maybe_unused]] int x) { return 0, false; }
static (io::File *, error::Error) no_file([[maybe_unused]] io::Str path, [[maybe_unused]] io::Mode mode) {
    return nullptr, (error::Error){ error::UNKNOWN, error::STD };
}
static void record(int n) { fake_calls = n; }
static int text_nine([[maybe_unused]] const char *s) { return 9; }
static time_t at_100([[maybe_unused]] time_t *t) { return 100; }
static ssize_t no_write([[maybe_unused]] int fd, [[maybe_unused]] const void *p, [[maybe_unused]] size_t n) { return -1; }
static size_t counted_length([[maybe_unused]] const char *s) {
    fake_calls++;

    return 10;
}
static int log_nine([[maybe_unused]] const char *format, ...) { return 9; }
static int no_stat([[maybe_unused]] const char *path, [[maybe_unused]] struct stat *info) { return -1; }
static void *no_memory([[maybe_unused]] size_t size) { return nullptr; }
static void *no_resize([[maybe_unused]] void *p, [[maybe_unused]] size_t size) { return nullptr; }
static int number = 9;
static const int *at_nine([[maybe_unused]] const list::List<int> *v, [[maybe_unused]] size_t i) { return &number; }
static int *at_mut_nine([[maybe_unused]] list::List<int> *v, [[maybe_unused]] size_t i) { return &number; }
static error::Error no_insert([[maybe_unused]] list::List<int> *v, [[maybe_unused]] size_t i, [[maybe_unused]] int x) {
    return (error::Error){ error::UNKNOWN, error::STD };
}
static int remove_nine([[maybe_unused]] list::List<int> *v, [[maybe_unused]] size_t i) { return 9; }
static void record_insert([[maybe_unused]] bitset::BitSet *s, size_t i) { fake_calls = (int)i; }
static void record_push(heap::Slice<int> items) { fake_calls = (int)items.len; }

/** What `f` gives for a list of 1 alone, which `at`, `at_mut` and the removals read. */
static int of_one(int (*f)(list::List<int> *)) {
    list::List<int> v = {};
    defer v.free();
    test::check(!v.push(1).failed());

    return f(&v);
}

static int plain_spy(int x) {
    test::unmock(dep::plain);
    int real = dep::plain(x);
    test::mock(dep::plain, plain_spy);

    return real + 100;
}

[[test]] void function() { test::mock(dep::plain, nine); test::equal<int>(dep::via_plain(), 9); }
[[test]] void fake_pointer() { test::mock(dep::plain, nine_ptr); test::equal<int>(dep::via_plain(), 9); }
[[test]] void inline_function() { test::mock(dep::hinted, nine); test::equal<int>(dep::via_hinted(), 9); }
[[test]] void forced() { test::mock(dep::plain, nine); test::equal<int>(dep::via_forced(), 9); }
[[test]] void forced_static() { test::mock(dep::squared, nine); test::equal<int>(dep::via_forced(), 7); }
[[test]] void pointer() { test::mock(dep::plain, nine); test::equal<int>(dep::via_pointer(), 9); }
[[test]] void table() { test::mock(dep::plain, nine); test::equal<int>(dep::via_table(), 9); }
[[test]] void thread() { test::mock(dep::plain, nine); test::equal<int>(dep::via_thread(), 9); }
[[test]] void void_function() {
    test::mock(dep::effect, record);
    dep::effect(4);
    test::check(fake_calls == 4 && dep::calls == 0);
}
[[test]] void static_function() { test::mock(dep::hidden, nine); test::equal<int>(dep::via_hidden(), 9); }
[[test]] void static_inline() { test::mock(dep::hidden_inline, nine); test::equal<int>(dep::via_hidden_inline(), 9); }
[[test]] void static_generic() { test::mock(dep::hidden_same<int>, nine); test::equal<int>(dep::via_hidden_same(), 9); }
[[test]] void unnamed() { test::mock(dep::unnamed, nine); test::equal<int>(dep::via_unnamed(), 9); }
[[test]] void method() { test::mock(dep::Conn::send, hundred); test::equal<int>(dep::via_method(), 200); }
[[test]] void trait_method() { test::mock(dep::Conn::dep::Read::take, forty); test::equal<int>(dep::via_bound(), 40); }
[[test]] void operator() { test::mock(dep::Conn::equals, never); test::check(!dep::via_operator()); }
[[test]] void own_type_arguments() { test::mock(dep::B<long>::conv<int>, conv_nine); test::equal<int>(dep::via_conv(), 9); }
[[test]] void trait_own_type_arguments() {
    test::mock(dep::Conn::dep::Pick::pick<int>, pick_nine);
    test::equal<int>(dep::via_pick(), 9);
}
[[test]] void pointer_method() { test::mock(CText::width, wide); test::equal<int>(dep::via_text(), 80); }
[[test]] void generic() { test::mock(dep::twice<int>, nine); test::equal<int>(dep::via_twice(), 9); }
[[test]] void forced_generic() { test::mock(dep::twice<int>, nine); test::equal<int>(dep::via_twice_forced(), 9); }
[[test]] void inline_parameter() { test::mock(dep::apply<int>, apply_nine); test::equal<int>(dep::via_apply(), 9); }
[[test]] void generic_method() { test::mock(dep::Box<int>::get, box_forty); test::equal<int>(dep::via_box(), 40); }
[[test]] void hiding_method() { test::mock(dep::Box<char>::get, box_x); test::equal<char>(dep::via_box_char(), 'x'); }
[[test]] void results() { test::mock(dep::parse, refuses); test::equal<int>(dep::via_parse(), -1); }
[[test]] void forced_results() { test::mock(dep::parse, refuses); test::equal<int>(dep::via_parse_forced(), -1); }
[[test]] void static_results() { test::mock(dep::hidden_pair, refuses); test::equal<int>(dep::via_hidden_pair(), -1); }
[[test]] void generic_results() { test::mock(dep::pair<int>, refuses); test::equal<int>(dep::via_pair(), -1); }
[[test]] void forced_generic_results() { test::mock(dep::Box<int>::checked, box_fake); test::equal<int>(dep::via_checked(), 40); }
[[test]] void std_results() { test::mock(io::open_file, no_file); test::check(!dep::can_open()); }
[[test]] void std_twin() {
    test::mock(list::List<int>::at, at_nine);
    list::List<int> none = {};
    test::equal<int>(dep::via_at(&none), 9);
}
[[test]] void std_twin_of_a_subscript() {
    test::mock(list::List<int>::at, at_nine);
    list::List<int> none = {};
    test::equal<int>(dep::via_subscript(&none), 9);
}
[[test]] void std_twin_in_a_copy() {
    test::mock(list::List<int>::at, at_nine);
    list::List<int> none = {};
    test::equal<int>(dep::first_of<int>(&none), 9);
}
[[test]] void std_twin_forced() {
    test::mock(list::List<int>::at, at_nine);
    list::List<int> none = {};
    test::equal<int>(dep::via_forced_at(&none), 9);
}
[[test]] void std_twin_of_a_mutable_subscript() {
    test::mock(list::List<int>::at_mut, at_mut_nine);
    test::equal<int>(of_one(dep::via_at_mut), 9);
}
[[test]] void std_twin_of_insert() {
    test::mock(list::List<int>::insert, no_insert);
    list::List<int> v = {};
    defer v.free();
    test::check(dep::via_insert_at(&v));
}
[[test]] void std_twin_of_remove() {
    test::mock(list::List<int>::remove, remove_nine);
    test::equal<int>(of_one(dep::via_remove), 9);
}
[[test]] void std_twin_of_swap_remove() {
    test::mock(list::List<int>::swap_remove, remove_nine);
    test::equal<int>(of_one(dep::via_swap_remove), 9);
}
[[test]] void std_twin_unmocked() {
    test::mock(list::List<int>::remove, remove_nine);
    test::check(of_one(dep::via_remove) == 9);
    test::unmock(list::List<int>::remove);
    test::equal<int>(of_one(dep::via_remove), 1);
}
[[test]] void std_twin_of_a_set() {
    test::mock(bitset::BitSet::insert, record_insert);
    bitset::BitSet none = {};
    dep::via_set_insert(&none);
    test::equal<int>(fake_calls, 3);
}
[[test]] void std_twin_of_a_function() {
    test::mock(heap::push_last<int>, record_push);
    int two[] = { 2, 1 };
    dep::via_push_last(two);
    test::check(fake_calls == 2 && two[0] == 2);
}
[[test]] void binding() { test::mock(dep::version, nine_of_none); test::equal<int>(dep::via_version(), 9); }
[[test]] void c_function() { test::mock(atoi, text_nine); test::equal<int>(dep::via_atoi(), 9); }
[[test]] void c_in_inline() { test::mock(abs, nine); test::equal<int>(dep::via_abs(-1), 9); }
[[test]] void c_clock() { test::mock(time, at_100); test::equal<long>(dep::via_time(), 100); }
[[test]] void c_syscall() { test::mock(write, no_write); test::equal<int>(dep::via_write(), -1); }
[[test]] void c_variadic() { test::mock(sensor_log, log_nine); test::equal<int>(dep::via_log(), 9); }
[[test]] void c_header_inline() { test::mock(sensor_peek, nine); test::equal<int>(dep::via_peek(), 9); }
[[test]] void c_and_struct_name() { test::mock(stat, no_stat); test::equal<int>(dep::via_stat(), -1); }
[[test]] void c_pure() {
    test::mock(strlen, counted_length);
    test::equal<int>(dep::via_strlen("xy"), 20);
    test::equal<int>(fake_calls, 2);
}
[[test]] void c_const() {
    test::mock(sensor_scale, counted);
    test::equal<int>(dep::via_scale(1), 18);
    test::equal<int>(fake_calls, 2);
}
[[test]] void no_allocation() {
    test::mock(malloc, no_memory);
    test::mock(realloc, no_resize);
    test::check(!dep::can_push());
}
[[test]] void c_format() { test::mock(vsnprintf, no_format); test::equal<int>(dep::via_format(), 0); }
[[test]] void format() { test::mock(dep::vformat, vformat_nine); test::equal<int>(dep::via_format(), 9); }
[[test]] void unnamed_results() { test::mock(dep::maybe, refuses); test::equal<int>(dep::via_maybe(), -1); }
[[test]] void in_helper_module() {
    mocking::mock_plain();
    test::equal<int>(dep::via_plain(), 8);
}
[[test]] void c_names_elsewhere() {
    test::mock(atoi, text_nine);
    test::mock(abs, nine);
    test::mock(write, no_write);
    test::equal<int>(dep::via_atoi() + names::same_names(), 24);
}
[[test]] void spy() {
    test::mock(dep::plain, plain_spy);
    test::equal<int>(dep::via_plain() + dep::via_plain(), 204);
}
[[test]] void unmocked() {
    test::mock(dep::plain, nine);
    test::check(dep::via_plain() == 9);
    test::unmock(dep::plain);
    test::equal<int>(dep::via_plain(), 2);
}
[[test]] void c_calls_c() {
    test::mock(sensor_read, nine);
    test::equal<int>(dep::via_macro() + dep::via_library(), 3);    // a limit: both still call the real one
    test::equal<int>(sensor_read(1), 9);
}
COVE

STRICT=(--cflag -pedantic-errors --cflag -Werror --cflag -Wall --cflag -Wextra --cflag -Wstrict-prototypes
    --cflag -Wmissing-prototypes --cflag -Wmissing-declarations --cflag -Wold-style-definition
    --cflag -Wredundant-decls --cflag -Wcast-qual --cflag -Wwrite-strings --cflag -Wundef --cflag -Wformat=2)

# expect TEXT: the last run's output contains TEXT.
expect() {
    [[ $out == *"$1"* ]] || { printf 'no "%s" in:\n%.5000s\n' "$1" "$out" >&2; return 1; }
}

mocked=$(grep -c '^\[\[test\]\]' source/mocks_test.cove)

# The optimized debug build is linked with LTO, as clang needs the flag at the link too.
for options in "" "--cflag -O2" "--release"; do
    cp cove.project project.keep

    if [ "$options" = "--cflag -O2" ]; then
        printf '[profile.debug]\nlto = true\n' >>cove.project
    fi

    # $options is unquoted on purpose: it holds zero or more separate options.
    out=$(timeout 90 "$COVE" test $options --timeout 5 "${STRICT[@]}" 2>&1 </dev/null) || true
    cp project.keep cove.project

    if [ "$options" = --release ]; then
        expect "2 passed, 0 failed, $mocked skipped"
        expect "skipped: mocks are off under --release"
        test "$(cat build/release-test/c/*.c build/release-test/c/*.h | grep -c '__mock__')" = 0
    else
        expect "$((mocked + 2)) passed, 0 failed, 0 skipped"
    fi
done

# A module with no mocked function has the C it has without mocks, and a changed set of mocks rebuilds.
"$COVE" test >/dev/null
cp build/debug-test/c/untouched.c untouched.c
cp source/mocks_test.cove mocks.keep

# The same tests without their mocks: all fail.
sed -i 's/test::mock([^;]*);//; s/mocking::mock_plain();//' source/mocks_test.cove
out=$("$COVE" test 2>/dev/null) || true
expect "2 passed, $mocked failed, 0 skipped"
cmp untouched.c build/debug-test/c/untouched.c
cp mocks.keep source/mocks_test.cove
"$COVE" test >passing
grep -q "^$((mocked + 2)) passed" passing

# The example of docs/std/test.md.
mkdir -p example/source
printf '[project]\nname = "example"\n' >example/cove.project
cat >example/source/net.cove <<'COVE'
import c "time.h";

struct Conn {
    int fd;
}

impl Conn {
    int send(int n) { return self.fd + n; }
}

int send_twice() {
    Conn c = { 3 };

    return c.send(1) + c.send(2);
}

long uptime() { return time(nullptr) - 100; }

static int retries(int failures) { return failures + 1; }
COVE
cat >example/source/net_test.cove <<'COVE'
import net;
import std::test;
import c "time.h";

static int hundred([[maybe_unused]] net::Conn *c, [[maybe_unused]] int n) { return 100; }
static time_t at_200([[maybe_unused]] time_t *t) { return 200; }

[[test]] void sends_twice() {
    test::mock(net::Conn::send, hundred);    // a method
    test::equal<int>(net::send_twice(), 200);
}

[[test]] void reads_the_clock() {
    test::mock(time, at_200);                // a C function
    test::equal<long>(net::uptime(), 100);
}

[[test]] void white_box() {
    test::equal<int>(net::retries(41), 42);  // a static function
}
COVE
(cd example && "$COVE" test "${STRICT[@]}" | grep -q '^3 passed, 0 failed, 0 skipped$')
(cd example && "$COVE" test --release "${STRICT[@]}" | grep -q '^1 passed, 0 failed, 2 skipped$')

# std::test reports under mocks of what it and what it calls use.
mkdir -p runtime/source
cd runtime
printf '[project]\nname = "runtime"\n' >cove.project
cat >source/runtime_test.cove <<'COVE'
import std::test;
import std::error;
import c "stdio.h";
import c "stdlib.h";
import c "string.h";
import c "stdarg.h";
import c "unistd.h";

static int no_print([[maybe_unused]] FILE *f, [[maybe_unused]] const char *format, ...) { return 0; }
static int no_format([[maybe_unused]] char *out, [[maybe_unused]] size_t n, [[maybe_unused]] const char *format, ...) { return 0; }
static int no_vformat([[maybe_unused]] char *out, [[maybe_unused]] size_t n, [[maybe_unused]] const char *format, [[maybe_unused]] va_list args) { return 0; }
static size_t no_length([[maybe_unused]] const char *s) { return 0; }
static int all_equal([[maybe_unused]] const void *a, [[maybe_unused]] const void *b, [[maybe_unused]] size_t n) { return 0; }
static ssize_t no_write([[maybe_unused]] int fd, [[maybe_unused]] const void *p, [[maybe_unused]] size_t n) { return -1; }
static void *no_memory([[maybe_unused]] size_t size) { return nullptr; }
static char *no_text([[maybe_unused]] int code) { return nullptr; }
static bool succeeds([[maybe_unused]] const error::Error *e) { return false; }
static const char *no_message([[maybe_unused]] const error::Error *e) { return nullptr; }

static void mock_all() {
    test::mock(fprintf, no_print);
    test::mock(snprintf, no_format);
    test::mock(vsnprintf, no_vformat);
    test::mock(strlen, no_length);
    test::mock(memcmp, all_equal);
    test::mock(write, no_write);
    test::mock(malloc, no_memory);
    test::mock(strerror, no_text);
    test::mock(error::Error::failed, succeeds);
    test::mock(error::Error::message, no_message);
}

[[test]] void check_fails() { mock_all(); test::check(test::opaque<int>(1) == 2); }
[[test]] void checkf_fails() { mock_all(); test::checkf(test::opaque<int>(1) == 2, "case %d", 7); }
[[test]] void equal_fails() { mock_all(); test::equal<int>(test::opaque<int>(250), 100); }
[[test]] void text_fails() { mock_all(); test::equal_text("a", "b"); }
[[test]] void c_text_fails() { mock_all(); test::equal_c_text("cd", "ef"); }
[[test]] void error_fails() { mock_all(); test::succeeded((error::Error){ 2, error::ERRNO }); }
COVE
out=$("$COVE" test 2>&1) || true
expect "0 passed, 6 failed, 0 skipped"
expect "case 7"
expect "got: 250"
expect 'got: "a" (1 bytes)'
expect 'got: "cd" (2 bytes)'
expect "error: (null)"
cd ..

# What cannot be mocked. The checker's errors come together, so one file holds them.
mkdir -p refused/source
cd refused
printf '[project]\nname = "refused"\n[build]\ncflags = ["-I../sensor"]\n' >cove.project
cat >source/lib.cove <<'COVE'
[[gnu::pure]] int pure_fn(int x) { return x; }
[[gnu::const]] int const_fn(int x) { return x; }
[[gnu::malloc]] void *malloc_fn() { return nullptr; }
[[gnu::returns_nonnull]] int *nonnull_fn() { return nullptr; }
[[unsequenced]] int unsequenced_fn(int x) { return x; }
[[reproducible]] int reproducible_fn(int x) { return x; }
[[gnu::__const__]] int wrapped_fn(int x) { return x; }
[[gnu::leaf]] int leaf_fn(int x) { return x; }
[[gnu::alloc_size(1)]] void *alloc_size_fn(int n) { (void)n; return nullptr; }
[[gnu::assume_aligned(16)]] void *aligned_fn() { return nullptr; }
int counter;
enum { RED };
[[noreturn]] void stops() { while (true) {} }
int count(const char *format, ...args) { (void)args; return format == nullptr; }
(int, bool) parse(int x) { return x, true; }
T twice<T>(T x) { return x; }
trait Tr { int m() const; }
struct S { int v; }
impl Tr for S { int m() const { return 1; } }
COVE
cat >source/refused_test.cove <<'COVE'
import lib;
import std::test;
import c "sensor.h";
import c "stdlib.h";

static int nine([[maybe_unused]] int x) { return 9; }
static (long, bool) other([[maybe_unused]] int x) { return 1, true; }

static void mock_copy<T>() { test::unmock(lib::twice<T>); }

[[test]] void refused() {
    int local = 0;
    test::mock(lib::pure_fn, nine);
    test::mock(lib::const_fn, nine);
    test::unmock(lib::malloc_fn);
    test::unmock(lib::nonnull_fn);
    test::unmock(lib::unsequenced_fn);
    test::unmock(lib::reproducible_fn);
    test::unmock(lib::wrapped_fn);
    test::unmock(lib::leaf_fn);
    test::unmock(lib::alloc_size_fn);
    (test::unmock)(lib::aligned_fn);
    test::unmock(lib::counter);
    test::unmock(lib::RED);
    test::unmock(sensor_count);
    test::unmock(lib::stops);
    test::unmock(lib::count);
    test::unmock(exit);
    test::unmock(sensor_fatal);
    test::unmock(sensor_stop);
    test::unmock(sensor_halt);
    test::unmock(sensor_park);
    test::unmock(SENSOR_READ);
    test::unmock(__builtin_abs);
    test::unmock(local);
    test::unmock(strlen);
    test::unmock(lib::Tr::m);
    test::mock(lib::parse, other);
    test::unmock(nine(1));
    mock_copy<int>();
}
COVE
out=$("$COVE" test 2>&1) && false

for name in pure_fn const_fn malloc_fn nonnull_fn unsequenced_fn reproducible_fn wrapped_fn leaf_fn alloc_size_fn \
    aligned_fn stops; do
    expect "cannot mock 'lib::$name': an attribute tells the C compiler"
done

for name in exit sensor_fatal sensor_stop sensor_halt sensor_park; do
    expect "cannot mock '$name': it does not return"
done

for name in lib::counter lib::RED sensor_count; do
    expect "cannot mock '$name': it is not a function"
done

expect "cannot mock 'lib::count': it takes a variable number of arguments"
expect "cannot mock 'SENSOR_READ': it is a macro"
expect "cannot mock '__builtin_abs': Cove sees no C function of that name"
expect "cannot mock 'local': Cove sees no C function of that name"
# strlen is in the test file's C, through std::test's imports, though no header of its own makes it visible: it is
# typed, so it can be mocked, with the warning that names the module to import (spec 2.4).
expect "'strlen' is not visible here; module"
[[ $out != *"cannot mock 'strlen'"* ]]
expect "'lib::Tr::m' must be called"
[[ $out != *"cannot mock 'lib::Tr::m'"* ]]

expect "a generic's copy is mocked only outside generic functions"
expect "must be the name of a function of type"
expect "work only in cove test"
cd ..

# A function that optimization makes a macro, as glibc does toupper, is still only skipped under --release.
mkdir -p optimized/source
printf '[project]\nname = "optimized"\n' >optimized/cove.project
printf 'int fast(int x);\n#ifdef __OPTIMIZE__\n#define fast(x) ((x) + 0)\n#endif\n' >optimized/source/fast.h
printf 'import std::test;\nimport c "fast.h";\n\n[[test]] void t() { test::unmock(fast); }\n' >optimized/source/fast_test.cove
(cd optimized && "$COVE" test --release | grep -q '^0 passed, 0 failed, 1 skipped$')

# mock in parentheses is still mock, and a name that only contains _Noreturn still returns.
mkdir -p spelled/source
printf '[project]\nname = "spelled"\n' >spelled/cove.project
printf 'static inline int read_Noreturn_flag(int x) { return x; }\n' >spelled/source/flag.h
cat >spelled/source/flag_test.cove <<'COVE'
import std::test;
import c "flag.h";

static int nine([[maybe_unused]] int x) { return 9; }

[[test]] void parenthesized() {
    (test::mock)(read_Noreturn_flag, nine);
    test::equal<int>(read_Noreturn_flag(1), 9);
    (test::unmock)(read_Noreturn_flag);
    test::equal<int>(read_Noreturn_flag(1), 1);
}
COVE
(cd spelled && "$COVE" test "${STRICT[@]}" | grep -q '^1 passed, 0 failed, 0 skipped$')

# Whether a C function returns is clang's answer, which the user's warning flags do not change, for a function whose
# parameter has a type Cove does not model too: its stand-in is spelled as libclang spells the type (spec 7.9). A fake
# may have an enum's underlying type, which C counts as compatible (C23 6.7.3.3).
mkdir -p returns/source
printf '[project]\nname = "returns"\n[build]\ncflags = ["-I../sensor"]\nldflags = ["../sensor/sensor.o"]\n' \
    >returns/cove.project
printf '#pragma once\nstatic inline void take_half(_Float16 h) { (void)h; }\nenum mode { SLOW, FAST };\nstatic inline enum mode mode_of(int id) { return id > 0 ? FAST : SLOW; }\n' \
    >returns/source/half.h
cat >returns/source/returns_test.cove <<'COVE'
import std::test;
import c "sensor.h";
import c "half.h";

static int nine([[maybe_unused]] int id) { return 9; }

static unsigned slow([[maybe_unused]] int id) { return 0; }

[[test]] void returning() {
    test::mock(mode_of, slow);
    test::equal<int>((int)mode_of(1), SLOW);
    test::mock(sensor_twice, nine);
    test::equal<int>(sensor_twice(1), 9);
    test::unmock(take_half);
}
COVE
(cd returns && "$COVE" test --cflag -Werror --cflag -Wno-return-type | grep -q '^1 passed, 0 failed, 0 skipped$')

# case_fails TEXT LIBRARY TEST: cove test fails with TEXT for source/lib.cove and source/lib_test.cove of these texts.
case_fails() {
    rm -rf case
    mkdir -p case/source
    printf '[project]\nname = "case"\n' >case/cove.project
    printf '%b' "$2" >case/source/lib.cove
    printf 'import lib;\nimport std::test;\nimport c "stdlib.h";\n%b' "$3" >case/source/lib_test.cove
    (cd case && fails "$1" "$COVE" test)
}

case_fails "'atoi' is mocked by a test, and a static initializer cannot follow a mock" \
    'import c "stdlib.h";\nstatic int (*const parse)(const char *) = atoi;\nint f() { return parse("1"); }\n' \
    'static int g([[maybe_unused]] const char *s) { return 9; }\n[[test]] void t() { test::mock(atoi, g); }\n'
case_fails "'atoi' is mocked by a test, and a static initializer cannot follow a mock" \
    'import c "stdlib.h";\nint f() {\n    static int (*const parse)(const char *) = atoi;\n    return parse("1");\n}\n' \
    'static int g([[maybe_unused]] const char *s) { return 9; }\n[[test]] void t() { test::mock(atoi, g); }\n'
# Beside another error, too.
case_fails "'atoi' is mocked by a test, and a static initializer cannot follow a mock" \
    'import c "stdlib.h";\nstatic int (*const parse)(const char *) = atoi;\nint f() { int n = 1; return n.missing + parse("1"); }\n' \
    'static int g([[maybe_unused]] const char *s) { return 9; }\n[[test]] void t() { test::mock(atoi, g); }\n'
case_fails "'S' has no method or static function named 'nothing'" 'struct S { int v; }\nimpl S { int get() { return 1; } }\n' \
    '[[test]] void t() { test::unmock(lib::S::nothing); }\n'
case_fails "which is static in its module" 'static int one() { return 1; }\ninline int f() { return one(); }\n' \
    '[[test]] void t() { test::equal<int>(lib::one(), 1); }\n'
case_fails "the fake must have the type of 'lib::f', 'int (int)', but it has 'long (long)'" 'int f(int x) { return x; }\n' \
    'static long g(long x) { return x; }\n[[test]] void t() { test::mock(lib::f, g); }\n'
# A reached static's declaration is printed in its module's header (spec 7.4, 7.9): one of anonymous struct type would
# define the struct again, one of inferred type has no type to declare, and one that names a static no test names would
# name an undeclared one.
case_fails "'hidden' is declared twice in the generated C, but its type defines a struct" \
    'static struct { int y; } hidden;\n' '[[test]] void t() { test::equal<int>(lib::hidden.y, 0); }\n'
case_fails "'counted' is declared twice in the generated C, but its type is inferred from its initializer" \
    'static auto counted = 5;\n' '[[test]] void t() { test::equal<int>(lib::counted, 5); }\n'
case_fails "'table' is static in its module, but the module's header prints it in the declaration of 'copy'" \
    'static int table[4];\nstatic int copy[sizeof table / sizeof table[0]];\n' \
    '[[test]] void t() { test::equal<int>(lib::copy[0], 0); }\n'
# A reached constant defined in place may name a static constant only if its types header defines it, which is known
# once every constant is checked: here one is in place through a variable, the other through a method call.
case_fails "'B' is static in its module, but the module's header prints it in the declaration of 'A'" \
    'static int table[4];\nconstexpr int B = (int)sizeof table;\nconstexpr int A = B * 2;\n' \
    '[[test]] void t() { test::equal<int>(lib::A, 32); }\n'
case_fails "'B' is static in its module, but the module's header prints it in the declaration of 'A'" \
    'struct S { int v; }\nimpl S { int get() const { return self.v; } }\nconstexpr int B = (int)sizeof(((S){ 1 }).get());\nconstexpr int A = B;\n' \
    '[[test]] void t() { test::equal<int>(lib::A, 4); }\n'
# A reached constant defined in place is defined in its module's header, after the prototype of the copy it calls; the
# header then includes the modules its copies need and declares the copies they call.
mkdir -p copied/source
printf '[project]\nname = "copied"\n' >copied/cove.project
printf 'int f(void) { return 3; }\n' >copied/source/other.cove
printf 'import other;\n\nint one<T>(void) { return (int)sizeof(T); }\nint two<T>(void) { return one<T>() * other::f(); }\nint table[4];\nstatic constexpr int K = (int)(sizeof table + sizeof(two<long>()));\n' >copied/source/lib.cove
printf 'import lib;\nimport std::test;\n\n[[test]] void t() { test::equal<int>(lib::K, 20); }\n' >copied/source/lib_test.cove
(cd copied && "$COVE" test "${STRICT[@]}" >/dev/null)
# Reached constants that name another module's variable or call its impl's function, and exported variables and
# functions whose type names one, another module's variable or an impl's function or method, its own module's too,
# come after the header's includes or the prototype they need; the modules import each other.
mkdir -p crossed/source
printf '[project]\nname = "crossed"\n' >crossed/cove.project
printf 'import lib;\nimport std::ops;\n\nint table[4];\nint first(void) { return lib::counts[0]; }\nstruct V { int x; }\nimpl ops::Add for V { V add(const V *o) const { return (V){ self.x + o.x }; } }\nimpl V { int get() const { return self.x; } }\n' \
    >crossed/source/other.cove
cat >crossed/source/lib.cove <<'COVE'
import other;
import std::ops;

static constexpr int K = (int)(sizeof other::table / sizeof other::table[0]);
int counts[K];
static constexpr int S = (int)sizeof((other::V){ 1 } + (other::V){ 2 });
int arr[sizeof other::table];
typeof(other::table) mine;
int sums[sizeof((other::V){ 1 } + (other::V){ 2 })];
int wide[sizeof((W){ 1 } + (W){ 2 })];
int m[sizeof((other::V){ 1 }.get())];
int t[sizeof(ops::Add::add(&(other::V){ 1 }, &(other::V){ 2 }))];
int r[sizeof((W){ 1 }.get())];
int g(typeof(other::table[0]) x) { return x; }
struct W { int x; }
impl ops::Add for W { W add(const W *o) const { return (W){ self.x + o.x }; } }
impl W { int get() const { return self.x; } }
COVE
cat >crossed/source/lib_test.cove <<'COVE'
import lib;
import std::test;

[[test]] void t() {
    test::equal<int>(lib::K, 4);
    test::equal<int>(lib::S, 4);
    test::equal<int>((int)sizeof lib::counts + (int)sizeof lib::arr + (int)sizeof lib::mine, 96);
    test::equal<int>((int)sizeof lib::sums + (int)sizeof lib::wide, 32);
    test::equal<int>((int)sizeof lib::m + (int)sizeof lib::t + (int)sizeof lib::r + lib::g(0), 48);
}
COVE
(cd crossed && "$COVE" test "${STRICT[@]}" >/dev/null)
case_fails "method 'take' of 'S' is defined by more than one trait" \
    'trait A { int take() const; }\ntrait B { int take() const; }\nstruct S { int v; }\nimpl A for S { int take() const { return 1; } }\nimpl B for S { int take() const { return 2; } }\n' \
    '[[test]] void t() { test::unmock(lib::S::take); }\n'

# The C name of an [[export]] Cove function names that function, so every call of it is mocked; a block-scope
# declaration of a C function names the C function; a deferred call is mocked; a mock in a forked child skips the test
# under --release.
mkdir -p named/source
printf '[project]\nname = "named"\n' >named/cove.project
printf 'long dep_now(void);\n' >named/source/dep_now.h
cat >named/source/dep.cove <<'COVE'
import c "stdlib.h";

[[export("dep_now")]] long now() { return 1; }

long twice_now() { return now() * 2; }

int parse(const char *s) {
    int atoi(const char *);

    return atoi(s);
}

void scratch() {
    char *p = malloc(1);
    defer free(p);
}
COVE
cat >named/source/dep_test.cove <<'COVE'
import dep;
import std::test;
import c "dep_now.h";
import c "stdlib.h";
import c "unistd.h";
import c "sys/wait.h";

static long five() { return 5; }

static int seven([[maybe_unused]] const char *s) { return 7; }

static int freed;

static void count_free([[maybe_unused]] void *p) { freed++; }

[[test]] void exported_by_c_name() {
    test::mock(dep_now, five);
    test::equal<long>(dep::twice_now(), 10);
}

[[test]] void declared_in_a_block() {
    test::mock(atoi, seven);
    test::equal<int>(dep::parse("1"), 7);
}

[[test]] void defers_a_mocked_call() {
    test::mock(free, count_free);
    dep::scratch();
    test::equal<int>(freed, 1);
}

[[test]] void mocks_in_a_child() {
    pid_t child = fork();

    if (child == 0) {
        test::mock(atoi, seven);
        _exit(0);
    }

    int status = 0;
    (void)waitpid(child, &status, 0);
}
COVE
(cd named && "$COVE" test | grep -q '^4 passed, 0 failed, 0 skipped$')
(cd named && "$COVE" test --release | grep -q '^0 passed, 0 failed, 4 skipped$')

# Static constexpr objects. A reached static's declaration is printed in the header, after the declarations its type
# names, so a static it names must be reached too, here table, which the test names and which copy names above it. A
# constant that names only constants, here BASE, N and K, needs no test to name it, as its types header defines it,
# once, so K's anonymous struct is defined once too (spec 7.4).
mkdir -p fixed/source
printf '[project]\nname = "fixed"\n' >fixed/cove.project
printf 'static constexpr int BASE = 2;\nstatic constexpr int CAP = BASE * 2;\nstatic constexpr int N = 3;\nstatic constexpr struct { int v; } K = { 5 };\nstatic int buf[N];\nstatic int copy[sizeof table / sizeof table[0]];\nstatic int table[4];\n\nint cap() { return CAP + buf[0] + table[0] + copy[0]; }\n' >fixed/source/lib.cove
printf 'import lib;\nimport std::test;\n\n[[test]] void t() {\n    int room[lib::CAP] = {};\n    test::equal<int>(lib::cap() + room[3] + lib::buf[2] + lib::copy[3] + lib::table[0], lib::CAP);\n    test::equal<int>((int)(sizeof(lib::buf) / sizeof(lib::buf[0])), 3);\n    test::equal<int>(lib::K.v, 5);\n}\n' >fixed/source/lib_test.cove
(cd fixed && "$COVE" test "${STRICT[@]}" >/dev/null)

# The module that defines main is reached too: its main is renamed in the test build and returns 0 at its end.
mkdir -p withmain/source
printf '[project]\nname = "m"\n' >withmain/cove.project
cat >withmain/source/main.cove <<'COVE'
import std::io;

static int parse(const char *s) { return s[0] - '0'; }
static int last;

int main(int argc, char **argv) {
    if (argc > 1) {
        last = parse(argv[1]) + 7;
        io::printf("%d\n", last);
    }
}
COVE
cat >withmain/source/main_test.cove <<'COVE'
import main as app;
import std::test;

static int two([[maybe_unused]] const char *s) { return 2; }

[[test]] void white() { test::equal<int>(app::parse("3"), 3); }

[[test]] void whole() {
    test::mock(app::parse, two);
    char name[] = "m";
    char arg[] = "5";
    char *argv[] = { name, arg, nullptr };
    test::equal<int>(app::main(2, argv), 0);
    test::equal<int>(app::last, 9);
}
COVE
(cd withmain && "$COVE" test "${STRICT[@]}" | grep -q '^2 passed, 0 failed, 0 skipped$')
(cd withmain && "$COVE" test --release "${STRICT[@]}" | grep -q '^1 passed, 0 failed, 1 skipped$')
(cd withmain && test "$("$COVE" run -- 5)" = 12 && grep -q '^int main(' build/debug/c/main.c)

# Outside cove test there is no mock, and a module's statics stay its own.
printf 'import std::test;\n\nint f() { return 1; }\n\nint main() {\n    test::unmock(f);\n    return 0;\n}\n' >outside.cove
fails "work only in cove test" "$COVE" emit outside.cove -d c
printf 'static int hidden() { return 1; }\n' >lib.cove
printf 'import lib;\n\nint main() { return lib::hidden(); }\n' >reach.cove
fails "is static in module" "$COVE" emit reach.cove -d c
