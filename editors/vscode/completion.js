// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Completion from the index of a check of the text as it is (docs/build/editor-index.md, The editor index): after
// `import ` the next segment of the modules an import could name, as the index's importable lines say, and inside an
// import's `{ }` the names that list can name, or why Cove cannot tell them; after `.`, `->` and `?.` the members of
// the receiver's type, which the check gives at that operator; after `struct`, `union` and `enum` the tags of that
// keyword the file sees; after `m::` the declarations of a module, after `T::` the static functions of a type; and
// elsewhere the names in scope; in lines the build skips, nothing. Only what the file can reach is offered: methods of
// impls in its scope (spec 3.5) that a call reaches, as the index's scope and shadowed lines say, the static functions
// `T::f` reaches, as its static lines say, after `m::` what `m::name` reaches (spec 2.5), as its export lines say, and
// elsewhere the locals of the blocks that hold the cursor and the names the file sees, as its block, export, cname,
// import and binding lines say.
'use strict';

const path = require('path');
const vscode = require('vscode');
const { checkTarget, checkWith, keyOf, readLines, targetsOf } = require('./check');
const { entryOf, declarationOf, docRangeOf, docTextOf, spanOf, placeKey, ready, indexes, parseIndex, exportsOf,
    reachedFrom, ownNames, declaredAt, limitsText, limitsOf } = require('./index');
const { importsOf } = require('./module');

/** VS Code's item kind for each kind a member or a module's declaration has. */
const ITEM_KINDS = { property: 'Field', composed: 'Field', method: 'Method', struct: 'Struct', enum: 'Enum',
    type: 'Class', interface: 'Interface', function: 'Function', variable: 'Variable', enumMember: 'EnumMember',
    macro: 'Constant', parameter: 'Variable', typeParameter: 'TypeParameter', namespace: 'Module', keyword: 'Keyword',
    module: 'Module', folder: 'Folder' };

/** The kinds of `decl` record a block can declare: a body's declarations and a function's parameters. */
const LOCAL_KINDS = new Set(['variable', 'parameter', 'typeParameter', 'type', 'struct', 'enum', 'enumMember',
    'function']);

/** The kinds that sort before the other names of their context. */
const FUNCTION_KINDS = new Set(['function', 'method']);

/** The keywords always followed by more, type names among them, which choosing inserts with a space. */
const SPACED_KEYWORDS = new Set(['auto', 'bool', 'case', 'char', 'complex', 'compose', 'const', 'constexpr', 'defer',
    'do', 'double', 'else', 'enum', 'export', 'extern', 'float', 'for', 'goto', 'if', 'impl', 'import', 'inline', 'int',
    'int128_t', 'long', 'restrict', 'short', 'signed', 'static', 'struct', 'switch', 'thread_local', 'trait', 'typedef',
    'uint128_t', 'union', 'unsigned', 'void', 'volatile', 'while', '__int128']);

/** The kinds that name a type, which choosing inserts with a space, or with `<>` when generic. */
const TYPE_KINDS = new Set(['struct', 'enum', 'type', 'typeParameter']);

/** The `struct`, `union` or `enum` (group 1) before the word being typed, which names a tag. */
const TAG = /\b(struct|union|enum)\s+\w*$/;

/** The kinds of block that are a function's definition, which holds its parameters. */
const FUNCTION_BLOCKS = new Set(['function', 'method', 'impl']);

/** An import path being typed: the segments typed with their `::` (group 1), a word. */
const IMPORT_PATH = /^\s*import\s+((?:[A-Za-z_]\w*\s*::\s*)*)\w*$/;

