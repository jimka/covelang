// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Go to definition, hover with the declaration's doc comment, references, the outline and semantic colours, from the
// index that `cove check --index` prints (docs/build.md, The editor index). check.js runs the checks, and each index a
// check prints replaces its target's, which the providers read until the next.
'use strict';

const path = require('path');
const vscode = require('vscode');
const { checkTarget, readLines } = require('./check');

/** The index's kinds, which are VS Code's semantic token types, in the order of the legend. */
const KINDS = ['namespace', 'struct', 'enum', 'type', 'typeParameter', 'interface', 'function', 'method', 'variable',
    'parameter', 'property', 'enumMember', 'macro'];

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

/** The index of each check target, by `keyOf`: each Cove file's lines as read and its records. */
const indexes = new Map();

/**
 * Fired when a check ends, so that VS Code asks for the semantic colours again and check.js checks the open files whose
 * target has no index yet, which that check may have kept waiting.
 */
let changed = null;

/**
 * Register the five providers.
 *
 * @param context - the extension's context.
 * @returns what check.js calls: `has(target)`, whether a check of a target has ended, `update(target, text)`, which
 * replaces the target's index with what a check printed, unless it printed nothing and the target has an index, and
 * `onDidChange`, the event `update` fires.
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
        has: target => indexes.has(keyOf(target)),
        onDidChange: changed.event,
        update(target, text) {
            if (text || !indexes.has(keyOf(target))) {
                indexes.set(keyOf(target), parseIndex(target.cwd, text));
            }

            changed.fire();
        },
    };
}

/** One index per check: a project's program and its test build each have one. */
function keyOf(target) {
    return `${target.cwd}\n${target.args.join(' ')}`;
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
 * A place of an index as a Location in the file as it is now: in a document with unsaved edits, a line outside the
 * edited lines follows the edits.
 */
function locationOf(index, file, line, start, end = start) {
    const document = vscode.workspace.textDocuments.find(d => d.uri.fsPath === file);
    const entry = index.get(file);
    const moved = document && entry ? lineMapping(entry.lines, document.getText().split('\n')).toCurrent(line) : line;
    const now = moved < 0 ? line : moved;

    return new vscode.Location(vscode.Uri.file(file), new vscode.Range(now, start, now, end));
}

/** The target of the record at the position. */
function definition(document, position) {
    const found = recordAt(document, position);
    const target = found?.record.target;

    return target ? locationOf(found.index, target.file, target.line, target.character) : null;
}

/** Every record of the same index whose target is the target of the record at the position. */
function references(document, position, context) {
    const found = recordAt(document, position);
    const target = found?.record.target;
    const same = r => r.target?.file === target.file && r.target.line === target.line &&
        r.target.character === target.character && (context.includeDeclaration || r.role === 'use');

    return [...(target ? found.index : [])].flatMap(([file, entry]) => entry.records.filter(same)
        .map(r => locationOf(found.index, file, r.line, r.start, r.end)));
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
 * byte columns from 1 through each file's lines as read now; a record's `container` is the impl of an impl's function,
 * from its `top` line's eleventh field, else ''.
 *
 * @param cwd - the directory relative paths start from.
 * @param text - the index cove printed.
 * @returns a Map from each Cove file to `{ lines, records }`, with properties for completion: `members`, a Map from
 * each type to its members, `{ name, kind, file, line, type }`; `scopes`, from each module's file to the files of the
 * modules whose impls it can call; `exports`, from a module's file to its export lines, `{ name, kind, file, line,
 * isStatic }`; `passes`, from a module's file to the files of the modules whose exports it inherits; `tests`, the Set
 * of test files; `imports`, from a file to the names its imports bind, read as export lines are; `bindings`, from a
 * file to its module names, `{ name, file }`; `blocks`, from a file to its blocks, sorted by their start, `{ line,
 * start, endLine, end, kind }` in UTF-16 units from 0; `keywords`, the keywords.
 */
function parseIndex(cwd, text) {
    const texts = new Map();
    const paths = new Map();
    const fileOf = name => paths.get(name) ?? paths.set(name, path.resolve(cwd, name)).get(name);
    const linesOf = file => texts.get(file) ?? texts.set(file, readLines(file)).get(file);
    const columnOf = (file, line, bytes) => Buffer.from(linesOf(file)[line] ?? '').subarray(0, bytes).toString()
        .length;
    const files = new Map();
    const [members, scopes, exports, passes, tests] = [new Map(), new Map(), new Map(), new Map(), new Set()];
    const [imports, bindings, blocks, keywords] = [new Map(), new Map(), new Map(), []];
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
        } else if (f.length === BINDING_FIELDS && f[0] === 'binding') {
            add(bindings, fileOf(f[1]), { name: f[2], file: fileOf(f[3]) });
        } else if (f.length === BLOCK_FIELDS && f[0] === 'block') {
            const [file, line, endLine] = [fileOf(f[1]), f[2] - 1, f[4] - 1];
            add(blocks, file, { line, start: columnOf(file, line, f[3] - 1), endLine,
                end: columnOf(file, endLine, f[5] - 1), kind: f[6] });
        }

        if (f.length !== FIELDS && f.length !== FIELDS + 1) {
            continue;
        }

        const file = fileOf(f[1]);
        const [line, column, length, targetLine] = [f[2] - 1, f[3] - 1, Number(f[4]), f[7] - 1];
        const target = f[6] && { file: fileOf(f[6]), line: targetLine };

        if (target) {
            target.character = columnOf(target.file, targetLine, f[8] - 1);
        }

        if (!files.has(file)) {
            files.set(file, { lines: linesOf(file), records: [] });
        }

        files.get(file).records.push({ role: f[0], line, start: columnOf(file, line, column),
            end: columnOf(file, line, column + length), kind: f[5], target: target || null, detail: f[9],
            container: f[10] ?? '' });
    }

    blocks.forEach(list => list.sort((a, b) => a.line - b.line || a.start - b.start));
    Object.assign(files, { members, scopes, exports, passes, tests, imports, bindings, blocks, keywords });

    return files;
}

/**
 * Relate the lines an index was read from to a document's lines now: the lines before the first changed line and
 * after the last one keep their records, and the lines between have none until the next index.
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

/** A declaration's line, without its indentation, a comment that ends it and a `{` before that. */
function declarationOf(lines, line) {
    return splitComment(lines[line] ?? '')[0].trim().replace(/\s*\{$/, '');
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

module.exports = { registerIndex, parseIndex, lineMapping, declarationOf, commentOf, entryOf };
