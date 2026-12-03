// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Completion from the index of the last check (docs/build.md, The editor index): after `.` the fields and methods of
// the type before it, which the index lists under that type's spelling; after `m::` the declarations of a module; and
// elsewhere the names in scope. The line being typed has no records, so a type comes from records of the same name on
// unchanged lines. Only what the file can reach is offered: methods of impls in its scope (spec 3.5), as the index's
// scope lines say, after `m::` what `m::name` reaches (spec 2.5), as its export lines say, and elsewhere the locals of
// the blocks that hold the cursor and the names the file sees, as its block, export, import and binding lines say.
'use strict';

const vscode = require('vscode');
const { readLines } = require('./check');
const { entryOf, declarationOf, commentOf, ready } = require('./index');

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
    'else', 'enum', 'extern', 'float', 'for', 'goto', 'if', 'impl', 'import', 'inline', 'int', 'int128_t', 'long',
    'register', 'restrict', 'short', 'signed', 'static', 'struct', 'switch', 'thread_local', 'trait', 'typedef',
    'uint128_t', 'union', 'unsigned', 'void', 'volatile', 'while', '_Bool', '_Complex', '_Decimal128', '_Decimal32',
    '_Decimal64', '_Imaginary', '_Noreturn', '_Thread_local', '__int128']);

/** The kinds that name a type, which choosing inserts with a space, or with `<>` when generic. */
const TYPE_KINDS = new Set(['struct', 'enum', 'type', 'typeParameter']);

/** The kinds of record whose detail is the type of a value that a receiver can start with. */
const VALUE_KINDS = new Set(['variable', 'parameter', 'function', 'macro']);

/** What a call and a subscript become in the text before the cursor, once their brackets are taken out. */
const CALL = '\u0001';
const INDEX = '\u0002';

/** The qualifiers at the end of a type's spelling, which belong to the outermost pointer. */
const TRAILING_QUALIFIERS = /(?:\s*\b(?:const|volatile|restrict|_Atomic))+$/;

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
 * The items at a position: what `m::` reaches after it, the receiver's members after `.`, none after `->`, another
 * `:` (a label, `case`, another `::`) or in a number, else the names in scope.
 */
function complete(document, position) {
    const found = entryOf(document);
    const before = document.lineAt(position.line).text.slice(0, position.character);
    const module = before.match(/\b([A-Za-z_]\w*)::\w*$/);
    const file = document.uri.fsPath;
    const members = () => membersAt(found, file, position.line, before);
    const scope = () => (/(?:->|:|\b\d)\w*$/.test(before) ? null : scopeNames(found, file, position));
    const names = !found ? null : module ? moduleNames(found, file, module[1]) : /\.\w*$/.test(before) ? members() :
        scope();
    const texts = new Map();
    const read = path => texts.get(path) ?? texts.set(path, readLines(path)).get(path);
    const linesOf = path => found.index.get(path)?.lines ?? read(path);
    // A space after a chosen name only where nothing follows it on the line, past the rest of the word at the cursor.
    const atEnd = !document.lineAt(position.line).text.slice(position.character).replace(/^\w*/, '');

    return names ? [...names.values()].map(m => item(m, linesOf, atEnd ? ' ' : '')) : undefined;
}

/**
 * The members of the receiver that `before`, the text of line `line` up to the cursor, ends with: a name, then any
 * fields, method calls and subscripts, each after `.` or `?.`, then `.` or `?.` and the start of a member's name.
 * Members starting with `_`, private by convention, count only in the file that declares them.
 *
 * @param found - the document's index entry, from `entryOf`.
 * @param file - the document's file, whose scope decides which impls' methods count.
 * @returns a Map from each member's name to the member; null if the receiver's type is not known or has none.
 */
