// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Completion from the index of a check of the text as it is (docs/build.md, The editor index): after `.`, `->` and
// `?.` the members of the receiver's type, which the check gives at that operator; after `struct`, `union` and `enum`
// the tags of that keyword the file sees; after `m::` the declarations of a module, after `T::` the static functions
// of a type; and elsewhere the names in scope; in lines the build skips, nothing. Only what the file can reach is
// offered: methods and static functions of impls in its scope (spec 3.5), as the index's scope lines say, after `m::`
// what `m::name` reaches (spec 2.5), as its export lines say, and elsewhere the locals of the blocks that hold the
// cursor and the names the file sees, as its block, export, cname, import and binding lines say.
'use strict';

const vscode = require('vscode');
const { readLines } = require('./check');
const { entryOf, declarationOf, docOf, spanOf, placeKey, ready } = require('./index');

/** VS Code's item kind for each kind a member or a module's declaration has. */
const ITEM_KINDS = { property: 'Field', composed: 'Field', method: 'Method', struct: 'Struct', enum: 'Enum',
    type: 'Class', interface: 'Interface', function: 'Function', variable: 'Variable', enumMember: 'EnumMember',
    macro: 'Constant', parameter: 'Variable', typeParameter: 'TypeParameter', namespace: 'Module', keyword: 'Keyword' };

/** The kinds of `decl` record a block can declare: a body's declarations and a function's parameters. */
const LOCAL_KINDS = new Set(['variable', 'parameter', 'typeParameter', 'type', 'struct', 'enum', 'enumMember',
    'function']);

/** The kinds that sort before the other names of their context. */
const FUNCTION_KINDS = new Set(['function', 'method']);

/** The keywords always followed by more, type names among them, which choosing inserts with a space. */
const SPACED_KEYWORDS = new Set(['auto', 'bool', 'case', 'char', 'compose', 'const', 'constexpr', 'defer', 'do', 'double',
    'else', 'enum', 'export', 'extern', 'float', 'for', 'goto', 'if', 'impl', 'import', 'inline', 'int', 'int128_t',
    'long', 'register', 'restrict', 'short', 'signed', 'static', 'struct', 'switch', 'thread_local', 'trait', 'typedef',
    'uint128_t', 'union', 'unsigned', 'void', 'volatile', 'while', '_Bool', '_Complex', '_Decimal128', '_Decimal32',
    '_Decimal64', '_Imaginary', '_Noreturn', '_Thread_local', '__int128']);

/** The kinds that name a type, which choosing inserts with a space, or with `<>` when generic. */
const TYPE_KINDS = new Set(['struct', 'enum', 'type', 'typeParameter']);

/** The kinds of block that are a function's definition, which holds its parameters. */
const FUNCTION_BLOCKS = new Set(['function', 'method', 'impl']);

/** Each item's reader of its declaration's doc comment, which `resolve` calls when VS Code shows the item's details. */
const docs = new WeakMap();

/**
 * Register the completion provider, which `.` and `:` start, and which gives an item its doc comment when VS Code shows
 * the item's details.
 *
 * @param context - the extension's context.
 */
function registerCompletion(context) {
    const selector = { language: 'cove', scheme: 'file' };
    const provider = { provideCompletionItems: (document, position) => ready(document, false,
        () => complete(document, position)), resolveCompletionItem: resolve };
    context.subscriptions.push(vscode.languages.registerCompletionItemProvider(selector, provider, '.', ':'));
}

/**
 * The items at a position: nothing in a line the build skips; the receiver's members after `.`, `->` or `?.`; the
 * tags of a keyword after `struct`, `union` or `enum`; after `m::` what it reaches, or after `T::` the static
 * functions of `T`; none after another `:` (a label, `case`) or in a number, else the names in scope.
 */
function complete(document, position) {
    const found = entryOf(document);
    const before = document.lineAt(position.line).text.slice(0, position.character);
    const tag = before.match(/\b(struct|union|enum)\s+\w*$/);
    const module = before.match(/\b([A-Za-z_]\w*)::\w*$/);
    const file = document.uri.fsPath;
    const saved = found?.mapping.toSaved(position.line);
    const skipped = (found?.index.skips.get(file) ?? []).some(run => run.first <= saved && saved <= run.last);
    const bound = module && (found.index.bindings.get(file) ?? []).some(b => b.name === module[1]);
    const qualified = () => (bound ? moduleNames(found, file, module[1])
        : staticNames(found, file, position.character - module[0].length, saved));
    const scope = () => (/(?::|\b\d)\w*$/.test(before) ? null : scopeNames(found, file, position));
    const names = !found || skipped ? null : /(?:\.|->)\w*$/.test(before) ? membersAt(found, file, position, before)
        : tag ? tagNames(found, file, tag[1]) : module ? qualified() : scope();
    const texts = new Map();
    const read = path => texts.get(path) ?? texts.set(path, readLines(path)).get(path);
    const linesOf = path => found.index.get(path)?.lines ?? read(path);
    // A space after a chosen name only where nothing follows it on the line, past the rest of the word at the cursor.
    const atEnd = !document.lineAt(position.line).text.slice(position.character).replace(/^\w*/, '');

    const span = m => (m.file && m.character !== undefined ? spanOf(found.index, m) : { first: m.line,
        signature: m.line });

    const doc = m => (m.file && m.character !== undefined ? found.index.docs.get(placeKey(m)) : undefined);

    return names ? [...names.values()].map(m => item(m, linesOf, span(m), doc(m), atEnd ? ' ' : '')) : undefined;
}

