// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

#include "sema/c_reader.h"

#include <algorithm>
#include <charconv>
#include <concepts>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <link.h>
#include <ranges>
#include <span>
#include <sstream>
#include <sys/stat.h>
#include <tuple>
#include <unistd.h>

namespace cove {

/** The characters `std::istream` skips between words in the "C" locale. */
constexpr std::string_view WHITESPACE = " \n\t\r\f\v";

/** Reads a cache file's words, integers and lines as `std::istream` does, but with std::from_chars, faster. */
class Words {
public:
    explicit Words(std::string_view text) : _text(text) {}

    /** Read the next word into each of `out`, a number or bool by its digits; false at the end or on a bad number. */
    template <typename... T>
    bool read(T &...out) {
        return (read_one(out) && ...);
    }

    /** Step over one character, the space before a word that may hold spaces, as `std::istream::get` does. */
    void skip() {
        _at = std::min(_at + 1, _text.size());
    }

    /** The rest of the line, without its newline, which it steps over, as `std::getline` does. */
    std::string line() {
        size_t end = std::min(_text.find('\n', _at), _text.size());
        std::string text(_text.substr(_at, end - _at));
        _at = std::min(end + 1, _text.size());

        return text;
    }

    /** The next `size` characters, which are stepped over unread. */
    std::string_view take(size_t size) {
        std::string_view text = _text.substr(_at, size);
        _at += text.size();

        return text;
    }

private:
    /** The next word, after the whitespace before it; empty at the end. */
    std::string_view word() {
        _at = std::min(_text.find_first_not_of(WHITESPACE, _at), _text.size());
        size_t end = std::min(_text.find_first_of(WHITESPACE, _at), _text.size());
        std::string_view text = _text.substr(_at, end - _at);
        _at = end;

        return text;
    }

    /** Read the next word into `out`; false when the text ends first. */
    bool read_one(std::string &out) {
        out = word();

        return !out.empty();
    }

    /** Read the number the next word starts with into `out`, a bool as an int; false when it starts with none. */
    template <std::integral I>
    bool read_one(I &out) {
        std::string_view text = word();
        std::conditional_t<std::same_as<I, bool>, int, I> value{};  // from_chars reads no bool
        bool read = std::from_chars(text.data(), text.data() + text.size(), value).ec == std::errc{};
        out = static_cast<I>(value);

        return read;
    }

