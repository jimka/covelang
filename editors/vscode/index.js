// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Go to definition, hover with the declaration's doc comment, references, the outline and semantic colours, from the
// index that `cove check --index` prints (docs/build.md, The editor index). check.js runs the checks, and each index a
// check prints replaces its target's, which the providers read until the next.
'use strict';

const path = require('path');
const vscode = require('vscode');
const { checkTarget, keyOf, readLines } = require('./check');

/** The index's kinds, which are VS Code's semantic token types, in the order of the legend. */
const KINDS = ['namespace', 'struct', 'enum', 'type', 'typeParameter', 'interface', 'function', 'method', 'variable',
    'parameter', 'property', 'enumMember', 'macro', 'label'];

/** The outline's symbol kind for each kind a `top` record has. */
const OUTLINE = { struct: 'Struct', enum: 'Enum', type: 'Class', interface: 'Interface', function: 'Function',
    method: 'Method', variable: 'Variable', enumMember: 'EnumMember' };

/**
 * The fields of an index line: role, file, line, column, length, kind, target file, line and column, detail; the `top`
 * line of an impl's function has one more, its impl.
 */
const FIELDS = 10;

/**
 * The fields of a member line (`member`, the type, the member's name, kind, file, line and column, and its type) and of
 * an export line (`export`, the module's file, the name, kind, file, line and column, and 1 if static).
 */
const MEMBER_FIELDS = 8;

/** The fields of a scope or passes line: the line's kind and two modules' files. */
const SCOPE_FIELDS = 3;

/** The fields of a test or keyword line: `test` and a test file's path, or `keyword` and a keyword. */
const TEST_FIELDS = 2;

/** The fields of a block line: `block`, the file, the line and column of its start and of its end, and its kind. */
const BLOCK_FIELDS = 7;

/** The fields of a binding line: `binding`, the file, a module name it binds and that module's file. */
const BINDING_FIELDS = 4;

/** The fields of a skip line: `skip`, the file, and the first and last line of a run the build skips. */
const SKIP_FIELDS = 4;

/** The fields of an unused line: `unused`, the file, the import's line and column, and the unused entry or ''. */
const UNUSED_FIELDS = 5;

/** The fields of an implements line: `implements`, an impl function's file, line and column, then its trait's. */
const IMPLEMENTS_FIELDS = 7;

/** The fields of an impl line: `impl`, its head's file, line and column, then its trait's, empty, 0 and 0 if none. */
const IMPL_FIELDS = 7;

/** The fields of a tag line: `tag`, a type as a member line spells it, and its declaration's file, line and column. */
const TAG_FIELDS = 5;

/**
 * The lines a hover shows of a declaration whose brackets stay open past its name's line: enough for a parameter list
 * wrapped over several lines, while a bracket that never closes, as in a string, shows no more than a short block.
 */
const MAX_DECLARATION_LINES = 8;

/** The index of each check target, by `keyOf`: each Cove file's lines as read and its records. */
const indexes = new Map();

/** The keys of the indexes a save made stale: they still answer, but their target is checked again. */
const stale = new Set();

/**
 * Fired when a check ends, so that VS Code asks for the semantic colours again and check.js checks the open files whose
 * target has no index yet, which that check may have kept waiting.
 */
let changed = null;

/**
 * Register the five providers.
 *
 * @param context - the extension's context.
 * @returns what check.js calls: `has(target)`, whether a target has an index that is not stale, `outdate(file)`, which
 * makes every index holding the file stale, `update(target, text, texts)`, which replaces the target's index with
 * what a check of the unsaved `texts` printed, unless the target has an index and the check printed none or one with a
 * `partial` line (a body that did not parse, as while a statement is typed), whose records that index keeps through
 * lineMapping, and makes it current, then marks it `paused`, `onDidChange`, the event `update` fires, and
 * `indexOf(target)`, the target's index, or undefined.
 */