/**
 * The members after the `.`, `->` or `?.` before the word at the cursor: those of the type its `dot` line in the index
 * gives, in rank order, the first of a name winning; a method only when its impl is in the file's scope (spec 3.5),
 * and a member starting with `_`, private by convention, only in the file that declares it. With no `dot` line there,
 * as when the line does not parse or the operand's type is not known, none: the diagnostic there says why.
 *
 * @param found - the document's index entry, from `entryOf`.
 * @param file - the document's file, whose scope decides which impls' methods count.
 * @param position - the cursor, in the document as it is now.
 * @param before - the text of the cursor's line before it.
 * @returns a Map from each member's name to the member; null if there are none.
 */
function membersAt(found, file, position, before) {
    const op = before.match(/(\?\.|\.|->)\w*$/);
    const at = op && { line: found.mapping.toSaved(position.line), character: position.character - op[0].length };
    const dot = op && (found.index.dots.get(file) ?? []).find(d => d.line === at.line && d.character === at.character);
    const scope = found.index.scopes.get(file) ?? [];
    const result = new Map();
    const offered = m => (!m.scoped || scope.includes(m.file)) && !(m.name.startsWith('_') && m.file !== file);

    (dot ? found.index.members.get(dot.type) ?? [] : []).filter(offered)
        .forEach(m => result.has(m.name) || result.set(m.name, m));

    return result.size ? result : null;
}

/**
 * The tags of `keyword` (`struct`, `union` or `enum`) the document's file can name after it, as its `tag` lines give
 * them: its module's, those its imports bind and the C tags it sees (spec 2.2).
 */
function tagNames(found, file, keyword) {
    const kind = keyword === 'enum' ? 'enum' : 'struct';
    const tags = (found.index.tags.get(file) ?? []).filter(t => t.keyword === keyword);

    return new Map(tags.map(t => [t.name, { ...t, kind, rank: 0 }]));
}

/**
 * The static functions after `T::`, where `T`, starting at `character` of the saved line `line`, binds no module and
 * names a type: those of the impls in the file's scope (spec 3.5) on the type its record names, through a typedef to
 * its struct.
 */
function staticNames(found, file, character, line) {
    const record = found.entry.records.find(r => r.line === line && r.start === character && TYPE_KINDS.has(r.kind));
    const target = record?.target && (found.index.types.get(placeKey(record.target)) ?? record.target);
    const scope = found.index.scopes.get(file) ?? [];
    const statics = (target ? found.index.statics.get(placeKey(target)) ?? [] : []).filter(m => scope.includes(m.file));

    return new Map(statics.map(m => [m.name, { ...m, rank: 0 }]));
}

/**
 * What `m::name` reaches for a module the document binds as `name` (spec 2.5), by name: the module's export lines, then
 * what it inherits from each module it passes on whole, the first of a name winning, with the names it cannot reach
 * (`none`) taken out; statics only in a test file, and Cove names starting with `_` only in the file that declares
 * them, while C names, a listed `__foo` among them, stay as the compiler resolves them. Each is ranked by how far its
 * module is through the `passes` lines, the module's own first, a module reached otherwise after them, C names last.
 *
 * @param file - the document's file.
 */
function moduleNames(found, file, name) {
    const binding = (found.index.bindings.get(file) ?? []).find(b => b.name === name);
    const reached = binding ? [...exportsOf(found.index, binding.file, new Map()).values()] : [];
    const shown = e => (!e.isStatic || found.index.tests.has(file)) && !isPrivate(found.index, e, file);
    const depth = new Map(binding ? [[binding.file, 0]] : []);
    depth.forEach((d, m) => (found.index.passes.get(m) ?? []).forEach(p => depth.has(p) || depth.set(p, d + 1)));
    const rank = e => (isC(found.index, e) ? depth.size + 1 : depth.get(e.file) ?? depth.size);

    return new Map(reached.filter(shown).map(e => [e.name, { ...e, rank: rank(e) }]));
}