function membersAt(found, file, line, before) {
    const scope = found.index.scopes.get(file) ?? [];
    let text = before;

    for (let last = null; last !== text;) {
        last = text;
        text = text.replace(/\([^()]*\)/g, CALL).replace(/\[[^[\]]*\]/g, INDEX);
    }

    const chain = text.match(/([A-Za-z_]\w*)((?:[\u0001\u0002]|\??\.[A-Za-z_]\w*)*)\??\.\w*$/);
    let type = chain && typeOfName(found, chain[1], line);

    for (const step of chain?.[2].match(/[\u0001\u0002]|\w+/g) ?? []) {
        const member = step === CALL || step === INDEX ? null : membersOf(found.index, scope, type).get(step);
        type = step === CALL ? returnType(type) : step === INDEX ? elementType(type) : member?.type;
    }

    const members = type ? membersOf(found.index, scope, type) : null;
    const isPrivate = ([name, member]) => name.startsWith('_') && member.file !== file;
    [...(members ?? [])].filter(isPrivate).forEach(([name]) => members.delete(name));

    return members?.size ? members : null;
}

/**
 * The type of `name` at line `line` now: the detail of the nearest record at or above that line, on a line not edited
 * since the index was made, that names a variable, parameter, function or macro called `name`.
 */
function typeOfName(found, name, line) {
    let best = null;

    for (const r of found.entry.records) {
        const now = found.mapping.toCurrent(r.line);
        const named = found.entry.lines[r.line].slice(r.start, r.end) === name;

        if (named && r.role !== 'top' && r.detail && VALUE_KINDS.has(r.kind) && now >= 0 && now <= line &&
            (!best || now >= best.now)) {
            best = { now, type: r.detail };
        }
    }

    return best?.type ?? null;
}

/**
 * The members of a value of `type`, by name: at each pointer level, outermost first, the members the index lists
 * under that level's spelling, then those of the structs its composed fields hold, one depth at a time (spec 5.2), each
 * struct once, as two spelled alike may compose each other. A method counts only when its impl is in a module of
 * `scope`, the files of the modules whose impls the file can call. The first member of a name wins, ranked by the
 * level and depth that gave it, so that own members sort before promoted ones.
 */
function membersOf(index, scope, type, result = new Map()) {
    const own = t => (index.members.get(t) ?? []).filter(m => m.kind !== 'method' || scope.includes(m.file));
    let rank = 0;

    for (let level = type && unqualified(type); level; level = pointee(level)) {
        for (let depth = [level], seen = new Set(depth); depth.length; rank++) {
            const members = depth.flatMap(own);
            const add = member => result.has(member.name) || result.set(member.name, { ...member, rank });
            members.forEach(add);
            depth = members.filter(m => m.kind === 'composed' && !seen.has(m.type)).map(m => seen.add(m.type) && m.type);
        }
    }

    return result;
}

/** A type's spelling without its own qualifiers: a pointer's after its `*`, any other type's before it. */
function unqualified(type) {
    const bare = type.replace(TRAILING_QUALIFIERS, '');

    return bare.endsWith('*') ? bare : bare.replace(/^(?:(?:const|volatile|restrict|_Atomic) )+/, '');
}

/** What a pointer points to, without its qualifiers; null for any other type. */
function pointee(type) {
    return type.endsWith('*') ? unqualified(type.slice(0, -1).trimEnd()) : null;
}

/** An array's or a pointer's element; null for any other type. */
function elementType(type) {
    const bare = type && unqualified(type);

    return bare?.endsWith('[]') ? bare.slice(0, -2) : bare && pointee(bare);
}

/** A function type's result, `int` in `int (const struct Point *)`; null for any other type. */
function returnType(type) {
    return type?.match(/^(.*) \(.*\)$/)?.[1] ?? null;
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
    const shown = e => (!e.isStatic || found.index.tests.has(file)) && !isPrivate(e, file);
    const depth = new Map(binding ? [[binding.file, 0]] : []);
    depth.forEach((d, m) => (found.index.passes.get(m) ?? []).forEach(p => depth.has(p) || depth.set(p, d + 1)));
    const rank = e => (e.file.endsWith('.cove') ? depth.get(e.file) ?? depth.size : depth.size + 1);

    return new Map(reached.filter(shown).map(e => [e.name, { ...e, rank: rank(e) }]));
}

/** Whether a Cove name starting with `_`, private by convention, is declared in a file other than `file`. */
function isPrivate(entry, file) {
    return entry.name.startsWith('_') && entry.file !== file && entry.file.endsWith('.cove');
}

