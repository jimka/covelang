// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Completion after `.` and `m::`, from the index of the last check (docs/build.md, The editor index): the fields and
// methods of the type before the `.`, which the index lists under that type's spelling, and the declarations of a
// module. The line being typed has no records, so the type comes from records of the same name on unchanged lines.
// Only what the file can reach is offered: methods of impls in its scope (spec 3.5), as the index's scope lines say,
// and after `m::` what `m::name` reaches (spec 2.5), as the index's export lines say.
'use strict';

const vscode = require('vscode');
const { readLines } = require('./check');
const { entryOf, declarationOf } = require('./index');

/** VS Code's item kind for each kind a member or a module's declaration has. */
const ITEM_KINDS = { property: 'Field', composed: 'Field', method: 'Method', struct: 'Struct', enum: 'Enum',
    type: 'Class', interface: 'Interface', function: 'Function', variable: 'Variable', enumMember: 'EnumMember',
    macro: 'Constant' };

/** The kinds of record whose detail is the type of a value that a receiver can start with. */
const VALUE_KINDS = new Set(['variable', 'parameter', 'function', 'macro']);

/** What a call and a subscript become in the text before the cursor, once their brackets are taken out. */
const CALL = '\u0001';
const INDEX = '\u0002';

/** The qualifiers at the end of a type's spelling, which belong to the outermost pointer. */
const TRAILING_QUALIFIERS = /(?:\s*\b(?:const|volatile|restrict|_Atomic))+$/;

/**
 * Register the completion provider, which `.` and `:` start.
 *
 * @param context - the extension's context.
 */
function registerCompletion(context) {
    const selector = { language: 'cove', scheme: 'file' };
    const provider = { provideCompletionItems: complete };
    context.subscriptions.push(vscode.languages.registerCompletionItemProvider(selector, provider, '.', ':'));
}

/** The items at a position: what `m::` reaches after it, the receiver's members after `.`; else none. */
function complete(document, position) {
    const found = entryOf(document);
    const before = document.lineAt(position.line).text.slice(0, position.character);
    const module = before.match(/\b([A-Za-z_]\w*)::\w*$/);
    const file = document.uri.fsPath;
    const members = () => membersAt(found, file, position.line, before);
    const names = !found ? null : module ? moduleNames(found, file, module[1]) : members();
    const texts = new Map();
    const read = path => texts.get(path) ?? texts.set(path, readLines(path)).get(path);
    const linesOf = path => found.index.get(path)?.lines ?? read(path);

    return names ? [...names.values()].map(m => item(m, linesOf)) : undefined;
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
 * `scope`, the files of the modules whose impls the file can call. The first member of a name wins.
 */
function membersOf(index, scope, type, result = new Map()) {
    const own = t => (index.members.get(t) ?? []).filter(m => m.kind !== 'method' || scope.includes(m.file));

    for (let level = type && unqualified(type); level; level = pointee(level)) {
        for (let depth = [level], seen = new Set(depth); depth.length;) {
            const members = depth.flatMap(own);
            members.forEach(member => result.set(member.name, result.get(member.name) ?? member));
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
 * them, while C names, a listed `__foo` among them, stay as the compiler resolves them.
 *
 * @param file - the document's file.
 */
function moduleNames(found, file, name) {
    const binding = found.entry.records.find(r => r.kind === 'namespace' && r.target &&
        found.entry.lines[r.line].slice(r.start, r.end) === name);
    const reached = binding ? [...exportsOf(found.index, binding.target.file, new Map()).values()] : [];

    const isPrivate = e => e.name.startsWith('_') && e.file !== file && e.file.endsWith('.cove');
    const shown = e => (!e.isStatic || found.index.tests.has(file)) && !isPrivate(e);

    return new Map(reached.filter(shown).map(e => [e.name, e]));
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

/** A completion item: a field shows its type, anything else its declaration's line, read through `linesOf`. */
function item(member, linesOf) {
    const result = new vscode.CompletionItem(member.name, vscode.CompletionItemKind[ITEM_KINDS[member.kind]]);
    const isField = member.kind === 'property' || member.kind === 'composed';
    const line = member.file && !isField ? declarationOf(linesOf(member.file), member.line) : '';
    result.detail = line ? line.replace(/\s*\{.*$/, '') : member.type;

    return result;
}

module.exports = { registerCompletion, membersAt, moduleNames };