/** Whether an entry of the index, a place with a `name`, is a C declaration (a `cdecl` line). */
function isC(index, entry) {
    return index.cdecls.has(placeKey(entry));
}

/** Whether a Cove name starting with `_`, private by convention, is declared in a file other than `file`. */
function isPrivate(index, entry, file) {
    return entry.name.startsWith('_') && entry.file && entry.file !== file && !isC(index, entry);
}

/**
 * The names the document can use at `position`, by name, the first of a name winning (spec 2.5): the locals of the
 * blocks that hold the cursor, declared before it, innermost and latest first, a generic's type parameters among them
 * and a parameter only in its function's definition, with `self` and `Self` in an impl's function; the file's own
 * declarations, the names its imports bind, the C names it sees (spec 2.2), from its own export and cname lines and
 * those of the modules it imports; its module names; the keywords, and `export` at file scope. Cove names starting
 * with `_` count only in their own file. Each is ranked by its context, the innermost block 0, each block outwards one
 * more, then the file's own names, the imported ones, the C names, the module names and the keywords.
 *
 * @param position - the cursor, in the document as it is now; the index's places are mapped to it by `found.mapping`.
 */
function scopeNames(found, file, position) {
    const { index, entry, mapping } = found;
    const blocks = index.blocks.get(file) ?? [];
    const saved = (line, character) => ({ line, character });
    const now = (line, character) => ({ line: mapping.toCurrent(line), character });
    const holds = (b, line, character) => before(saved(b.line, b.start), saved(line, character)) &&
        !before(saved(b.endLine, b.end), saved(line, character));
    const holdsCursor = b => now(b.line).line >= 0 && now(b.endLine).line >= 0 &&
        before(now(b.line, b.start), position) && !before(now(b.endLine, b.end), position);
    const outer = blocks.find(holdsCursor);
    const own = blocks.filter(b => b === outer || (outer && holds(outer, b.line, b.start)));
    const innermost = r => own.filter(b => holds(b, r.line, r.start)).at(-1);
    const local = r => r.role === 'decl' && LOCAL_KINDS.has(r.kind);
    const visible = (r, b = innermost(r)) => b && holdsCursor(b) &&
        (r.kind !== 'parameter' || FUNCTION_BLOCKS.has(b.kind)) && now(r.line).line >= 0 &&
        before(now(r.line, r.start), position);
    const result = new Map();
    const add = rank => e => !result.has(e.name) && !isPrivate(index, e, file) && result.set(e.name, { ...e, rank });
    const chain = own.filter(holdsCursor); // the blocks that hold the cursor, outermost first
    const depth = chain.length;

    entry.records.filter(local).filter(r => visible(r)).sort((a, b) => b.line - a.line || b.start - a.start)
        .forEach(r => add(depth - 1 - chain.indexOf(innermost(r)))({ name: entry.lines[r.line].slice(r.start, r.end),
            kind: r.kind, file, line: r.line, character: r.start, type: r.detail, local: true }));

    const definition = chain.find(b => FUNCTION_BLOCKS.has(b.kind)); // the function the cursor is in
    [definition?.kind === 'method' && 'self', ['method', 'impl'].includes(definition?.kind) && 'Self']
        .filter(Boolean).forEach(name => add(depth - 1)({ name, kind: name === 'self' ? 'parameter' : 'struct',
            file: '' }));

    const done = new Map();
    const bound = index.bindings.get(file) ?? [];
    const cNames = module => [...exportsOf(index, module, done).values(), ...index.cnames.get(module) ?? []]
        .filter(e => isC(index, e));
    [...exportsOf(index, file, done).values()].filter(e => e.file === file && !isC(index, e)).forEach(add(depth));
    cNames(file).forEach(add(depth + 2));
    ownCNames(found, file, position).forEach(add(depth + 2));
    (index.imports.get(file) ?? []).forEach(add(depth + 1));
    bound.forEach(b => cNames(b.file).forEach(add(depth + 2)));
    bound.forEach(b => add(depth + 3)({ name: b.name, kind: 'namespace', file: '', type: b.file }));
    // `return` takes a value unless its function returns `void`, as its `top` record, at its block's start, says.
    const starts = r => r.role === 'top' && r.line === definition.line && r.start === definition.start;
    const enclosing = definition && entry.records.find(starts);
    const returnsVoid = /^void \(/.test(enclosing?.detail ?? '');
    const spaced = name => SPACED_KEYWORDS.has(name) || (name === 'return' && !returnsVoid);
    index.keywords.filter(k => k !== 'self' && k !== 'Self').concat(outer ? [] : ['export'])
        .forEach(name => add(depth + 4)({ name, kind: 'keyword', file: '', spaced: spaced(name) }));

    return result;
}

/**
 * The C names the file's own preprocessor lines bring that are in effect on the cursor's line, as its `csee` lines say:
 * on the lines after the one that brings each and before the one that ends it; none while either line was edited
 * since the check, as found's mapping tells.
 */
function ownCNames(found, file, position) {
    const { index, mapping } = found;
    const fixed = line => line < 0 || line === Infinity; // the top, or no end
    const now = line => (fixed(line) ? line : mapping.toCurrent(line));
    const kept = line => fixed(line) || now(line) >= 0;
    const inEffect = c => kept(c.from) && kept(c.until) && now(c.from) < position.line && position.line < now(c.until);

    return (index.csees.get(file) ?? []).filter(inEffect);
}

/** Whether place `a`, `{ line, character }`, comes before place `b`. */
function before(a, b) {
    return a.line < b.line || (a.line === b.line && a.character < b.character);
}

/** A module's names, by name: its export lines, then those it inherits; `none` lines block a name, then go. */
function exportsOf(index, module, done) {
    if (!done.has(module)) {
        const result = new Map((index.exports.get(module) ?? []).map(e => [e.name, e]));

        for (const passed of index.passes.get(module) ?? []) {
            exportsOf(index, passed, done).forEach((e, name) => result.set(name, result.get(name) ?? e));
        }

        [...result].filter(([, e]) => e.kind === 'none').forEach(([name]) => result.delete(name));
        done.set(module, result);
    }

    return done.get(module);
}

/**
 * A completion item: a field and a local show their type, anything else its declaration's lines, `span`, read through
 * `linesOf`. It sorts by
 * its rank, then functions before other names, then by name, as VS Code orders equally good matches by `sortText`.
 * Choosing it inserts a module name with `::` and opens completion again, a function or method with its brackets, the
 * cursor inside when it takes arguments, a type with `space`, a generic one or a generic function with `<>` and a stop
 * per type parameter first, a keyword always followed by more with `space` (`member.spaced`), and anything else as
 * named; `space` is a space where nothing follows on the line, else empty. An item whose declaration has a file gets
 * that declaration's doc comment, at `doc` (parseIndex's `docs`), as its documentation when VS Code resolves it
 * (`resolve`).
 */
function item(member, linesOf, span, doc, space) {
    const result = new vscode.CompletionItem(member.name, vscode.CompletionItemKind[ITEM_KINDS[member.kind]]);
    result.sortText = `${String(member.rank).padStart(3, '0')}${FUNCTION_KINDS.has(member.kind) ? 0 : 1}${member.name}`;
    const typed = member.kind === 'property' || member.kind === 'composed' || member.local;
    const line = member.file && !typed ? declarationOf(linesOf(member.file), span.first, span.signature, doc) : '';
    result.detail = line ? line.replace(/\s*\{.*$/, '') : member.type;

    if (member.file) {
        docs.set(result, () => docOf(linesOf(member.file), doc));
    }

    if (member.kind === 'namespace') {
        result.insertText = `${member.name}::`;
        result.command = { command: 'editor.action.triggerSuggest', title: 'Complete' };

        return result;
    }

    // A generic's type parameters, from its declaration's line, each a stop named after it, bounds left out.
    const escape = text => text.replace(/[$}\\]/g, '\\$&');
    const params = line.match(new RegExp(`\\b${member.name}\\s*<([^>]*)>`))?.[1].split(',') ?? [];
    const stops = params.map((p, i) => `\${${i + 1}:${escape(p.split(':')[0].trim())}}`).join(', ');
    const generic = params.length > 0;
    const name = escape(member.name);

    if (FUNCTION_KINDS.has(member.kind)) {
        const list = member.type?.match(/\((.*)\)$/)?.[1] ?? line.match(/\(([^)]*)\)/)?.[1] ?? '';
        const args = list.split(',').filter(p => p.trim() && p.trim() !== 'void').length >
            (member.kind === 'method' ? 1 : 0);
        const inside = args ? `$${params.length + 1}` : '';
        result.insertText = generic ? new vscode.SnippetString(`${name}<${stops}>(${inside})`) :
            args ? new vscode.SnippetString(`${name}($0)`) : `${member.name}()`;
    } else if (TYPE_KINDS.has(member.kind)) {
        result.insertText = generic ? new vscode.SnippetString(`${name}<${stops}>${space}$0`) : member.name + space;
    } else if (member.spaced) {
        result.insertText = member.name + space;
    }

    return result;
}

/** An item with its declaration's doc comment as its documentation, when it has one. */
function resolve(item) {
    const doc = docs.get(item)?.() ?? '';

    if (doc) {
        item.documentation = new vscode.MarkdownString(doc);
    }

    return item;
}

module.exports = { registerCompletion, membersAt, moduleNames, scopeNames };