/**
 * The names the document can use at `position`, by name, the first of a name winning (spec 2.5): the locals of the
 * blocks that hold the cursor, declared before it, innermost and latest first, with `self` and `Self` in an impl's
 * function; the file's own declarations, the names its imports bind, the C names it sees (spec 2.2), from its own
 * export lines and those of the modules it imports; its module names; the keywords. Cove names starting with `_` count
 * only in their own file. Each is ranked by its context, the innermost block 0, each block outwards one more, then the
 * file's own names, the imported ones, the C names, the module names and the keywords.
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
    const visible = (r, b = innermost(r)) => b && holdsCursor(b) && (r.kind !== 'parameter' || b.kind !== 'block') &&
        now(r.line).line >= 0 && before(now(r.line, r.start), position);
    const result = new Map();
    const add = rank => e => !result.has(e.name) && !isPrivate(e, file) && result.set(e.name, { ...e, rank });
    const chain = own.filter(holdsCursor); // the blocks that hold the cursor, outermost first
    const depth = chain.length;

    entry.records.filter(local).filter(r => visible(r)).sort((a, b) => b.line - a.line || b.start - a.start)
        .forEach(r => add(depth - 1 - chain.indexOf(innermost(r)))({ name: entry.lines[r.line].slice(r.start, r.end),
            kind: r.kind, file: '', type: r.detail }));

    [outer?.kind === 'method' && 'self', ['method', 'impl'].includes(outer?.kind) && 'Self'].filter(Boolean)
        .forEach(name => add(depth - 1)({ name, kind: name === 'self' ? 'parameter' : 'struct', file: '' }));

    const done = new Map();
    const isC = e => !e.file.endsWith('.cove');
    const bound = index.bindings.get(file) ?? [];
    [...exportsOf(index, file, done).values()].filter(e => e.file === file || isC(e))
        .forEach(e => add(isC(e) ? depth + 2 : depth)(e));
    (index.imports.get(file) ?? []).forEach(add(depth + 1));
    bound.forEach(b => [...exportsOf(index, b.file, done).values()].filter(isC).forEach(add(depth + 2)));
    bound.forEach(b => add(depth + 3)({ name: b.name, kind: 'namespace', file: '', type: b.file }));
    // `return` takes a value unless its function returns `void`, as its `top` record, at its block's start, says.
    const starts = r => r.role === 'top' && r.line === outer.line && r.start === outer.start;
    const enclosing = outer && entry.records.find(starts);
    const returnsVoid = /^void \(/.test(enclosing?.detail ?? '');
    const spaced = name => SPACED_KEYWORDS.has(name) || (name === 'return' && !returnsVoid);
    index.keywords.filter(k => k !== 'self' && k !== 'Self')
        .forEach(name => add(depth + 4)({ name, kind: 'keyword', file: '', spaced: spaced(name) }));

    return result;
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
 * A completion item: a field shows its type, anything else its declaration's line, read through `linesOf`. It sorts by
 * its rank, then functions before other names, then by name, as VS Code orders equally good matches by `sortText`.
 * Choosing it inserts a module name with `::` and opens completion again, a function or method with its brackets, the
 * cursor inside when it takes arguments, a type with `space`, a generic one or a generic function with `<>` and a stop
 * per type parameter first, a keyword always followed by more with `space` (`member.spaced`), and anything else as
 * named; `space` is a space where nothing follows on the line, else empty. An item whose declaration has a file gets
 * that declaration's doc comment as its documentation when VS Code resolves it (`resolve`).
 */
function item(member, linesOf, space) {
    const result = new vscode.CompletionItem(member.name, vscode.CompletionItemKind[ITEM_KINDS[member.kind]]);
    result.sortText = `${String(member.rank).padStart(3, '0')}${FUNCTION_KINDS.has(member.kind) ? 0 : 1}${member.name}`;
    const isField = member.kind === 'property' || member.kind === 'composed';
    const line = member.file && !isField ? declarationOf(linesOf(member.file), member.line) : '';
    result.detail = line ? line.replace(/\s*\{.*$/, '') : member.type;

    if (member.file) {
        docs.set(result, () => commentOf(linesOf(member.file), member.line));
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

module.exports = { registerCompletion, membersAt, moduleNames, scopeNames, unqualified, elementType, returnType };
