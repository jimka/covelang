# INI

**Why.** Many files that a program must read are INI files: systemd's units, desktop entries, `.editorconfig`,
`setup.cfg`, `php.ini` and the settings of older programs. The usual C program reads them with `fgets`, `strchr(line,
'=')` and `sscanf`, and each such reader treats comments and quotes in its own way. `std::ini` has one `Reader` for
them. [The guide](../std/ini.md) shows it.

**One loop.** `next()` gives a section, an entry or the end, and the reader keeps the current section's name. So a
program that fills a struct needs one loop and one chain of `if`:

```cove
while (r.next() != ini::END) {
    if (r.section == "server" && r.name == "port") {
        settings.port = r.uint_value();
    }
}
```

There is no nesting, so there is no level to pass, as `std::json` and `std::xml` need.

**A strict default, and an argument for each difference.** INI has no standard. Two programs may read one line in two
ways, and neither is wrong:

| Line | One reading | Another |
| --- | --- | --- |
| `key = a ; b` | systemd: the value is `a ; b` | PHP: the value is `a` |
| `key = "a"` | `configparser`: the quotes are part of it | Windows: they are not |
| `a:b = c` | systemd: the name is `a:b` | `configparser`: the name is `a` |

A reader that guesses is wrong for somebody without a word. So the default does the least: everything after the `=` is
the value. Each argument of `Reader::over` adds one thing that a real dialect has, and the guide lists what to pass for
the known ones.

The default prefers an error to a wrong value where it can. It cannot everywhere: a comment behind a value becomes a
part of a text. The opposite default would drop the end of a password with a `#`, which nobody sees until a login fails.

**The program names the marks of comments.** Behind a value, PHP has only `;`, and MySQL only `#`. A switch for both
marks would read PHP's `highlight.string = #DD0000` as an empty value, without a word. So `.inline_comments` is a text
with the marks, as `inline_comment_prefixes` of `configparser` is. It takes these two marks and no other.

**A deeper-indented line is an error.** In Python's files such a line goes on with the value above it. In a file that is
only laid out carelessly, it is an entry of its own. Nothing in the text tells which. The two readings give different
settings, so the program must choose, with `.indented`.

**Each line of a long value is a step.** A value in several lines is not one piece of the text. To join it, the reader
would need memory, and it would have to know with what: `configparser` puts a line break between the lines, systemd a
space, and git nothing. So the reader gives each line, and the program joins them.

**Texts are plain views.** No escape is decoded, since no two dialects have the same ones. So `r.value` is a `Str`, and
`r.value == "red"` is all that a program writes. `std::json` and `std::csv` need a function for that, since what stands
in their texts may differ from what it means.

**UTF-8 is checked.** All 897 INI files that were looked at on one machine were UTF-8. The check runs once, before the
first step, and takes about a seventh of the time. `.utf8 = false` is for the old files that are not.

**Cost.** These figures are from `bench/compare` on 2026-12-31, on a Ryzen 9 7900, with clang 20 and no target flags, in
GB of text a second. `php.ini-development` is PHP's configuration, 70 KB and mostly comments. `vim.desktop` is Vim's
desktop entry, 6 KB. `settings` is 4 MB of random sections with values of up to ten words, and `short` 4 MB with entries
such as `k7=512`. The small C library inih calls a function for each entry. It is set here to read the same dialect.

| | php.ini-development | vim.desktop | settings | short |
| --- | --- | --- | --- | --- |
| `Reader` | 8.6 | 4.4 | 2.1 | 1.0 |
| inih | 1.1 | 0.95 | 0.61 | 0.36 |

- The reader compares 64 bytes at once, and keeps a bit for each that is a line end and one for each `=`. The end of a
  name or a value is then the next bit. With a search of its own for each name and value, a trial of the reader ran at
  0.44 to 0.75 of this speed.
- inih copies each line, and checks no UTF-8.
- With `.inline_comments`, `.quotes` or `.backslashes` each value is read a second time. `.inline_comments` also reads each
  name again. With `";"`, `php.ini-development` takes a tenth longer, and `settings` and `short` more than twice as
  long.

A reader is 128 bytes. It stores nothing else, so no file can make it slow or large.

**Not chosen.**

- Binding inih: std's own reader is several times as fast, and inih's dialect is chosen when it is compiled.
- A tree, or a lookup by section and name. It must choose one of two equal names. git and PHP take the last,
  `configparser` refuses the file, and systemd takes both. In the reader's loop the program's own code decides.
- A writer. A few `append` calls write a file. To change one and keep its comments and order takes another design.
- Finding repeated names. It needs memory, and systemd's units repeat names on purpose.
- One argument that names a dialect, such as `.dialect = PHP`. The arguments are the differences themselves, so a
  program can read a format that std has never heard of.
- Comparing names without case. `ascii::equals_ignore_case` does it where a format wants it.
- Numbers with a unit, such as `10k`. What `k` means differs: 1,000 or 1,024.