    std::string_view _text;
    size_t _at = 0;
};

namespace {

/** The ending of a cache file that keeps what a parse read from one module C file (save_cache). */
constexpr std::string_view SECTION_SUFFIX = ".section";

/** The ending of a cache file that keeps what one header file declares, by the digest of its text (seal). */
constexpr std::string_view PART_SUFFIX = ".part";

/** The ending of a cache file that keeps libclang's answers about one module C file (save_answers). */
constexpr std::string_view ANSWERS_SUFFIX = ".answers";

/** The ending of a cache file that keeps what libclang said of a target (kept_for_target). */
constexpr std::string_view TARGET_SUFFIX = ".target";

/** The ending of a cache file being written, which a rename then puts in its place (write_cache_file). */
constexpr std::string_view TEMP_SUFFIX = ".tmp";

/** The running cove, which reader_identity reads where the linker wrote it no build ID. */
constexpr const char *SELF_EXE = "/proc/self/exe";

/** The name of a note that the GNU tools define, such as the build ID, with the NUL it is written with. */
constexpr std::string_view GNU_NOTE("GNU", 4);

/** The parts of a cache word between `separator`s; none for `-`, which stands for none. */
std::vector<std::string> word_parts(std::string_view word, char separator) {
    std::vector<std::string> parts;

    for (size_t at = 0; word != "-" && at < word.size();) {
        size_t end = std::min(word.find(separator, at), word.size());
        parts.emplace_back(word.substr(at, end - at));
        at = end + 1;
    }

    return parts;
}

/** A field of a cache record as a word (FieldWriter): a number or bool in digits, an enum's value, `-` for no text. */
template <std::integral I>
std::string to_word(I number) {
    return std::to_string(number);
}

template <typename E>
    requires std::is_enum_v<E>
std::string to_word(E value) {
    return std::to_string(static_cast<int>(value));
}

std::string to_word(const std::string &text) {
    return text.empty() ? "-" : text;
}

std::string to_word(std::optional<bool> told) {
    return told ? to_word(*told) : "-";
}

std::string to_word(std::optional<WideInt> constant) {
    return constant ? decimal_text(*constant) : "-";
}

/** Read into `out` the field that to_word wrote as `word`. */
void from_word(const std::string &word, std::string &out) {
    out = word == "-" ? "" : word;
}

void from_word(const std::string &word, std::optional<bool> &out) {
    out = word == "-" ? std::nullopt : std::optional(word == "1");
}

void from_word(const std::string &word, std::optional<WideInt> &out) {
    // decimal_text wrote a `long long` or an `unsigned long long`.
    bool negative = word.size() > 1 && word.starts_with('-');
    WideInt magnitude = word == "-" ? 0 : std::stoull(negative ? word.substr(1) : word);
    out = word == "-" ? std::nullopt : std::optional(negative ? -magnitude : magnitude);
}

/**
 * `roles` as the caches write them: a word per role, `v`, `t`, `o`, `?` or `m<base>`, in upper case for one that is
 * MacroRole::perhaps, joined by `,`; `-` for none.
 */
std::string to_word(const std::vector<MacroRole> &roles) {
    std::string word;

    for (const MacroRole &role : roles) {
        word += (word.empty() ? "" : ",") + std::string(1, "vtmo?VTMO"[role.kind + (role.perhaps ? 5 : 0)]) +
                (role.kind == MacroRole::Member ? std::to_string(role.base) : "");
    }

    return word.empty() ? "-" : word;
}

void from_word(const std::string &word, std::vector<MacroRole> &roles) {
    for (const std::string &part : word_parts(word, ',')) {
        size_t at = std::string_view("vtmo?VTMO").find(part[0]);
        auto kind = static_cast<MacroRole::Kind>(at % 5);
        auto base = static_cast<uint8_t>(kind == MacroRole::Member ? std::stoul(part.substr(1)) : 0);
        roles.push_back({kind, base, at > 4});
    }
}

/**
 * `uses`, CName::uses or a list of keys such as CName::references, as the caches write it: comma-separated, a tag key's
 * space as `:`, `-` for none.
 */
std::string to_word(const std::vector<std::string> &uses) {
    std::string word;

    for (const std::string &name : uses) {
        word += (word.empty() ? "" : ",") + name;
    }

    std::ranges::replace(word, ' ', ':');

    return word.empty() ? "-" : word;
}

void from_word(const std::string &word, std::vector<std::string> &uses) {
    uses = word_parts(word, ',');
    std::ranges::for_each(uses, [](std::string &name) { std::ranges::replace(name, ':', ' '); });
}

/** A doc comment's range as the header cache writes it: `line:col:end_line:end_col`, `-` for none. */
std::string to_word(const TextRange &range) {
    return range.line == 0 ? "-"
                           : std::to_string(range.line) + ':' + std::to_string(range.col) + ':' +
                                 std::to_string(range.end_line) + ':' + std::to_string(range.end_col);
}

void from_word(const std::string &word, TextRange &range) {
    std::vector<std::string> parts = word_parts(word, ':');
    auto part = [&](size_t i) { return static_cast<unsigned>(std::stoul(parts[i])); };

    range = parts.size() != 4 ? TextRange{} : TextRange{part(0), part(1), part(2), part(3)};
}

/** `pastes`, CName::pastes, as the header cache writes it: each operand as its length, `:` and its text; `-` for none. */
std::string to_word(const std::vector<std::pair<std::string, std::string>> &pastes) {
    std::string word;

    for (const auto &[left, right] : pastes) {
        word += std::to_string(left.size()) + ":" + left + std::to_string(right.size()) + ":" + right;
    }

    return word.empty() ? "-" : word;
}

void from_word(const std::string &word, std::vector<std::pair<std::string, std::string>> &pastes) {
    std::vector<std::string> operands;

    for (size_t at = 0; word != "-" && at < word.size();) {
        size_t colon = word.find(':', at);
        size_t size = std::stoul(word.substr(at, colon - at));
        operands.push_back(word.substr(colon + 1, size));
        at = colon + 1 + size;
    }

    for (size_t i = 0; i + 1 < operands.size(); i += 2) {
        pastes.emplace_back(operands[i], operands[i + 1]);
    }
}

/**
 * Writes a cache record as its function below lists its fields, for FieldReader to read back by the same list: words
 * with a space after each (to_word), a type or tag by its number, and lines of their own for texts that may hold
 * spaces.
 */
struct FieldWriter {
    std::ostream &out;
    std::function<size_t(const SemType *)> type;        // a type's number (HeaderReader::write_type)
    std::function<std::string(const TagInfo *)> tag;    // a tag's
    const std::string &path;                            // the in-memory file, written by its bare name

    std::string word(const SemType *of) const { return to_word(type(of)); }
    std::string word(TagInfo *of) const { return tag(of); }
    template <typename T> std::string word(const T &field) const { return to_word(field); }

    template <typename... T> void operator()(const T &...fields) const { ((out << word(fields) << ' '), ...); }
    void line(const std::string &text) const { out << text << '\n'; }
    void file(const std::string &name) const { line(name == path ? HEADERS_FILE : name); }

    template <typename T, typename F> void list(const std::vector<T> &items, const F &fields) const {
        (*this)(items.size());
        std::ranges::for_each(items, fields);
    }
};

/** Reads what a FieldWriter wrote. */
struct FieldReader {
    Words &in;
    const std::vector<const SemType *> &types;                 // by their numbers
    std::function<TagInfo *(const std::string &)> tag;         // the tag of a word
    const std::string &path;

    void read(const SemType *&out) const {
        size_t number = 0;
        in.read(number);
        out = types.at(number);
    }

    void read(TagInfo *&out) const {
        std::string word;
        in.read(word);
        out = tag(word);
    }

    template <typename T> void read(T &out) const {
        if constexpr (std::integral<T>) {
            in.read(out);
        } else if constexpr (std::is_enum_v<T>) {
            int value = 0;
            in.read(value);
            out = static_cast<T>(value);
        } else {
            std::string word;
            in.read(word);
            from_word(word, out);
        }
    }

    template <typename... T> void operator()(T &...fields) const {
        (read(fields), ...);
        in.skip();  // the space after the last
    }