/** A line starting an import of a module, its path (group 1) followed by `;`, `{` or `as`. */
const IMPORT_NAMED = /^\s*import\s+([A-Za-z_]\w*(?:\s*::\s*[A-Za-z_]\w*)*)\s*(?:[;{]|as\b)/;

/** A line starting an import statement, of a module or a C header. */
const IMPORT_HEAD = /^\s*import\b/;

/** An import list being typed up to the cursor: the path (group 1), then after an optional `as`, the entries (group 2). */
const IMPORT_LIST = /^\s*import\s+([A-Za-z_]\w*(?:\s*::\s*[A-Za-z_]\w*)*)(?:\s+as\s+\w+)?\s*\{([^{}]*)$/;

/** An export line's module path being typed: the segments typed with their `::` (group 1), a word (spec 2.2). */
const EXPORT_PATH = /^\s*export\s+((?:[A-Za-z_]\w*\s*::\s*)*)\w*$/;

/** An export list being typed up to the cursor: its entries (group 1), the last one the cursor's (spec 2.2). */
const EXPORT_LIST = /^\s*export\s*\{([^{}]*)$/;

/**
 * The line a check that printed no index ends with: the error that stopped it, its place (groups 1 and 2, the line)
 * when it has one, and its message (group 3), or that Cove cannot tell (docs/build/editor-index.md, The editor index).
 */
const STOPPED = /^cove: note: no index: (?:([^\s:][^:]*):(\d+):\d+: )?(.*)$/m;

/** Why an import list gets no names in a workspace not trusted, where no check runs (check.js). */
const UNTRUSTED_LIST = 'Cove runs no check until the workspace is trusted';

/** Why an import list gets no names with the setting `cove.checkOnSave` off, under which no check runs (check.js). */
const CHECKS_OFF = 'cove.checkOnSave is off, so no check runs';

/** Each build's checks without a list, by its index, then `<file>\0<path>`: promises of `{ index }` or `{ reason }`. */
const listChecks = new WeakMap();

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
 * The items at a position: inside an import's `{ }` the names its list can name, a promise of them; after `import `
 * the next segments of import paths, from the index holding the file, else from its target's; after `export ` the next
 * segments of the file's import paths, and inside `export {` the names an entry can name; nothing in a line the
 * build skips; the receiver's members after `.`, `->` or `?.`; the tags of a keyword after `struct`, `union` or
 * `enum`; after `m::` what it reaches, or after `T::` the static functions of `T`; none after another `:` (a label,
 * `case`) or in a number, else the names in scope. After `.` at an argument's start, the parameters a named argument
 * may name there (membersAt).
 */
function complete(document, position) {
    const found = entryOf(document);
    const before = document.lineAt(position.line).text.slice(0, position.character);
    const tag = before.match(TAG);
    const module = qualifierBefore(before);
    const file = document.uri.fsPath;
    const answering = () => found?.index ?? indexes.get(keyOf(checkTarget(file)));
    const list = listAt(document, position);
    const path = before.match(IMPORT_PATH);

    if (list) {
        return listItems(answering(), document, position, list);
    }

    if (path) {
        return importItems(answering(), found, document, position, path[1].replace(/\s+/g, ''));
    }

    const exportPath = before.match(EXPORT_PATH);
    const exportList = before.match(EXPORT_LIST);

    if (exportPath) {
        return exportItems(answering(), found, document, position, exportPath[1].replace(/\s+/g, ''));
    }

    if (exportList && found) {
        return exportNames(found, file, exportList[1], module?.[1]);
    }

    const saved = found?.mapping.toSaved(position.line);
    const bound = module && !module[2] && (found.index.bindings.get(file) ?? []).some(b => b.name === module[1]);
    const qualified = () => (bound ? moduleNames(found, file, module[1])
        : staticNames(found, file, position.character - module[0].length, saved));
    const names = !found || isSkipped(found, file, position) ? null
        : scopeWord(found, document, position) !== null ? scopeNames(found, file, position)
        : /(?:\.|->)\w*$/.test(before) ? membersAt(found, file, position, before)
        : tag ? tagNames(found, file, tag[1]) : module ? qualified() : null;

    return names ? itemsFrom(found.index, names, spaceAt(document, position), file) : undefined;
}

/** A space, for after a chosen name, where nothing follows the word at the cursor on its line, else ''. */
function spaceAt(document, position) {
    return document.lineAt(position.line).text.slice(position.character).replace(/^\w*/, '') ? '' : ' ';
}

/** Whether the build skips the line of `position`, as the index says. */
function isSkipped(found, file, position) {
    const saved = found.mapping.toSaved(position.line);

    return (found.index.skips.get(file) ?? []).some(run => run.first <= saved && saved <= run.last);
}

/**
 * The part of a word before the cursor, '' for none, where completion offers the names in scope; null elsewhere: in an
 * import or export statement's path or list, after `.`, `->`, `:` or a tag's keyword, in a number, in a line the build
 * skips and in a document no index holds.
 *
 * @param found - the document's entry, or null.
 */
function scopeWord(found, document, position) {
    const before = document.lineAt(position.line).text.slice(0, position.character);
    const elsewhere = [/(?:\.|->|:|\b\d)\w*$/, TAG, IMPORT_PATH, EXPORT_PATH, EXPORT_LIST].some(r => r.test(before));

    return !found || elsewhere || listAt(document, position) || isSkipped(found, document.uri.fsPath, position)
        ? null : before.match(/\w*$/)[0];
}

/**
 * The items of `names`, a Map of members by name, each with its declaration's lines as `index` gives them and the text
 * hover shows for it (docTextOf), a number type's after its size and limits (limitsOf), a module's at its file's start,
 * its module doc comment, a keyword's, `self`'s and `Self`'s its text, the lines of a file the index does not
 * hold read from disk.
 *
 * @param space - what `item` inserts after a type or a spaced keyword.
 * @param file - the document's file, whose scope decides the impls hover's text lists.
 */
function itemsFrom(index, names, space, file) {
    const texts = new Map();
    const read = path => texts.get(path) ?? texts.set(path, readLines(path)).get(path);
    const linesOf = path => index.get(path)?.lines ?? read(path);

    const span = m => (m.file && m.character !== undefined ? spanOf(index, m) : { first: m.line,
        signature: m.line });

    const doc = m => (m.file && m.character !== undefined ? docRangeOf(index, m, m) : undefined);

    // A module item names its module's file as its type.
    const documented = m => (m.kind === 'namespace' || m.kind === 'module' ? m.type && { file: m.type, line: 0,
        character: 0 } : m.file && m.character !== undefined && m);

    // A keyword, `self` or `Self` (`word`), which no file declares, has its text in the index (`worddoc` lines).
    const word = m => m.word && index.wordDocs.get(m.name);
    const text = m => {
        const at = documented(m);
        const parts = at ? () => [limitsOf(index, at, m.name), docTextOf(index, at, linesOf, m, file)]
            : word(m) && (() => [limitsText(index, m.name), word(m)]);

        return parts && (() => parts().filter(Boolean).join('\n\n'));
    };

    return [...names.values()].map(m => item(m, linesOf, span(m), doc(m), space, text(m)));
}

/**
 * The items after `import ` and the segments `prefix`: the next segment of each module the
 * index's `importable` lines name under `prefix`, a module that ends there bare with its file as detail, a folder of
 * modules with `::`, both for a name that is both, alphabetically. The document's own module and each module another
 * import statement of the document names are left out, the statements by the index's `importstmt` places on lines
 * unchanged since, or from the text when no index holds the document, the one on the cursor's line not counting, and
 * a test file of a project's source root, unless the document is one (spec 7.8).
 *
 * @param index - the index answering, or undefined.
 * @param found - the document's entry, or null.
 * @param position - the cursor, whose line holds the statement being typed.
 * @param prefix - the segments typed, each with its `::`, spaces taken out.
 * @returns the items, or undefined with no index.
 */
function importItems(index, found, document, position, prefix) {
    const file = document.uri.fsPath;
    const now = line => found.mapping.toCurrent(line);
    const other = im => [now(im.from.line), now(im.to.line)].every(line => line >= 0 && line !== position.line);
    // With no index holding the file, its other statements are read from its text, a path on its `import` line.
    const written = () => document.getText().split('\n').filter((_, n) => n !== position.line)
        .map(text => text.match(IMPORT_NAMED)?.[1].replace(/\s+/g, '')).filter(Boolean);
    const taken = new Set(found ? importsOf(found.index, file).filter(other).map(im => im.path) : written());
    // A test file of a project's source root (spec 7.8), which alone is offered the others: by the mark of its own
    // line, else, for a file under a project's source/ that the index does not list yet, by its module name. A file
    // outside a project is none.
    const testFile = index?.importable.find(m => m.file === file)?.test
        ?? (checkTarget(file).key !== file && /(?:^|\/)[^./]*_test\.[^/]*$/.test(file));
    const items = new Map();

    for (const m of index?.importable ?? []) {
        const [next, ...rest] = m.name.slice(prefix.length).split('::');
        const key = rest.length ? `${next}::` : next;
        const offered = m.file !== file && !taken.has(m.name) && (!m.test || testFile);

        if (m.name.startsWith(prefix) && offered && !items.has(key)) {
            items.set(key, rest.length ? { name: next, kind: 'folder', file: '', rank: 0 }
                : { name: next, kind: 'module', file: '', type: m.file, rank: 0 });
        }
    }

    return index ? itemsFrom(index, items, '', file) : undefined;
}

/**
 * The items after `export ` and the segments `prefix` (spec 2.2): the next segment of each module path of the file's
 * import statements under `prefix`, a path that ends there as a module, one that goes on as a folder with `::`, both
 * for a name that is both, alphabetically; the paths from the index's `importstmt` lines, else from the text.
 *
 * @param index - the index answering, or undefined.
 * @param found - the document's entry, or null.
 * @param prefix - the segments typed, each with its `::`, spaces taken out.
 * @returns the items, or undefined with no index.
 */
function exportItems(index, found, document, position, prefix) {
    const file = document.uri.fsPath;
    const written = () => document.getText().split('\n').filter((_, n) => n !== position.line)
        .map(text => text.match(IMPORT_NAMED)?.[1].replace(/\s+/g, '')).filter(Boolean);
    const paths = found ? (found.index.statements.get(file) ?? []).map(s => s.path).filter(Boolean) : written();
    const items = new Map();

    for (const name of paths.filter(each => each.startsWith(prefix)).sort()) {
        const [next, ...rest] = name.slice(prefix.length).split('::');
        const key = rest.length ? `${next}::` : next;

        if (!items.has(key)) {
            items.set(key, rest.length ? { name: next, kind: 'folder', file: '', rank: 0 } : { name: next,
                kind: 'module', file: '', type: index?.importable.find(m => m.name === name)?.file, rank: 0 });
        }
    }

    return index ? itemsFrom(index, items, '', file) : undefined;
}

/**
 * The items of an export list's entry being typed, each inserted bare (spec 2.2): after `m::`, what `m::name` reaches;
 * else the module names the file binds, the names its import lists bind by their own names, and the C names of its own
 * headers that it does not pass on yet (its `cprivate` lines), without the entries the line lists already.
 *
 * @param entries - the list's text up to the cursor.
 * @param qualifier - the module name before `::` at the cursor, or undefined.
 */
function exportNames(found, file, entries, qualifier) {
    const index = found.index;
    const listed = entries.split(',').slice(0, -1).map(entry => entry.trim());
    // Each inserted bare, but a module name, which goes on with `::`.
    const bare = names => itemsFrom(index, names, '', file).map((i, n) => ([...names.values()][n].kind === 'namespace'
        ? i : Object.assign(i, { insertText: i.label, command: undefined })));

    if (qualifier) {
        return bare(moduleNames(found, file, qualifier));
    }

    const lines = index.get(file)?.lines ?? [];
    const own = entry => lines[entry.start.line]?.slice(entry.start.character, entry.end.character) === entry.name;
    const byOwnName = (index.statements.get(file) ?? []).flatMap(s => s.entries).filter(e => e.name !== '*' && own(e))
        .map(e => e.name);
    const imported = (index.imports.get(file) ?? []).filter(e => byOwnName.includes(e.name));
    const modules = (index.bindings.get(file) ?? []).map(b => ({ name: b.name, kind: 'namespace', file: '',
        type: b.file }));
    const names = new Map();

    for (const e of [...modules, ...imported, ...index.cprivates.get(file) ?? []]) {
        if (!listed.includes(e.name) && !names.has(e.name)) {
            names.set(e.name, { ...e, rank: 0 });
        }
    }

    return bare(names);
}

/**
 * The import list the cursor is in, read from the document's text, since the statement being typed is in no index:
 * from the nearest line at or above the cursor that starts an import, which up to the cursor must be an import of a
 * module, an optional `as`, `{` and entries, to the first `}` after the cursor, unless a `{` or a line starting
 * another import comes first; null when the cursor is in no list.
 *
 * @returns `{ path, head, end, statement, listed, star, renaming }`: the path with `::` and no spaces; the statement's
 * first and last line; its text without the list, `import a::b;`; the names of the other entries, each before `as`;
 * whether no other entry is listed; whether the cursor's entry has an `as`.
 */
function listAt(document, position) {
    const lines = document.getText().split('\n');
    let head = position.line;

    while (head >= 0 && !IMPORT_HEAD.test(lines[head])) {
        head--;
    }

    const before = [...lines.slice(Math.max(head, 0), position.line),
        lines[position.line].slice(0, position.character)].join('\n');

    const m = head >= 0 ? before.match(IMPORT_LIST) : null;

    if (!m) {
        return null;
    }

    const rest = [lines[position.line].slice(position.character), ...lines.slice(position.line + 1)];
    const stop = rest.findIndex((text, n) => /[{}]/.test(text) || (n > 0 && IMPORT_HEAD.test(text)));
    const closed = stop >= 0 && /^[^{]*\}/.test(rest[stop]) && !(stop > 0 && IMPORT_HEAD.test(rest[stop]));
    const after = closed ? [...rest.slice(0, stop), rest[stop].slice(0, rest[stop].indexOf('}'))].join('\n') : rest[0];
    const pieces = (m[2] + after).split(',');
    const at = m[2].split(',').length - 1;
    const others = pieces.filter((_, n) => n !== at);

    return { path: m[1].replace(/\s+/g, ''), head, end: position.line + (closed ? stop : 0),
        statement: `${before.slice(0, before.length - m[2].length - 1).replace(/\s+/g, ' ').trim()};`,
        listed: others.map(p => p.match(/^\s*([A-Za-z_]\w*|\*)/)?.[1]).filter(Boolean),
        star: others.every(p => !p.trim()), renaming: !/^\s*\w*$/.test(m[2].split(',').at(-1)) };
}

/**
 * The index of a check of `target`, a build, with the list's statement written without its list, its lines from the
 * statement's head to its end replaced by the statement and empty lines, so that every other line keeps its number;
 * kept per index of the build, the document's file and the statement's path, so that it runs once until a check
 * prints a new index, and not kept while the build has none. A check that printed no index is not kept, as its cause,
 * an error elsewhere in the text or a cove that cannot start, may be gone at the next request.
 *
 * @returns a promise of `{ index }`, the parsed index, or of `{ reason }` when the check printed none (stopReason) or
 * could not start (the error's message).
 */
function withoutList(target, document, list) {
    const index = indexes.get(keyOf(target)) ?? {}; // a fresh key for a build with no index, so its check is not kept
    const checks = listChecks.get(index) ?? listChecks.set(index, new Map()).get(index);
    const key = `${document.uri.fsPath}\0${list.path}`;

    if (!checks.has(key)) {
        const lines = document.getText().split('\n');
        lines.splice(list.head, list.end - list.head + 1, list.statement, ...Array(list.end - list.head).fill(''));
        const file = document.uri.fsPath;
        const forget = reason => (checks.delete(key), { reason }); // a check that printed no index is not kept
        const read = run => (run.stdout ? { index: parseIndex(target.cwd, run.stdout, run.texts) }
            : forget(stopReason(run)));
        const texts = new Map([[file, lines.join('\n')]]);

        checks.set(key, checkWith(target, texts).then(read, error => forget(error.message)));
    }

    return checks.get(key);
}

/**
 * The check without the list (withoutList) of the first build of the document's file, its own first (targetsOf), whose
 * index holds the document; else the reason of the first that printed none, as a build that stopped may load the
 * document; else that no build loads it, as every build's index leaves it out.
 *
 * @returns a promise of `{ index }` or `{ reason }`.
 */
async function listCheck(document, list) {
    const file = document.uri.fsPath;
    const reasons = [];

    for (const target of targetsOf(file)) {
        const checked = await withoutList(target, document, list);

        if (checked.index?.has(file)) {
            return checked;
        }

        reasons.push(checked.reason);
    }

    return { reason: reasons.find(Boolean) ?? `no build loads ${path.basename(file)}, so no check reads its imports` };
}

/**
 * Why a check printed no index: the error cove says stopped it (STOPPED), as `<file>:<line>: <message>` with the file's
 * base name, as index.js's status bar names a file; else, from a cove that says none, its first line of stderr, else
 * its status.
 */
function stopReason(run) {
    const [, file, line, message] = run.stderr.match(STOPPED) ?? [];

    return message ? `${file ? `${path.basename(file)}:${line}: ` : ''}${message}`
        : run.stderr.split('\n')[0] || `cove exited with status ${run.status}`;
}

/**
 * The items inside an import list: what `m::name` reaches for its module (reachedNames), without the names containing
 * `__`, which a list cannot hold, and those the list holds, with `*` while it holds no other entry, each inserted
 * bare; none after `as`. They come from `index` when its `module` lines name the module's file, else from a check of
 * the text without the list of a build that loads the document (listCheck) when that check loads the module; when no
 * index loaded the module, the one item reasonItem makes, with why: the workspace is not trusted, `cove.checkOnSave`
 * is off, an extra check could not start or printed no index (stopReason), no build loads the document, or the check
 * of a build that loads it does not load the module, as for a list in a comment.
 *
 * @param index - the index answering, or undefined.
 * @param position - the cursor, where the reason's item starts.
 * @param list - the list at the cursor, from listAt.
 * @returns a promise of the items.
 */
async function listItems(index, document, position, list) {
    if (list.renaming) {
        return [];
    }

    const fileIn = i => i.importable.find(m => m.name === list.path)?.file;
    const loaded = i => (i?.modules.has(fileIn(i)) ? i : null); // an index whose check loaded the module's file
    const checked = loaded(index) ? { index } : !vscode.workspace.isTrusted ? { reason: UNTRUSTED_LIST }
        : !vscode.workspace.getConfiguration('cove').get('checkOnSave') ? { reason: CHECKS_OFF }
        : await listCheck(document, list);
    const source = loaded(checked.index);

    if (!source) {
        return [reasonItem(list.path, position,
            checked.reason ?? `the check of ${path.basename(document.uri.fsPath)} does not load '${list.path}'`)];
    }

    const reached = [...reachedNames(source, document.uri.fsPath, fileIn(source)).values()];
    const offered = reached.filter(e => !e.name.includes('__') && !list.listed.includes(e.name));
    const star = list.star ? [{ name: '*', kind: 'keyword', file: '', rank: 0 }] : [];
    const names = new Map([...offered, ...star].map(e => [e.name, e]));

    return itemsFrom(source, names, '', document.uri.fsPath)
        .map(i => Object.assign(i, { insertText: i.label, command: undefined }));
}

/**
 * The one item of an import list whose names Cove cannot tell: it says so, with `reason` as its detail, matches
 * whatever was typed, as its range starts at the cursor, and inserts nothing.
 *
 * @param modulePath - the statement's module path, as listAt gives it.
 */
function reasonItem(modulePath, position, reason) {
    const label = `Cove cannot list the names of '${modulePath}'`;
    const range = new vscode.Range(position, position);

    return Object.assign(new vscode.CompletionItem(label, vscode.CompletionItemKind.Issue),
        { detail: reason, range, insertText: new vscode.SnippetString('') });
}

/**
 * Each name of `members`, members or static functions in rank order, as the call of the name reaches them, by name: of
 * the lines at the first rank that has the name, one is the member the call reaches, left out when the call cannot
 * call it (`applies`), as when it reports its impl's bounds (spec 8.7); several mean the call is ambiguous, between two
 * traits' functions (spec 3.4), members of two composed structs at one depth (spec 5.2) or two bounds' functions, and
 * become one item whose detail says so and names them: by the structs' paths, `bd.value`, else by the container of
 * each declaration's record, or of its line, as for a C member, in the index's order.
 *
 * @param index - the index the members come from, whose records give each one's container.
 * @returns a Map from each name to its member or its ambiguous item.
 */
function byName(index, members) {
    const groups = new Map();

    for (const m of members) {
        const group = groups.get(m.name) ?? groups.set(m.name, []).get(m.name);

        if (!group.length || group[0].rank === m.rank) {
            group.push(m);
        }
    }

    // The structs' paths, each once, or in one struct the containers of the declarations.
    const paths = group => [...new Set(group.map(m => m.path))];
    const named = group => (paths(group).length > 1 ? paths(group).map(p => `${p}.${group[0].name}`)
        : group.map(m => m.container || declaredAt(index, m)?.container));
    // No `)` ends the detail, which item would read as a parameter list.
    const one = group => (group.length > 1 ? { name: group[0].name, kind: group[0].kind, rank: group[0].rank, file: '',
        type: `ambiguous: ${named(group).join(', ')}` } : group[0].applies && group[0]);

    return new Map([...groups].map(([name, group]) => [name, one(group)]).filter(([, m]) => m));
}

/**
 * The members after the `.`, `->` or `?.` before the word at the cursor: those of the type its `dot` line in the index
 * gives, in rank order; a method only when its impl is in the file's scope (spec 3.5) and its call reaches it there
 * (the `shadowed` lines), and a member starting with `_`, private by convention, only in the file that declares it;
 * each name as byName gives it. With no `dot` line there, as when the line does not parse or the operand's type is
 * not known, none: the diagnostic there says why. Or, after `.` at an argument's start, the parameters a named
 * argument may name there, in their order (spec 7.16).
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
    const named = (op && found.index.named.get(placeKey({ file, ...at }))) ?? [];

    if (named.length) {
        return new Map(named.map((a, rank) => [a.name, { ...a, kind: 'parameter', rank, local: true }]));
    }

    const scope = found.index.scopes.get(file) ?? [];
    const offered = m => (!m.scoped || scope.includes(m.file)) && !(m.name.startsWith('_') && m.file !== file) &&
        !found.index.shadowed.has(`${dot.type}\n${file}\n${m.path}\n${placeKey(m)}`);
    const result = byName(found.index, (dot ? found.index.members.get(dot.type) ?? [] : []).filter(offered));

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
 * The `T::` that `before` ends with, the word typed after it apart, as a match: from `T` on, `T`, and the type
 * arguments written after it, the balanced `<…>` before `::` (spec 8.6), or undefined; null if it ends with none.
 */
function qualifierBefore(before) {
    const colons = before.search(/::\w*$/);
    let open = colons;

    // Back from a `>` before `::` to the `<` that opens it, past any nested lists.
    for (let depth = 0; open > 0 && (open === colons ? before[open - 1] === '>' : depth > 0); open--) {
        depth += { '>': 1, '<': -1 }[before[open - 1]] ?? 0;
    }

    const name = colons > 0 ? before.slice(0, open).match(/\b[A-Za-z_]\w*$/) : null;

    return name && [before.slice(name.index), name[0], before.slice(open, colons) || undefined];
}

/**
 * The static functions after `T::`, where `T`, starting at `character` of the saved line `line`, binds no module and
 * names a type: those the index gives for the place where `T` is written, only the static functions the place's
 * module can call (spec 3.5), what `T::f` reaches there, each name as byName gives it.
 */
function staticNames(found, file, character, line) {
    const record = found.entry.records.find(r => r.line === line && r.start === character && TYPE_KINDS.has(r.kind));
    const at = record && placeKey({ file, line: record.line, character: record.start });
    const statics = at ? found.index.statics.get(at) ?? [] : [];

    return byName(found.index, statics.map(m => ({ ...m, rank: 0 })));
}

/**
 * What `m::name` reaches for a module the document binds as `name` (spec 2.5), by name, as reachedNames gives it.
 *
 * @param file - the document's file.
 */
function moduleNames(found, file, name) {
    const binding = (found.index.bindings.get(file) ?? []).find(b => b.name === name);

    return binding ? reachedNames(found.index, file, binding.file) : new Map();
}

/**
 * What `m::name` reaches for the module of `moduleFile` from `file` (spec 2.5), by name: the module's export lines,
 * then what it inherits from each module it passes on whole, the first of a name winning, with the names it cannot
 * reach (`none`) taken out; statics only in a test file (reachedFrom), and Cove names starting with `_` only in the
 * file that declares them, while C names, a listed `__foo` among them, stay as the compiler resolves them. Each is
 * ranked by how far its module is through the `passes` lines, the module's own first, a module reached otherwise after
 * them, C names last.
 *
 * @param file - the document's file.
 */
function reachedNames(index, file, moduleFile) {
    const reached = [...reachedFrom(index, file, moduleFile).values()];
    const shown = e => !isPrivate(index, e, file);
    const depth = new Map([[moduleFile, 0]]);
    depth.forEach((d, m) => (index.passes.get(m) ?? []).forEach(p => depth.has(p) || depth.set(p, d + 1)));
    const rank = e => (isC(index, e) ? depth.size + 1 : depth.get(e.file) ?? depth.size);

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
 * declarations, the names its imports bind, the C names it sees (spec 2.2), from its own export, cname and cprivate
 * lines and those of the modules it imports; its module names; the keywords. Cove names starting with `_` count only in
 * their own file. Each is ranked by its context, the innermost block 0, each block outwards one more, then the file's
 * own names, the imported ones, the C names, the module names and the keywords.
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
            file: '', word: true }));

    const done = new Map();
    const bound = index.bindings.get(file) ?? [];
    const cNames = module => [...exportsOf(index, module, done).values(), ...index.cnames.get(module) ?? []]
        .filter(e => isC(index, e));
    ownNames(index, file, done).filter(e => !isC(index, e)).forEach(add(depth));
    cNames(file).forEach(add(depth + 2));
    (index.cprivates.get(file) ?? []).forEach(add(depth + 2));
    (index.imports.get(file) ?? []).forEach(add(depth + 1));
    bound.forEach(b => cNames(b.file).forEach(add(depth + 2)));
    bound.forEach(b => add(depth + 3)({ name: b.name, kind: 'namespace', file: '', type: b.file }));
    // `return` takes a value unless its function returns `void`, as its `top` record, at its block's start, says.
    const starts = r => r.role === 'top' && r.line === definition.line && r.start === definition.start;
    const enclosing = definition && entry.records.find(starts);
    const returnsVoid = /^void \(/.test(enclosing?.detail ?? '');
    const spaced = name => SPACED_KEYWORDS.has(name) || (name === 'return' && !returnsVoid);
    index.keywords.filter(k => k !== 'self' && k !== 'Self')
        .forEach(name => add(depth + 4)({ name, kind: 'keyword', file: '', spaced: spaced(name), word: true }));

    return result;
}

/** Whether place `a`, `{ line, character }`, comes before place `b`. */
function before(a, b) {
    return a.line < b.line || (a.line === b.line && a.character < b.character);
}

/**
 * A completion item: a field and a local show their type, an import path's module its file, anything else its
 * declaration's lines, `span`, read through `linesOf`. It sorts by its rank, then functions before other names, then
 * by name, as VS Code orders equally good matches by `sortText`. Choosing it inserts a module name or an import path's
 * folder with `::` and opens completion again, a function or method with its brackets, the cursor inside when it
 * takes arguments, a type with `space`, a generic one or a generic function with `<>` and a stop per type parameter
 * first, a keyword always followed by more with `space` (`member.spaced`), and anything else as named; `space` is a
 * space where nothing follows on the line, else empty. An item with `text`, which gives its declaration's doc
 * comment, its module's or a keyword's text, gets that as its documentation when VS Code resolves it (`resolve`).
 */
function item(member, linesOf, span, doc, space, text) {
    const result = new vscode.CompletionItem(member.name, vscode.CompletionItemKind[ITEM_KINDS[member.kind]]);
    result.sortText = `${String(member.rank).padStart(3, '0')}${FUNCTION_KINDS.has(member.kind) ? 0 : 1}${member.name}`;
    const typed = member.kind === 'property' || member.kind === 'composed' || member.local;
    const line = member.file && !typed ? declarationOf(linesOf(member.file), span.first, span.signature, doc) : '';
    result.detail = line ? line.replace(/\s*\{.*$/, '') : member.type;

    if (text) {
        docs.set(result, text);
    }

    if (member.kind === 'namespace' || member.kind === 'folder') {
        result.insertText = `${member.name}::`;
        result.command = { command: 'editor.action.triggerSuggest', title: 'Complete' };

        return result;
    }

    // A generic's type parameters, from its declaration's line, each a stop named after it, bounds left out; none
    // without a declaration's line, as for `*` in an import list, which is no name a pattern can hold. A bound's and a
    // default's own type arguments, as in `<T: ops::Key<int, U>, V>`, hold no parameter.
    const escape = text => text.replace(/[$}\\]/g, '\\$&');
    let list = (line && line.match(new RegExp(`\\b${member.name}\\s*<(.*)`))?.[1]) ?? '';

    for (let outer = ''; outer !== list;) {
        [outer, list] = [list, list.replace(/<[^<>]*>/g, '')];
    }

    const params = list.includes('>') ? list.split('>')[0].split(',') : [];
    const stops = params.map((p, i) => `\${${i + 1}:${escape(p.split(/[:=]/)[0].trim())}}`).join(', ');
    const generic = params.length > 0;
    const name = escape(member.name);

    if (FUNCTION_KINDS.has(member.kind)) {
        const list = member.type?.match(/\((.*)\)$/)?.[1] ?? line.match(/\(([^)]*)\)/)?.[1] ?? '';
        const args = list.split(',').filter(p => p.trim() && p.trim() !== 'void').length >
            (member.kind === 'method' ? 1 : 0);
        const inside = args ? `$${params.length + 1}` : '';
        result.insertText = generic ? new vscode.SnippetString(`${name}<${stops}>(${inside})`) :
            args ? new vscode.SnippetString(`${name}($0)`) : `${member.name}()`;
        // VS Code opens parameter hints at a typed `(`, not at an inserted one.
        result.command = args && !generic
            ? { command: 'editor.action.triggerParameterHints', title: 'Parameter hints' } : undefined;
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

module.exports = { registerCompletion, membersAt, moduleNames, scopeNames, listAt, scopeWord, spaceAt,
    itemsFrom, resolve, before };