function registerIndex(context) {
    const selector = { language: 'cove', scheme: 'file' };
    const legend = new vscode.SemanticTokensLegend(KINDS, ['declaration']);
    changed = new vscode.EventEmitter();
    const tokens = {
        onDidChangeSemanticTokens: changed.event,
        provideDocumentSemanticTokens: document => semanticTokens(document, legend),
    };

    context.subscriptions.push(changed,
        vscode.languages.registerDefinitionProvider(selector, { provideDefinition: definition }),
        vscode.languages.registerHoverProvider(selector, { provideHover: hover }),
        vscode.languages.registerReferenceProvider(selector, { provideReferences: references }),
        vscode.languages.registerDocumentSymbolProvider(selector, { provideDocumentSymbols: outline }),
        vscode.languages.registerDocumentSemanticTokensProvider(selector, tokens, legend));

    return {
        has: target => indexes.has(keyOf(target)) && !stale.has(keyOf(target)),
        outdate(file) {
            for (const [key, index] of indexes) {
                if (index.has(file)) {
                    stale.add(key);
                }
            }
        },
        onDidChange: changed.event,
        indexOf: target => indexes.get(keyOf(target)),
        update(target, text, texts = new Map()) {
            const parsed = parseIndex(target.cwd, text, texts);

            if (!indexes.has(keyOf(target)) || (text && parsed.partial.size === 0)) {
                indexes.set(keyOf(target), parsed);
            } else {
                indexes.get(keyOf(target)).paused ||= true;
            }

            stale.delete(keyOf(target));
            changed.fire();
        },
    };
}

/**
 * The index entry of a document's file, from its own target's index, else from any index that holds it, as a std
 * module's file is held by the index of a project that imports it.
 *
 * @returns `{ index, entry, mapping }`, `mapping` relating the lines the index was read from to the document's; or
 * null.
 */
function entryOf(document) {
    const file = document.uri.fsPath;
    const own = indexes.get(keyOf(checkTarget(file)));
    const index = own?.has(file) ? own : [...indexes.values()].find(each => each.has(file));
    const entry = index?.get(file);

    return entry ? { index, entry, mapping: lineMapping(entry.lines, document.getText().split('\n')) } : null;
}

/** The record at a position of a document, with its entry; or null. */
function recordAt(document, position) {
    const found = entryOf(document);
    const line = found ? found.mapping.toSaved(position.line) : -1;
    const record = found?.entry.records.find(r => r.line === line && r.start <= position.character &&
        position.character <= r.end);

    return record ? { ...found, record } : null;
}

/**
 * A place of an index as a Location in the file as it is now (currentLines): a line outside those edited since the
 * index read the file, in an unsaved document or by a later save, follows the edits.
 */
function locationOf(index, file, line, start, end = start) {
    const entry = index.get(file);
    const moved = entry ? lineMapping(entry.lines, currentLines(file)).toCurrent(line) : line;
    const now = moved < 0 ? line : moved;

    return new vscode.Location(vscode.Uri.file(file), new vscode.Range(now, start, now, end));
}

/** The target of the record at the position. */
function definition(document, position) {
    const found = recordAt(document, position);
    const target = found?.record.target;

    return target ? locationOf(found.index, target.file, target.line, target.character) : null;
}

/** The records whose target is in the group of the target of the record at the position (recordsOf). */
function references(document, position, context) {
    const found = recordAt(document, position);
    const shown = r => context.includeDeclaration || r.role === 'use';

    return found?.record.target ? recordsOf(found.index, found.record.target, currentPlaces())
        .filter(m => shown(m.record)).map(m => m.location) : [];
}

/**
 * Every record of every index whose target is in the group of `target`, a target of `index`, each place once: both
 * builds of a project, and a library's uses in each project that imports it. Places compare and show as they are in
 * the files now (currentPlaces), since a stale index read a file before its last save. A target on a line edited since
 * its index read the file compares as that index has it, within that index alone, with no group.
 *
 * @param now - currentPlaces' function.
 * @param options - `narrow`, whether to keep only the target and its trait's function, leaving out the trait's other
 * impls, and `only`, a file whose records alone are wanted.
 * @returns `{ index, file, record, location }` for each record, `location` where it is now.
 */