    void line(std::string &text) const { text = in.line(); }

    void file(std::string &name) const {
        name = in.line();
        name = name == HEADERS_FILE ? path : name;
    }

    template <typename T, typename F> void list(std::vector<T> &items, const F &fields) const {
        size_t count = 0;
        (*this)(count);
        items.resize(count);
        std::ranges::for_each(items, fields);
    }
};

/** The fields of a cache record, in order, to `io`, a FieldWriter or FieldReader: of the C name `c`, `name`. */
void name_fields(const auto &io, auto &c, auto &name) {
    io(c.type, c.must_use, c.function_like, c.names_type, c.parenthesized, c.params, c.variadic, c.system, c.kind,
       c.addressable, c.command_line, c.shape_unknown, c.uses, c.references, c.pastes, c.internal, c.effects, c.order,
       c.tokens, c.constant, c.enum_type, name, c.first_line, c.last_line, c.type_place.line, c.type_place.col, c.line,
       c.col, c.doc);
    io.file(c.file);
    io.file(c.type_place.file);
    io.line(c.definition);
}

/** Of the tag `met`, but its members. */
void tag_fields(const auto &io, auto &met) {
    io(met.kind, met.defined, met.own_name, met.underlying, met.too_large, met.transparent, met.size_zero,
       met.place.line, met.place.col, met.place.doc);
    io.line(met.usr);
    io.line(met.name);
    io.file(met.place.file);
}

/** Of a tag's member `field`. */
void member_fields(const auto &io, auto &field) {
    io(field.type, field.c_place.line, field.c_place.col, field.c_type_place.line, field.c_type_place.col,
       field.anonymous, field.bit_field, field.name, field.c_place.doc);
    io.file(field.c_place.file);
    io.file(field.c_type_place.file);
}

/** Of the answer `answer`; the lines `#if` keeps are on a line of their own, first. */
void answer_fields(const auto &io, auto &answer) {
    io.line(answer.kept);
    io(answer.type, answer.value, answer.declares_at_file_scope, answer.addressable, answer.null_pointer,
       answer.falls_off, answer.heads, answer.roles, answer.accesses, answer.effects, answer.constant, answer.integer,
       answer.fixed, answer.references, answer.stand_ins);
    io.line(answer.problem);
    io.line(answer.note);
    io.list(answer.expansions, [&](auto &expansion) { io.line(expansion); });
    io.list(answer.errors, [&](auto &error) {
        io(error.line, error.column);
        io.line(error.text);
    });
    io.list(answer.declares, [&](auto &declared) {
        io(declared.type, declared.kind, declared.scope, declared.linked, declared.constant, declared.args);
        io.line(declared.name);
    });
}

/**
 * The build ID of the running executable, a hash of all it holds that the linker writes in a note (`--build-id`), as
 * its bytes; empty without one. It is in memory already; a digest of a sanitized cove's 75 MB takes half a second.
 */
std::string build_id() {
    std::string id;
    auto read_notes = [](dl_phdr_info *info, size_t, void *result) {
        for (const ElfW(Phdr) &segment : std::span(info->dlpi_phdr, info->dlpi_phnum)) {
            const char *at = reinterpret_cast<const char *>(info->dlpi_addr + segment.p_vaddr);
            const char *end = segment.p_type == PT_NOTE ? at + segment.p_memsz : at;

            while (at < end) {
                const auto *note = reinterpret_cast<const ElfW(Nhdr) *>(at);
                const char *name = at + sizeof *note;
                const char *value = name + ((note->n_namesz + 3) & ~3U);  // padded to 4 bytes, as the value is

                if (note->n_type == NT_GNU_BUILD_ID && std::string_view(name, note->n_namesz) == GNU_NOTE) {
                    static_cast<std::string *>(result)->assign(value, note->n_descsz);
                }

                at = value + ((note->n_descsz + 3) & ~3U);
            }
        }

        return 1;  // the first object is the executable, the others its libraries
    };
    dl_iterate_phdr(read_notes, &id);

    return id;
}

} // namespace

bool read_cache_file(const std::string &path, std::string &text) {
    if (!read_file(path, text)) {
        return false;
    }

    size_t end = std::min(text.find('\n'), text.size());
    bool whole = end < text.size() && text.substr(0, end) == text_digest(std::string_view(text).substr(end));
    text.erase(0, end + 1);

    return whole;
}

/**
 * Give `context`, just parsed into `drafts` and `record`, its parts as Program::c_parts holds them, once for all C files
 * that read one alike.
 */
void HeaderReader::seal(Context &context, ContextRecord &record, std::deque<CDeclarations> &drafts) {
    std::unordered_map<const TagInfo *, std::string> tag_keys;

    for (const MetTag &met : record.tags) {
        tag_keys.emplace(met.tag, tag_key(met));
    }

    for (size_t i = 0; i < drafts.size(); ++i) {
        CPart &part = context.parts[i];
        std::ranges::for_each(drafts[i].macros | std::views::keys, [&](auto &name) { record.macros.erase(name); });
        std::string text = part_text(drafts[i], tag_keys);
        part.digest = text_digest(text);
        part.names = &_program.c_parts.try_emplace(part.digest, std::move(drafts[i])).first->second;

        if (record.cached) {
            _unwritten.emplace(part.digest, std::move(text));
        }
    }
}

std::string flags_key(const std::vector<std::string> &cflags, const std::string &command_line) {
    // C_INCLUDE_PATH's directories, as -isystem's, make their headers system ones, whose errors clang drops.
    const char *system = std::getenv("C_INCLUDE_PATH");
    std::string identity = reader_identity();
    std::string key = identity + "\n" + (system == nullptr ? "" : system) + "\n";
    std::string flags = command_line;  // a line per flag, for tested_names

    for (size_t i = 0; i < cflags.size(); ++i) {
        const std::string &flag = cflags[i];
        i += flag == "-I" ? 1 : 0;  // its directory too

        if (!flag.starts_with("-I")) {
            flags += std::to_string(flag.size()) + "\n" + flag + "\n";
        }
    }

    // Every C file reads the flags, so one whose macro makes clang look up a file turns the cache off, as do a
    // configuration file or VFS overlay, which the key does not hold, modules, whose maps clang looks up, and MSVC's
    // rules, under which a quoted name is looked up from every file of the include stack.
    constexpr std::array<std::string_view, 8> UNTOLD_FLAGS = {
        "--config", "-fmodule", "module-map", "vfsoverlay", "ms-compat", "msvc", "windows", "win32"};
    std::set<Look> tests;
    auto spells = [&flags](std::string_view flag) { return flags.find(flag) != std::string::npos; };
    bool told = tested_names(flags, "", tests) && tests.empty() && std::ranges::none_of(UNTOLD_FLAGS, spells);

    return identity.empty() || !told ? "" : std::to_string(std::hash<std::string>{}(key + flags));
}

/** The cache file of `key` under this run's key: a C file's section (save_cache), or what modules declare (keep). */
std::string HeaderReader::cache_path(const std::string &key, std::string_view suffix) const {
    return _cache_dir + "/" + text_digest(_key + "\n" + key) + std::string(suffix);
}

/**
 * Fill `out`, the C file of `key`, from its section file, registering its tags as its parse would, when the file is
 * whole and was written with this run's key, each of its lookups finds what it found for its writer, every file it
 * lists still has the digest its parse read, and the file of each part this run has not read yet is whole. The
 * predefined macros come from the first section read, when no parse gave them, as they depend on the key alone.
 *
 * @returns true if the section was read; false leaves `out` and the tags as they were.
 */
bool HeaderReader::load_context(const std::string &key, Context &out) {
    std::string text;

    if (_key.empty() || !read_cache_file(cache_path(key, SECTION_SUFFIX), text)) {
        return false;
    }

    Words in(text);
    std::string word;

    if (!in.read(word) || word != _key) {
        return false;
    }

    bool predefined = _program.predefined_macros.macros.empty();
    std::string name;
    size_t count = 0;

    for (int function_like = 0; in.read(word) && word == "pmacro" && in.read(function_like, name);) {
        if (predefined) {
            CName &macro = _program.predefined_macros.macros[name] =
                CName{.type = _types.unknown(), .kind = CKind::Macro};
            macro.function_like = function_like != 0;
            _program.c_macros.insert(name);
        }
    }

    // `looks <count> <found digest>`, then a line for each lookup's directory and one for its name.
    std::string found;
    std::set<Look> looks;
    in.read(count, found);
    in.skip();

    for (size_t i = 0; i < count; ++i) {
        std::string dir = in.line();
        looks.emplace(std::move(dir), in.line());
    }

    if (found_digest(looks, _include_dirs) != found) {
        return false;
    }

    std::map<std::string, std::string> files;
    in.read(word, count);

    for (size_t i = 0; i < count; ++i) {
        std::string digest;
        in.read(digest);
        in.skip();  // the space before the path, which may contain spaces
        std::string path = in.line();

        if (file_digest(path) != digest) {
            return false;
        }

        files.emplace(std::move(path), std::move(digest));
    }

    std::map<std::string, std::string> texts;  // of the parts that no C file of this run has read, by digest
    in.read(word, count);
    std::vector<CPart> parts(count);

    for (CPart &part : parts) {
        in.read(part.digest, part.first.line, count);
        part.reach.resize(count);

        for (CReach &at : part.reach) {
            in.read(at.line, at.hidden);
        }

        if (!_program.c_parts.contains(part.digest) &&
            !read_cache_file(_cache_dir + "/" + part.digest + std::string(PART_SUFFIX), texts[part.digest])) {
            return false;
        }
    }

    ContextRecord &record = _records[&out];
    record.files = std::move(files);
    record.looks = std::move(looks);
    record.found = std::move(found);
    CDeclarations none;  // a section has no names
    read_entries(in, out, record, none);

    for (CPart &part : parts) {
        auto [shared, is_new] = _program.c_parts.try_emplace(part.digest);
        part.names = &shared->second;

        if (is_new) {
            Words names(texts.at(part.digest));
            names.line();  // the cache's key, as in this section
            read_entries(names, out, record, shared->second);
        }
    }

    out.parts = std::move(parts);
    out.index();

    return true;
}

/**
 * The digest of what the parse of the C file of `key` depends on, `record`'s files with their digests and what its
 * lookups found among them, under which the answers cache keeps the answers about that C file; empty when the cache
 * is off or the C file is not cached.
 */
std::string HeaderReader::context_digest(const std::string &key, const ContextRecord &record) const {
    std::string text = _key + "\n" + std::to_string(key.size()) + "\n" + key;

    for (const auto &[file, digest] : record.files) {
        text += "\n" + digest + " " + file;
    }

    text += "\n" + record.found;

    return _key.empty() || !record.cached ? "" : text_digest(text);
}

/**
 * Read a context's section after its parts (context_section) into `context` and `record`: its tags, which it registers,
 * its types, members, reliance and macros; or, once those tags are registered, a part's text (part_text) into `names`.
 */
void HeaderReader::read_entries(Words &in, Context &context, ContextRecord &record, CDeclarations &names) {
    std::vector<const SemType *> types{nullptr};
    std::vector<TagInfo *> tags{nullptr};  // by the number a type or a member names each by
    auto tag_at = [&](const std::string &field) { return tags.at(std::stoul(field)); };
    const FieldReader io{in, types, tag_at, _path};
    std::string word;

    while (in.read(word)) {
        size_t index = 0;
        std::string name;

        if (word == "tag") {
            MetTag &met = record.tags.emplace_back();
            tag_fields(io, met);
            met.tag = &register_tag(met);
            tags.push_back(met.tag);
        } else if (word == "key") {
            in.skip();  // the space before the key, which may contain spaces
            tags.push_back(_tags.at(in.line()));
        } else if (word == "type") {
            types.push_back(read_type(in, tag_at, types));
        } else if (word == "fields") {
            in.read(index);
            MetTag &met = record.tags.at(index - 1);
            io.list(met.fields, [&](Field &field) { member_fields(io, field); });

            // The program's tag keeps the members of the first C file that defines it, as when parsing.
            if (met.tag->fields_state != FieldsState::Built) {
                met.tag->fields_state = FieldsState::Built;
                met.tag->fields = met.fields;
            }
        } else if (word == "cunreadable") {
            io(index);
            io.line(context.unreadable.at(index));
        } else if (word == "crelies") {
            uint32_t relied = 0;
            in.read(index, relied);
            context.relies.at(index).push_back(relied);
        } else if (word == "cfile") {
            in.skip();  // the space before the path, which may contain spaces
            context.files.insert(in.line());
        } else if (word == "ctag") {
            TagInfo *tag = nullptr;
            io(tag);
            names.tags.emplace(in.line(), CTag{tag});
        } else if (word == "cmacro") {
            in.read(name);
            _program.c_macros.insert(name);
            record.macros.insert(name);
        } else if (word == "assert_file") {
            in.skip();  // the space before the file, which may contain spaces
            _program.c_assert_file = in.line();
            record.asserts = true;
        } else {
            CName read;
            name_fields(io, read, name);
            auto &records = word == "typedef"    ? names.typedefs
                            : word == "value"    ? names.values
                            : word == "replaced" ? names.replaced
                                                 : names.macros;
            records.emplace(std::move(name), std::move(read));
        }
    }
}

/** Read the rest of a `type` line (write_type) and make its type from `types`, read before it, and its tag field. */
const SemType *HeaderReader::read_type(Words &in, const std::function<TagInfo *(const std::string &)> &tag_at,
                                       const std::vector<const SemType *> &types) {
    int kind = 0;
    int quals = 0;
    int builtin = 0;
    int variadic = 0;
    std::string tag;
    size_t base = 0;
    size_t count = 0;
    int lanes = 0;
    uint32_t bits = 0;
    in.read(kind, quals, builtin, variadic, tag, base, count);
    std::vector<const SemType *> params(count);

    for (const SemType *&param : params) {
        size_t index = 0;
        in.read(index);
        param = types.at(index);
    }

    std::string length;
    int scalar = 0;
    in.read(lanes, bits, length, scalar);
    std::string spelling;
    spelling = in.line();  // an unknown type's, after a space, which it may contain

    auto sem = static_cast<SemKind>(kind);
    auto builtin_kind = static_cast<BuiltinKind>(builtin);
    bool bit_int = builtin_kind == BuiltinKind::BitInt || builtin_kind == BuiltinKind::UnsignedBitInt;
    const SemType *type = sem == SemKind::Builtin && bit_int
                              ? _types.bit_int(builtin_kind == BuiltinKind::UnsignedBitInt, bits)
                          : sem == SemKind::Builtin  ? _types.builtin(builtin_kind)
                          : sem == SemKind::Pointer  ? _types.pointer_to(types.at(base))
                          : sem == SemKind::Array    ? _types.array_of(types.at(base), integer_literal_value(length), length == "?")
                          : sem == SemKind::Function ? _types.function(types.at(base), std::move(params), variadic != 0)
                          : sem == SemKind::Tag      ? _types.tag_type(*tag_at(tag))
                          : sem == SemKind::Nullptr  ? _types.nullptr_type()
                          : sem == SemKind::Vector   ? _types.vector(types.at(base), static_cast<uint8_t>(lanes))
                          : scalar == 2              ? _types.untold(spelling.substr(1))
                                                     : _types.unknown(spelling.empty() ? "" : spelling.substr(1),
                                                                      scalar != 0);

    return _types.with_quals(type, static_cast<uint8_t>(quals));
}

/**
 * The index of `type` in `ids`, numbered as they are written. On its first use, append to `out` the `type` lines of
 * its parts, then its own: kind, qualifiers, builtin, variadic flag, the field `tag` writes for its tag, base, the
 * number and indexes of its parameters, its lanes, its `_BitInt` width, an array's length, `-` for none or `?` for
 * one Cove cannot tell, whether an unknown type is a scalar, or 2 for one Cove cannot tell, and its spelling or that
 * reason, if any.
 */
size_t HeaderReader::write_type(const SemType *type, std::ostream &out,
                                std::unordered_map<const SemType *, size_t> &ids,
                                const std::function<std::string(const TagInfo *)> &tag) {
    if (auto found = ids.find(type); found != ids.end()) {
        return found->second;
    }

    std::vector<size_t> params;

    for (const SemType *param : type->params) {
        params.push_back(write_type(param, out, ids, tag));
    }

    size_t base = write_type(type->base, out, ids, tag);
    std::string tag_field = tag(type->tag);  // first, as it may write a line of its own
    out << "type " << static_cast<int>(type->kind) << ' ' << static_cast<int>(type->quals) << ' '
        << static_cast<int>(type->builtin) << ' ' << static_cast<int>(type->variadic) << ' ' << tag_field << ' '
        << base << ' ' << params.size();

    for (size_t param : params) {
        out << ' ' << param;
    }

    bool untold = type->kind == SemKind::Unknown && type->spelling.empty() && !type->reason.empty();
    const std::string &text = untold ? type->reason : type->spelling;
    out << ' ' << static_cast<int>(type->lanes) << ' ' << type->bits << ' '
        << (type->length ? std::to_string(*type->length) : type->untold_length ? "?" : "-") << ' ' << (untold ? 2 : static_cast<int>(type->scalar))
        << (text.empty() ? "" : " ") << text << '\n';
    size_t index = ids.size();
    ids.emplace(type, index);

    return index;
}

/**
 * Write a section file (cache_path) for each C file this run parsed whose lookups are all known: the digest of the
 * rest, the key, the predefined macros, `looks <count> <found digest>` with a line for each lookup's directory and one
 * for its name, then its section (context_section). A C file read from its section is not written again. Its parts come
 * first, so that a reader finds them, and those already there again, so that pruning finds none much older than it.
 */
void HeaderReader::save_cache() {
    if (_key.empty()) {
        return;
    }

    for (const auto &[digest, text] : _unwritten) {
        keep_file(_cache_dir + "/" + digest + std::string(PART_SUFFIX), text);
    }

    std::ostringstream head;
    head << '\n' << _key << '\n';

    // By name, as a run that read them from a section first holds them in another order.
    const auto &predefined = _program.predefined_macros.macros;
    auto names = predefined | std::views::keys;

    for (const std::string &name : std::set<std::string>(names.begin(), names.end())) {
        head << "pmacro " << static_cast<int>(predefined.at(name).function_like) << ' ' << name << '\n';
    }

    for (const auto &[key, context] : _program.c_contexts) {
        const ContextRecord &record = _records.at(&context);

        if (!record.parsed || !record.cached) {
            continue;
        }

        std::ostringstream out;
        out << head.str() << "looks " << record.looks.size() << ' ' << record.found << '\n';

        for (const auto &[dir, name] : record.looks) {
            out << dir << '\n' << name << '\n';
        }

        keep_file(cache_path(key, SECTION_SUFFIX), out.str() + context_section(context, record));
    }
}

void write_cache_file(const std::string &path, const std::string &text) {
    std::string temporary = path + "." + std::to_string(getpid()) + std::string(TEMP_SUFFIX);
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path).parent_path(), ec);
    std::ofstream out(temporary, std::ios::binary);
    out << text_digest(text) << text;
    out.close();
    std::filesystem::rename(temporary, path, ec);  // a file cut short fails its digest line, so no reader takes it

    if (ec) {
        std::filesystem::remove(temporary, ec);
    }
}

