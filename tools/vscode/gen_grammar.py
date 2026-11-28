# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

"""
Writes the TextMate grammar of the VS Code extension, editors/vscode/syntaxes/cove.tmLanguage.json, to stdout.

Usage: gen_grammar.py src/lex/lexer.cpp > editors/vscode/syntaxes/cove.tmLanguage.json

The keywords come from the lexer's KEYWORDS table, and each must belong to exactly one class below, so a keyword added
to the lexer stops the generator, and with it `make test`, until it has a colour. Everything else is regular
expressions in the Oniguruma syntax VS Code uses.
"""

import json
import re
import sys
from pathlib import Path

# The scope of each class of keyword, and its words. The scope names are TextMate's conventional ones, which themes
# colour.
KEYWORD_CLASSES: dict[str, set[str]] = {
    "keyword.control.cove": set("break case continue default defer do else for goto if return switch while".split()),
    "keyword.other.cove": {"import", "impl", "trait", "compose"},
    "storage.type.primitive.cove": set(
        "void bool char short int long float double signed unsigned _Bool _BitInt _Complex _Decimal128 _Decimal32 "
        "_Decimal64 _Imaginary __int128 int128_t uint128_t".split()
    ),
    "storage.type.cove": {"struct", "union", "enum"},
    "storage.modifier.cove": set(
        "alignas auto const constexpr extern inline register restrict static static_assert thread_local typedef "
        "volatile _Alignas _Atomic _Noreturn _Static_assert _Thread_local".split()
    ),
    "keyword.other.operator.cove": {"sizeof", "alignof", "typeof", "typeof_unqual", "_Alignof", "_Generic"},
    "constant.language.cove": {"true", "false", "nullptr"},
    "variable.language.cove": {"self", "Self"},
}

ID: str = r"[A-Za-z_]\w*"
# Type arguments after a name, with one level of nesting, on one line: `<int>`, `<T, Box<U>>`, `<T: ops::Ord>`.
ARGS: str = r"<(?=[A-Za-z_])(?:[\w\s*,:+]|<[\w\s*,:+]*>)+>"


def read_keywords(lexer: Path) -> set[str]:
    """
    Read the words of the KEYWORDS table of the lexer's source.

    Args:
        lexer: src/lex/lexer.cpp.

    Raises:
        SystemExit: if the table is missing.

    Returns:
        Each keyword the lexer knows.
    """
    table = re.search(r"KEYWORDS = std::to_array<std::string_view>\(\{(.*?)\}\);", lexer.read_text(), re.DOTALL)

    if table is None:
        sys.exit(f"{lexer}: no KEYWORDS table")

    return set(re.findall(r'"(\w+)"', table[1]))


def check_classes(keywords: set[str]) -> None:
    """
    Stop with a message unless every keyword is in exactly one class and every word of a class is a keyword.

    Args:
        keywords: the lexer's keywords.
    """
    classified = [word for words in KEYWORD_CLASSES.values() for word in words]
    unclassified = keywords - set(classified)
    stale = set(classified) - keywords
    repeated = {word for word in classified if classified.count(word) > 1}

    if unclassified or stale or repeated:
        sys.exit(
            "tools/vscode/gen_grammar.py: give each keyword one class in KEYWORD_CLASSES"
            f"; no class: {sorted(unclassified)}, not keywords: {sorted(stale)}, in two classes: {sorted(repeated)}"
        )


def words(names: set[str]) -> str:
    """
    A regular expression matching any of the words, longest first, so that no word matches only part of another.
    """
    return r"\b(?:" + "|".join(sorted(names, key=lambda w: (-len(w), w))) + r")\b"


def keyword_patterns(keywords: set[str]) -> list[dict]:
    """
    The patterns of the keywords: a tag keyword with its tag name, then each class.
    """
    tag = {
        "match": r"\b(struct|union|enum)\s+(" + ID + r")(?!\s*::|\w)",
        "captures": {"1": {"name": "storage.type.cove"}, "2": {"name": "entity.name.type.cove"}},
    }

    return [tag] + [{"match": words(names), "name": scope} for scope, names in KEYWORD_CLASSES.items()]