function recordsOf(index, target, now, { narrow = false, only = null } = {}) {
    const place = now(index, target);
    const key = placeKey(place ?? target);
    const group = place ? [...related(key, now)] : [key];
    const keys = new Set(narrow && group[0] !== key ? [key, group[0]] : group);
    const places = new Map(); // place key -> its record, so that a file two indexes hold gives each record once

    for (const each of place ? indexes.values() : [index]) {
        for (const [file, entry] of only ? [[only, each.get(only)]].filter(([, held]) => held) : each) {
            for (const record of entry.records) {
                const to = record.target && (place ? now(each, record.target) : record.target);
                const matched = to && keys.has(placeKey(to));
                const at = matched ? now(each, { file, line: record.line, character: record.start }) : null;

                if (at) {
                    places.set(placeKey(at), { index: each, file, record, location: new vscode.Location(
                        vscode.Uri.file(file), new vscode.Range(at.line, record.start, at.line, record.end)) });
                }
            }
        }
    }

    return [...places.values()];
}

/** A place as a key, from a target or anything with its `file`, `line` and `character`. */
function placeKey(place) {
    return `${place.file}\n${place.line}\n${place.character}`;
}

/**
 * A function giving a place an index holds as it is in the file now: its line follows the edits made since that index
 * read the file, as lineMapping relates them, so that indexes read before and after a save compare; null for a line
 * edited since. Each file an index read is mapped once.
 *
 * @returns `(index, place) => place now`, or null.
 */
function currentPlaces() {
    const mappings = new Map(); // an index's lines of a file -> their mapping to the file now

    return (index, place) => {
        const lines = index.get(place.file)?.lines;

        if (lines && !mappings.has(lines)) {
            mappings.set(lines, lineMapping(lines, currentLines(place.file)));
        }

        const line = lines ? mappings.get(lines).toCurrent(place.line) : place.line;

        return line < 0 ? null : { ...place, line };
    };
}

/** A file's lines as they are now: an open document's text, else the file as saved. */
function currentLines(file) {
    const document = vscode.workspace.textDocuments.find(d => d.uri.fsPath === file);

    return document ? document.getText().split('\n') : readLines(file);
}

/**
 * The keys of a target's group: a trait's function and every impl function that defines it, by the implements lines
 * of every index, from either end, a link with an end on a line edited since its index was read left out; else the
 * target alone.
 *
 * @param key - the target's key, of its place now.
 * @param now - currentPlaces' function, which the links' places go through too.
 */
function related(key, now) {
    const links = [...indexes.values()].flatMap(index => index.implements.map(pair => pair.map(p => now(index, p))))
        .filter(([impl, trait]) => impl && trait).map(pair => pair.map(placeKey));
    const trait = links.find(([impl]) => impl === key)?.[1] ?? key;

    return new Set([trait, ...links.filter(([, to]) => to === trait).map(([impl]) => impl)]);
}

/** The declaration's line, as its signature, for a use of a value its type, and the declaration's doc comment. */
function hover(document, position) {
    const found = recordAt(document, position);

    if (!found) {
        return null;
    }

    const { record, mapping } = found;
    const target = record.target;
    const text = new vscode.MarkdownString();
    let doc = '';

    if (target && record.kind !== 'namespace') {
        const lines = found.index.get(target.file)?.lines ?? readLines(target.file);
        text.appendCodeblock(declarationOf(lines, target.line), target.file.endsWith('.cove') ? 'cove' : 'c');
        doc = commentOf(lines, target.line);
    }

    if (record.detail && record.role === 'use' && record.kind !== 'function' && record.kind !== 'method') {
        text.appendMarkdown(`\n\nType: \`${record.detail}\``);
    }

    if (doc) {
        text.appendMarkdown(`\n\n${doc}`);
    }

    const line = mapping.toCurrent(record.line);

    return new vscode.Hover(text, new vscode.Range(line, record.start, line, record.end));
}