/**
 * Remove the oldest written section, part, answers and temporary files of the cache when their sizes sum to more
 * than CACHE_LIMIT, until they sum to at most CACHE_KEEP. Reading a file does not touch it, so the files no run wrote
 * for longest go first. Other processes add and remove files meanwhile, so a file that cannot be read is left out, and
 * an error listing the directory ends the listing.
 */
void HeaderReader::prune_cache() const {
    std::vector<std::tuple<time_t, off_t, std::string>> files;  // by modification time, oldest first once sorted
    std::uintmax_t total = 0;
    std::error_code ec;

    for (std::filesystem::directory_iterator at(_cache_dir, ec), end; !ec && at != end; at.increment(ec)) {
        std::string extension = at->path().extension().string();
        struct stat info{};

        if ((extension == SECTION_SUFFIX || extension == PART_SUFFIX || extension == ANSWERS_SUFFIX ||
             extension == NAMES_SUFFIX || extension == TARGET_SUFFIX || extension == TEMP_SUFFIX) &&
            stat(at->path().c_str(), &info) == 0) {
            files.emplace_back(info.st_mtime, info.st_size, at->path().string());
            total += static_cast<std::uintmax_t>(info.st_size);
        }
    }

    std::uintmax_t keep = total > CACHE_LIMIT ? CACHE_KEEP : total;
    std::ranges::sort(files);

    for (size_t i = 0; i < files.size() && total > keep; ++i) {
        std::filesystem::remove(std::get<2>(files[i]), ec);
        total -= static_cast<std::uintmax_t>(std::get<1>(files[i]));
    }
}