def name_patterns(keywords: set[str]) -> list[dict]:
    """
    The patterns of names, the first that matches winning. Without resolution, the case of a name and what follows it
    decide: CamelCase is a type, as Cove's naming convention has it, and a name before `(` is a function.
    """
    return [
        # .member: a method before ( or type arguments and (, else a field, whatever its case
        {
            "match": r"(?:(?<=\.)|(?<=->))\s*(" + ID + r")(?=\s*(?:" + ARGS + r")?\s*\()",
            "captures": {"1": {"name": "entity.name.function.member.cove"}},
        },
        {
            "match": r"(?:(?<=[^.]\.)|(?<=^\.)|(?<=->))\s*(" + ID + ")",
            "captures": {"1": {"name": "variable.other.property.cove"}},
        },
        # before ::, a type by the naming convention, else a module
        {"match": r"\b([A-Z]\w*)(?=\s*(?:" + ARGS + r")?\s*::)", "name": "entity.name.type.cove"},
        {"match": r"\b(" + ID + r")(?=\s*::)", "name": "entity.name.namespace.cove"},
        {"match": r"\b" + ID + r"_t\b(?!\s*\()", "name": "entity.name.type.cove"},
        {"match": r"\b[A-Z](?=\w*[a-z])\w*\b(?!\s*\()|\b[A-Z]\b(?!\s*\()", "name": "entity.name.type.cove"},
        {"match": r"\b" + ID + r"(?=\s*(?:" + ARGS + r")?\s*\()", "name": "entity.name.function.cove"},
        # an all-capitals name where only a type can be, else a constant
        {
            "match": r"\b[A-Z_][A-Z0-9_]+\b(?=\s+\*{0,2}[A-Za-z_]|\s*\*+\s*\)|\s+\*+\w)",
            "name": "entity.name.type.cove",
        },
        {"match": r"\b[A-Z][A-Z0-9_]+\b", "name": "variable.other.constant.cove"},
        # a lower-case name that starts a declaration: `name x =`, `name *x;`
        {
            "match": r"^\s*(?!" + words(keywords) + r")(" + ID + r")(?=(?:\s+\*{0,2}|\s*\*{1,2})[A-Za-z_]\w*\s*[=;(\[])",
            "captures": {"1": {"name": "entity.name.type.cove"}},
        },
        {"match": r"\b" + ID + r"\b", "name": "variable.other.cove"},
    ]