/** The document's `top` records, its module-level declarations and impl functions, each with its impl as the detail. */
function outline(document) {
    const found = entryOf(document);
    const shown = r => r.role === 'top' && OUTLINE[r.kind] && found.mapping.toCurrent(r.line) >= 0;

    return (found ? found.entry.records.filter(shown) : []).map(r => {
        const line = found.mapping.toCurrent(r.line);
        const range = new vscode.Range(line, r.start, line, r.end);
        const name = found.entry.lines[r.line].slice(r.start, r.end);

        return new vscode.DocumentSymbol(name, r.container, vscode.SymbolKind[OUTLINE[r.kind]], range, range);
    });
}

/** A token per record on a line not edited since the index was made, with `declaration` for a declaration. */
function semanticTokens(document, legend) {
    const found = entryOf(document);
    const builder = new vscode.SemanticTokensBuilder(legend);

    for (const r of found ? found.entry.records : []) {
        const line = found.mapping.toCurrent(r.line);

        if (line >= 0 && KINDS.includes(r.kind)) {
            builder.push(line, r.start, r.end - r.start, KINDS.indexOf(r.kind), r.role === 'use' ? 0 : 1);
        }
    }

    return builder.build();
}

/**
 * Read an index: the records of each Cove file, with places in VS Code's UTF-16 units from 0, converted from cove's
 * byte columns from 1 through each file's lines as the check read them; a record's `container` is the impl of an impl's
 * function, from its `top` line's eleventh field, else ''.
 *
 * @param cwd - the directory relative paths start from.
 * @param text - the index cove printed.
 * @param texts - the unsaved text the check read of each file it was given, which the others have as saved now.
 * @returns a Map from each Cove file to `{ lines, records }`, with properties for completion: `members`, a Map from
 * each type to its members, `{ name, kind, file, line, type }`; `scopes`, from each module's file to the files of the
 * modules whose impls it can call; `exports`, from a module's file to its export lines, `{ name, kind, file, line,
 * isStatic }`; `passes`, from a module's file to the files of the modules whose exports it inherits; `tests`, the Set
 * of test files; `imports`, from a file to the names its imports bind, read as export lines are; `bindings`, from a
 * file to its module names, `{ name, file }`; `blocks`, from a file to its blocks, sorted by their start, `{ line,
 * start, endLine, end, kind }` in UTF-16 units from 0; `keywords`, the keywords; `implements`, pairs of an impl
 * function's place and its trait function's, each `{ file, line, character }` as a record's target; `impls`, each
 * impl's head as such a place, with its trait's place or null as `trait`; `tags`, from a type's spelling to its
 * declaration's place; `partial`, the Set of files with a function body that did not parse; `unused`, from a file to
 * the places of its unused imports, `{ line, character, name }`, name '' for a whole import and '*' for its `{ * }`;
 * `paused`, the error count of a check that judged no import, else 0; `skips`, from a file to the runs of lines the
 * build skips, `{ first, last }` from 0.
 */