/**
 * The text of a part, whose digest tells it from any other (seal): the cache's key, a `key` line per tag that its names
 * name, by its key in `tag_keys`, their types, and the names in order. Every line comes before those that use it.
 */
std::string HeaderReader::part_text(const CDeclarations &names,
                                    const std::unordered_map<const TagInfo *, std::string> &tag_keys) const {
    std::ostringstream head;  // the keys and the types that the body adds
    std::ostringstream body;
    std::unordered_map<const SemType *, size_t> type_ids{{nullptr, 0}};
    std::unordered_map<const TagInfo *, size_t> tag_ids{{nullptr, 0}};
    auto tag_number = [&](const TagInfo *tag) {
        auto [id, is_new] = tag_ids.try_emplace(tag, tag_ids.size());
        head << (is_new ? "key " + tag_keys.at(tag) + "\n" : "");

        return std::to_string(id->second);
    };
    const FieldWriter io{body, [&](const SemType *type) { return write_type(type, head, type_ids, tag_number); },
                         tag_number, _path};

    for (const auto &[word, records] : {std::pair{"typedef", &names.typedefs}, {"value", &names.values},
                                      {"macro", &names.macros}, {"replaced", &names.replaced}}) {
        std::map<std::string, std::reference_wrapper<const CName>> sorted(records->begin(), records->end());

        for (const auto &[name, record] : sorted) {
            body << word << ' ';
            name_fields(io, record.get(), name);
        }
    }

    for (const auto &[name, c_tag] : std::map(names.tags.begin(), names.tags.end())) {
        body << "ctag " << tag_number(c_tag.tag) << ' ' << name << '\n';
    }

    return "\n" + _key + "\n" + head.str() + body.str();
}