def grammar(keywords: set[str]) -> dict:
    """
    The whole grammar.
    """
    string_escape = r"\\(?:x[0-9A-Fa-f]+|[0-7]{1,3}|u[0-9A-Fa-f]{4}|U[0-9A-Fa-f]{8}|.|$)"
    placeholder = r"%%|%[-+ #0]*(?:\*|\d+)?(?:\.(?:\*|\d+))?(?:hh|h|ll|l|j|z|t|L)?[diouxXfFeEgGaAcspn]"

    return {
        "$comment": "Generated by tools/vscode/gen_grammar.py from src/lex/lexer.cpp; do not edit.",
        "name": "Cove",
        "scopeName": "source.cove",
        "patterns": [{"include": f"#{name}"} for name in ("comments", "import", "directive", "code")],
        "repository": {
            "code": {
                "patterns": [
                    {"include": f"#{name}"}
                    for name in ("comments", "strings", "numbers", "attribute", "keywords", "names", "operators")
                ]
            },
            "comments": {
                "patterns": [
                    {"name": "comment.block.documentation.cove", "begin": r"/\*\*(?!/)", "end": r"\*/"},
                    {"name": "comment.block.cove", "begin": r"/\*", "end": r"\*/"},
                    {"name": "comment.line.double-slash.cove", "begin": r"//", "end": r"$"},
                ]
            },
            "strings": {
                "patterns": [
                    {
                        "name": "string.quoted.double.cove",
                        "begin": r'(?:u8|[uUL])?"',
                        "end": r'"|$',
                        "patterns": [
                            {"name": "constant.character.escape.cove", "match": string_escape},
                            {"name": "constant.other.placeholder.cove", "match": placeholder},
                        ],
                    },
                    {
                        "name": "string.quoted.single.cove",
                        "begin": r"(?:u8|[uUL])?'",
                        "end": r"'|$",
                        "patterns": [{"name": "constant.character.escape.cove", "match": r"\\."}],
                    },
                ]
            },
            "numbers": {"name": "constant.numeric.cove", "match": r"(?<![\w.])(?:\d|\.\d)(?:[eEpP][+-]|[\w.]|'\w)*"},
            "import": {
                "begin": r"^\s*(?:(export)\s+)?(import)\b",
                "end": r";|(?=^\s*(?:import|impl|struct|trait)\b)",
                "beginCaptures": {"1": {"name": "keyword.control.export.cove"}, "2": {"name": "keyword.control.import.cove"}},
                "endCaptures": {"0": {"name": "punctuation.terminator.statement.cove"}},
                "patterns": [
                    {"include": "#comments"},
                    {"include": "#strings"},
                    {"match": r"\b(?:as|link|pkg)\b(?!\s*(?:::|;|,|\}))|\bc\b(?=\s*\")", "name": "keyword.control.import.cove"},
                    {
                        "begin": r"\{",
                        "end": r"\}",
                        "patterns": [
                            {"include": "#comments"},
                            {"match": r"\bas\b", "name": "keyword.control.import.cove"},
                            {"match": r"\b[A-Z_][A-Z0-9_]+\b", "name": "variable.other.constant.cove"},
                            {"match": r"\b[A-Z]\w*\b|\b\w+_t\b", "name": "entity.name.type.cove"},
                            {"match": ID, "name": "variable.other.cove"},
                        ],
                    },
                    {"match": ID, "name": "entity.name.namespace.cove"},
                ],
            },
            "directive": {
                "begin": r"^\s*(#\s*[a-z_]*)",
                "end": r"(?<!\\)$",
                "name": "meta.preprocessor.cove",
                "beginCaptures": {"1": {"name": "keyword.control.directive.cove"}},
                "patterns": [{"match": r"\\$", "name": "constant.character.escape.cove"}, {"include": "#code"}],
            },
            "attribute": {
                "begin": r"\[\[",
                "end": r"\]\]",
                "name": "meta.attribute.cove",
                "patterns": [
                    {"include": "#comments"},
                    {"include": "#strings"},
                    {"include": "#numbers"},
                    {"match": ID, "name": "entity.other.attribute-name.cove"},
                ],
            },
            "keywords": {"patterns": keyword_patterns(keywords)},
            "names": {"patterns": name_patterns(keywords)},
            "operators": {
                "patterns": [
                    {"match": r"\?\?|\?\.(?!\d)", "name": "keyword.operator.null-safe.cove"},
                    {"match": r"::", "name": "punctuation.separator.namespace.cove"},
                    {
                        "match": r"<<=|>>=|\.\.\.|->|\+\+|--|<<|>>|[<>=!+\-*/%&|^]=?|&&|\|\||[~?]",
                        "name": "keyword.operator.cove",
                    },
                ]
            },
        },
    }


def main() -> None:
    """
    Print the grammar for the lexer named on the command line.
    """
    if len(sys.argv) != 2:
        sys.exit("usage: gen_grammar.py src/lex/lexer.cpp")

    keywords = read_keywords(Path(sys.argv[1]))
    check_classes(keywords)
    print(json.dumps(grammar(keywords), indent=2))


if __name__ == "__main__":
    main()