function parseIndex(cwd, text, texts = new Map()) {
    const read = new Map(); // file -> its lines as the check read them
    const paths = new Map();
    const fileOf = name => paths.get(name) ?? paths.set(name, path.resolve(cwd, name)).get(name);
    const linesOf = file => read.get(file) ?? read.set(file, texts.get(file)?.split('\n') ?? readLines(file)).get(file);
    const columnOf = (file, line, bytes) => Buffer.from(linesOf(file)[line] ?? '').subarray(0, bytes).toString()
        .length;
    const placeOf = (name, line, column) => ({ file: fileOf(name), line: line - 1,
        character: columnOf(fileOf(name), line - 1, column - 1) });
    const files = new Map();
    const [members, scopes, exports, passes, tests] = [new Map(), new Map(), new Map(), new Map(), new Set()];
    const [imports, bindings, blocks, keywords, links, partial] = [new Map(), new Map(), new Map(), [], [], new Set()];
    const [impls, tags, unused, skips] = [[], new Map(), new Map(), new Map()];
    let paused = 0;
    const add = (map, key, value) => (map.get(key) ?? map.set(key, []).get(key)).push(value);

    for (const f of text.split('\n').map(row => row.split('\t'))) {
        const declared = () => ({ name: f[2], kind: f[3], file: f[4] && fileOf(f[4]), line: f[5] - 1 });

        if (f.length === MEMBER_FIELDS && f[0] === 'member') {
            add(members, f[1], { ...declared(), type: f[7] });
        } else if (f.length === MEMBER_FIELDS && (f[0] === 'export' || f[0] === 'import')) {
            add(f[0] === 'export' ? exports : imports, fileOf(f[1]), { ...declared(), isStatic: f[7] === '1' });
        } else if (f.length === SCOPE_FIELDS && (f[0] === 'scope' || f[0] === 'passes')) {
            add(f[0] === 'scope' ? scopes : passes, fileOf(f[1]), fileOf(f[2]));
        } else if (f.length === TEST_FIELDS && f[0] === 'test') {
            tests.add(fileOf(f[1]));
        } else if (f.length === TEST_FIELDS && f[0] === 'keyword') {
            keywords.push(f[1]);
        } else if (f.length === TEST_FIELDS && f[0] === 'partial') {
            partial.add(fileOf(f[1]));
        } else if (f.length === TEST_FIELDS && f[0] === 'unused') {
            paused = Number(f[1]);
        } else if (f.length === UNUSED_FIELDS && f[0] === 'unused') {
            const { file, line, character } = placeOf(f[1], f[2], f[3]);
            add(unused, file, { line, character, name: f[4] });
        } else if (f.length === SKIP_FIELDS && f[0] === 'skip') {
            add(skips, fileOf(f[1]), { first: f[2] - 1, last: f[3] - 1 });
        } else if (f.length === BINDING_FIELDS && f[0] === 'binding') {
            add(bindings, fileOf(f[1]), { name: f[2], file: fileOf(f[3]) });
        } else if (f.length === BLOCK_FIELDS && f[0] === 'block') {
            const [file, line, endLine] = [fileOf(f[1]), f[2] - 1, f[4] - 1];
            add(blocks, file, { line, start: columnOf(file, line, f[3] - 1), endLine,
                end: columnOf(file, endLine, f[5] - 1), kind: f[6] });
        } else if (f.length === IMPLEMENTS_FIELDS && f[0] === 'implements') {
            links.push([placeOf(f[1], f[2], f[3]), placeOf(f[4], f[5], f[6])]);
        } else if (f.length === IMPL_FIELDS && f[0] === 'impl') {
            impls.push({ ...placeOf(f[1], f[2], f[3]), trait: f[4] ? placeOf(f[4], f[5], f[6]) : null });
        } else if (f.length === TAG_FIELDS && f[0] === 'tag') {
            tags.set(f[1], placeOf(f[2], f[3], f[4]));
        }

        if (f.length !== FIELDS && f.length !== FIELDS + 1) {
            continue;
        }

        const file = fileOf(f[1]);
        const [line, column, length] = [f[2] - 1, f[3] - 1, Number(f[4])];
        const target = f[6] && placeOf(f[6], f[7], f[8]);

        if (!files.has(file)) {
            files.set(file, { lines: linesOf(file), records: [] });
        }

        files.get(file).records.push({ role: f[0], line, start: columnOf(file, line, column),
            end: columnOf(file, line, column + length), kind: f[5], target: target || null, detail: f[9],
            container: f[10] ?? '' });
    }

    blocks.forEach(list => list.sort((a, b) => a.line - b.line || a.start - b.start));
    Object.assign(files, { members, scopes, exports, passes, tests, imports, bindings, blocks, keywords,
        implements: links, impls, tags, partial, unused, paused, skips });

    return files;
}