/**
 * The section of the cache file that holds the C file `context`: its files with their digests, its parts, each with the
 * digest that names its file, the line that first brought it and those that reach it (CReach), its tags in the order
 * its parse met them, the types the rest uses, each defined tag's members, its files, reliance, the macros no part
 * holds, and whether it has a system header's assert. Every type line comes before the lines that use it.
 */
std::string HeaderReader::context_section(const Context &context, const ContextRecord &record) const {
    std::ostringstream head;  // the files, the tags after their enums' types, then the types the body adds
    std::ostringstream tags;
    std::ostringstream body;
    std::unordered_map<const SemType *, size_t> type_ids{{nullptr, 0}};
    std::unordered_map<const TagInfo *, size_t> tag_ids{{nullptr, 0}};  // each tag's first index
    auto tag_index = [&](const TagInfo *tag) { return std::to_string(tag_ids.at(tag)); };
    auto type_index = [&](const SemType *type) { return write_type(type, head, type_ids, tag_index); };
    const FieldWriter tag_lines{tags, type_index, tag_index, _path};
    const FieldWriter io{body, type_index, tag_index, _path};
    head << "files " << record.files.size() << '\n';

    for (const auto &[file, digest] : record.files) {
        head << digest << ' ' << file << '\n';
    }

    head << "parts " << context.parts.size() << '\n';

    for (const CPart &part : context.parts) {
        head << part.digest << ' ' << part.first.line << ' ' << part.reach.size();

        for (const CReach &at : part.reach) {
            head << ' ' << at.line << ' ' << at.hidden;
        }

        head << '\n';
    }

    // An enum's integer type names no tag, so its type lines come before its tag line, which a reader registers.
    for (size_t i = 0; i < record.tags.size(); ++i) {
        tag_ids.emplace(record.tags[i].tag, i + 1);
        tags << "tag ";
        tag_fields(tag_lines, record.tags[i]);
    }

    head << tags.str();

    // A member's line ends in its file, which may contain spaces, so each member has a line of its own.
    for (size_t i = 0; i < record.tags.size(); ++i) {
        const MetTag &met = record.tags[i];

        if (!met.defined || met.kind == TagKind::Enum) {
            continue;
        }

        body << "fields " << i + 1 << ' ';
        io.list(met.fields, [&](const Field &field) { member_fields(io, field); });
    }

    for (const std::string &file : context.files) {
        body << "cfile " << file << '\n';
    }

    for (size_t line = 0; line < context.relies.size(); ++line) {
        for (uint32_t relied : context.relies[line]) {
            body << "crelies " << line << ' ' << relied << '\n';
        }
    }

    for (size_t line = 0; line < context.unreadable.size(); ++line) {
        if (!context.unreadable[line].empty()) {
            body << "cunreadable " << line << ' ' << context.unreadable[line] << '\n';
        }
    }

    for (const std::string &macro : record.macros) {
        body << "cmacro " << macro << '\n';
    }

    if (record.asserts) {
        body << "assert_file " << _program.c_assert_file << '\n';
    }

    return head.str() + body.str();
}

/**
 * An answer as save_answers writes it: its types (write_type), their tags by their index in the asking module's C
 * file's section (ContextRecord::tags), `tags`, or as `c<k>` for the `k`th of `cove_tags`, then `answer` and its fields
 * (answer_fields); "" for one whose types hold another tag, which only this run's parses know.
 */
std::string HeaderReader::encoded(const MacroAnswer &answer, const std::vector<TagInfo *> &cove_tags,
                                  const std::vector<MetTag> &tags) {
    std::ostringstream types;
    std::ostringstream out;
    std::unordered_map<const SemType *, size_t> ids{{nullptr, 0}};
    bool kept = true;
    auto tag_field = [&](const TagInfo *tag) {
        auto cove = std::ranges::find(cove_tags, tag);
        auto header = std::ranges::find(tags, tag, &MetTag::tag);
        kept = kept && (tag == nullptr || cove != cove_tags.end() || header != tags.end());

        return cove != cove_tags.end() ? "c" + std::to_string(cove - cove_tags.begin())
               : header != tags.end()  ? std::to_string(header - tags.begin() + 1)
                                       : "0";
    };
    auto type_index = [&](const SemType *type) { return write_type(type, types, ids, tag_field); };
    answer_fields(FieldWriter{out, type_index, tag_field, _path}, answer);

    return kept ? types.str() + "answer\n" + out.str() + "\n" : "";
}