/**
 * Relate the text a check read to a document's lines now: the lines before the first changed line and after the last
 * one keep their records, and the lines between have none until the next index.
 *
 * @returns `toCurrent` and `toSaved`, which give -1 for a line between.
 */
function lineMapping(saved, current) {
    let head = 0;
    let tail = 0;

    while (head < saved.length && head < current.length && saved[head] === current[head]) {
        head++;
    }

    while (tail < saved.length - head && tail < current.length - head &&
        saved[saved.length - 1 - tail] === current[current.length - 1 - tail]) {
        tail++;
    }

    const shift = current.length - saved.length;

    return {
        toCurrent: line => (line < head ? line : line >= saved.length - tail ? line + shift : -1),
        toSaved: line => (line < head ? line : line >= current.length - tail ? line - shift : -1),
    };
}

/**
 * A declaration as hover shows it: its name's line, and the lines after it while a `(` or `[` opened since is open, up
 * to MAX_DECLARATION_LINES; each without the first line's indentation and a comment that ends it, and the last without
 * a `{` at its end.
 */
function declarationOf(lines, line) {
    const indent = /^\s*/.exec(lines[line] ?? '')[0].length;
    const shown = [];
    let open = 0;

    for (let n = line; n < lines.length && shown.length < MAX_DECLARATION_LINES && (n === line || open > 0); n++) {
        const code = splitComment(lines[n])[0];
        open += (code.match(/[([]/g) ?? []).length - (code.match(/[)\]]/g) ?? []).length;
        shown.push(code.slice(Math.min(indent, /^\s*/.exec(code)[0].length)).trimEnd());
    }

    return shown.join('\n').replace(/\s*\{$/, '');
}

/**
 * The code at the start of a line, up to a comment that may end it: string and character literals, and block comments
 * with code after them, are skipped, so the `//` in `"http://x"` starts no comment, nor does a comment between a
 * function's parameters.
 */
const CODE = /^(?:[^"'/]|"(?:[^"\\]|\\.)*"|'(?:[^'\\]|\\.)*'|\/\*(?:(?!\*\/).)*\*\/(?!\s*$)|\/(?![/*]))*/;

/** A line's code and the text of the comment that ends it: `int n;  // count` gives `int n;` and `count`. */
function splitComment(text) {
    const code = text.match(CODE)[0];
    const comment = text.slice(code.length).match(/^\/\/(.*)$|^\/\*+((?:(?!\*\/).)*)\*\/\s*$/);

    return comment ? [code, (comment[1] ?? comment[2]).trim()] : [text, ''];
}

/**
 * The doc comment of the declaration on line `line` (from 0), as Markdown: the comment that ends that line, else the
 * block comment or run of `//` lines that ends on the line above it, each line without its markers and indentation;
 * a block comment must close only at its end, so a line holding two blocks gives none.
 *
 * @returns the comment's text, '' when there is none.
 */
function commentOf(lines, line) {
    const trailing = splitComment(lines[line] ?? '')[1];
    const above = (lines[line - 1] ?? '').trim();
    const marker = above.startsWith('//') ? '//' : above.endsWith('*/') ? '/*' : '';
    const continues = n => (marker === '//' ? lines[n - 1].trim().startsWith('//') : !lines[n].includes('/*'));
    let first = line - 1;

    while (!trailing && marker && first > 0 && continues(first)) {
        first--;
    }

    if (trailing || !marker || !lines[first].trim().startsWith(marker)) {
        return trailing;
    }

    const doc = lines.slice(first, line).map(text => text.trim()
        .replace(/^(?:\/\*+\/?|\/\/+|\*(?!\/))\s?|\s*\*+\/$/g, '').trim()).join('\n').trim();

    // A `*/` left inside is a block that closed before the line's end, as in `/** a */ /** b */`: not one comment.
    return marker === '/*' && doc.includes('*/') ? '' : doc;
}

module.exports = { registerIndex, parseIndex, lineMapping, declarationOf, commentOf, entryOf, related, currentPlaces,
    placeKey, indexes, OUTLINE, recordAt, locationOf, recordsOf, currentLines };