/**
 * The answer that `text`, from encoded, holds for a question whose Cove tags are `cove_tags`, asked about a C file
 * whose section's tags are `tags`.
 */
MacroAnswer HeaderReader::decoded(const std::string &text, const std::vector<TagInfo *> &cove_tags,
                                  const std::vector<MetTag> &tags) {
    Words in(text);
    std::vector<const SemType *> types{nullptr};
    MacroAnswer answer;
    auto tag_at = [&](const std::string &field) -> TagInfo * {
        size_t index = std::stoul(field.substr(field.starts_with("c") ? 1 : 0));

        return field.starts_with("c") ? cove_tags.at(index) : index == 0 ? nullptr : tags.at(index - 1).tag;
    };

    for (std::string word; in.read(word) && word == "type";) {
        types.push_back(read_type(in, tag_at, types));
    }

    in.line();  // the rest of the `answer` line
    answer_fields(FieldReader{in, types, tag_at, _path}, answer);

    return answer;
}

/**
 * The answers about the C file whose ContextRecord::digest is `digest`, read on first use from its answers file when
 * its first line is the digest of the rest and its second `digest`: per answer, a line `answer <question digest>
 * <size>`, then encoded's text of that size, with header tags by their index in that C file's section
 * (ContextRecord::tags). An empty digest, of a C file the cache does not keep, reads none.
 */
std::map<std::string, std::string> &HeaderReader::answers_of(const std::string &digest) {
    auto [file, fresh] = _answer_files.try_emplace(digest);
    std::string text;

    if (!fresh || digest.empty() || !read_cache_file(_cache_dir + "/" + digest + std::string(ANSWERS_SUFFIX), text)) {
        return file->second;
    }

    Words in(text);

    if (in.line() != digest) {
        return file->second;
    }

    std::string question;

    for (size_t size = 0; in.read(question, question, size);) {
        in.line();
        file->second[question] = in.take(size);
    }

    return file->second;
}

/**
 * Write each answers file to which this run added an answer (answers_of), with every answer it read and every new one,
 * then prune the cache directory when this run wrote a cache file. Two runs that add to one file at once keep one's
 * new answers, which a later run asks again.
 */
void HeaderReader::save_answers() {
    for (const std::string &digest : _grown_answers) {
        if (digest.empty()) {  // a C file the cache does not keep
            continue;
        }

        std::string text = "\n" + digest + "\n";

        for (const auto &[question, lines] : _answer_files.at(digest)) {
            text += "answer " + question + " " + std::to_string(lines.size()) + "\n" + lines;
        }

        keep_file(_cache_dir + "/" + digest + std::string(ANSWERS_SUFFIX), text);
    }

    if (_wrote) {
        prune_cache();
    }
}

std::string cache_dir() {
    std::string dir = cache_home();
    std::error_code ec;

    if (!dir.empty()) {
        dir += "/cove/c-headers";
        std::filesystem::create_directories(dir, ec);
    }

    return ec ? "" : dir;
}

std::string kept_for_target(const std::vector<std::string> &cflags, const std::string &question,
                            const std::function<std::string()> &ask) {
    bool reads = std::ranges::any_of(cflags, [](const std::string &flag) {
        return flag.starts_with("-include") || flag.starts_with("-imacros");
    });
    std::string key = reads ? "" : flags_key(cflags, "");
    std::string dir = key.empty() ? "" : cache_dir();
    std::string path = dir + "/" + text_digest(question + "\n" + key) + std::string(TARGET_SUFFIX);
    std::string text;

    if (!dir.empty() && read_cache_file(path, text)) {
        return text;
    }

    text = ask();

    if (!dir.empty() && !text.empty()) {
        write_cache_file(path, "\n" + text);
    }

    return text;
}

std::string reader_identity() {
    std::string id = build_id();
    std::string exe = id.empty() ? files_digest({SELF_EXE}) : text_digest(id);
    struct stat info{};
    bool found = stat(COVE_LIBCLANG, &info) == 0;

    return exe.empty() || !found ? "" : COVE_LIBCLANG " " + std::to_string(info.st_size) + " " +
                                            std::to_string(info.st_mtime) + "\n" + exe;
}

} // namespace cove
