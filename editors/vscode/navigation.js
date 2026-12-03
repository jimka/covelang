// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Document highlights, Go to Implementation, Go to Type Definition, workspace symbols and the call hierarchy, from the
// indexes index.js holds (docs/build.md, The editor index): each starts from the record at the cursor and its target,
// as go to definition does, and compares places as they are in the files now. Implementations come from the index's
// impl lines, type definitions from its tag lines, and a call's caller from the function block that holds it.
'use strict';

const fs = require('fs');
const path = require('path');
const vscode = require('vscode');
const { targetsOf } = require('./check');
const { indexes, OUTLINE, recordAt, locationOf, related, currentPlaces, placeKey, recordsOf, ready } = require('./index');
const { unqualified, elementType, returnType } = require('./completion');

/** The kinds of block that are a function's definition, from its name to its `}`. */
const FUNCTION_BLOCKS = new Set(['function', 'method', 'impl']);

/** The kinds of record that name a function, which the call hierarchy follows. */
const CALLABLE = new Set(['function', 'method']);

/**
 * Register the five providers, each answering once the indexes it reads have read the text as it is now (ready).
 *
 * @param context - the extension's context.
 * @param store - index.js's store.
 * @param checkNow - check.js's, which checks a target at once; without it, workspace symbols check no project.
 */
function registerNavigation(context, store, checkNow) {
    const selector = { language: 'cove', scheme: 'file' };
    // A call hierarchy item's document: the file of its function's declaration.
    const itemDocument = item => ({ uri: item.uri, languageId: 'cove' });
    const calls = {
        prepareCallHierarchy: (document, position) => ready(document, false, () => prepare(document, position)),
        provideCallHierarchyIncomingCalls: item => ready(itemDocument(item), true, () => incoming(item)),
        provideCallHierarchyOutgoingCalls: item => ready(itemDocument(item), true, () => outgoing(item)),
    };
    const at = provide => (document, position) => ready(document, false, () => provide(document, position));
    const symbols = query => (checkNow ? checkProjects(store, checkNow).then(() => workspaceSymbols(query))
        : workspaceSymbols(query));

    context.subscriptions.push(
        vscode.languages.registerDocumentHighlightProvider(selector, { provideDocumentHighlights: at(highlights) }),
        vscode.languages.registerImplementationProvider(selector, { provideImplementation: at(implementation) }),
        vscode.languages.registerTypeDefinitionProvider(selector, { provideTypeDefinition: at(typeDefinition) }),
        vscode.languages.registerCallHierarchyProvider(selector, calls),
        vscode.languages.registerWorkspaceSymbolProvider({ provideWorkspaceSymbols: symbols }));
}

/** Check, one after another, each target of each project of the workspace that has no index, as one none opened. */
async function checkProjects(store, checkNow) {
    const projects = await vscode.workspace.findFiles('**/cove.project', '{**/build/**,**/.worktrees/**}');

    for (const source of projects.map(project => path.join(path.dirname(project.fsPath), 'source'))) {
        for (const target of fs.existsSync(source) ? targetsOf(path.join(source, 'main.cove')) : []) {
            if (!store.indexOf(target)) {
                await checkNow(target);
            }
        }
    }
}

/**
 * The records of the document's file in the group of the target at the position, a declaration as a write and a use
 * as a read; where the position has no record with a target, the identifier's occurrences in the text, since VS Code
 * stops highlighting words in a language once it has a highlight provider.
 */
function highlights(document, position) {
    const found = recordAt(document, position);
    const { Read, Write } = vscode.DocumentHighlightKind;

    if (!found?.record.target) {
        return occurrences(document, position);
    }

    return recordsOf(found.index, found.record.target, currentPlaces(), { only: document.uri.fsPath })
        .map(m => new vscode.DocumentHighlight(m.location.range, m.record.role === 'use' ? Read : Write));
}

/** Each whole-word occurrence, in the document, of the identifier around the position, as a text highlight. */
function occurrences(document, position) {
    const lines = document.getText().split('\n');
    const text = lines[position.line] ?? '';
    const word = /\w*$/.exec(text.slice(0, position.character))[0] + /^\w*/.exec(text.slice(position.character))[0];
    const pattern = new RegExp(`\\b${word}\\b`, 'g');
    const at = (line, start) => new vscode.Range(line, start, line, start + word.length);

    return /^[A-Za-z_]\w*$/.test(word) ? lines.flatMap((each, line) => [...each.matchAll(pattern)]
        .map(m => new vscode.DocumentHighlight(at(line, m.index), vscode.DocumentHighlightKind.Text))) : [];
}

/**
 * The implementations of the target at the position: for a trait, or a type with impls, the head of each impl of the
 * trait or on the type; else for a trait's function, the impl functions that define it; else the target itself, so
 * that a call on a known type stays at the one function it calls.
 */
function implementation(document, position) {
    const found = recordAt(document, position);
    const target = found?.record.target;
    const now = currentPlaces();
    const place = target && now(found.index, target);

    if (!place) {
        return target ? [locationOf(found.index, target.file, target.line, target.character)] : null;
    }

    const key = placeKey(place);
    const keyOf = (index, at) => (at && now(index, at) ? placeKey(now(index, at)) : null);
    const headOf = (index, impl) => index.get(impl.file)?.records
        .find(r => r.line === impl.line && r.start === impl.character)?.target;
    const heads = [...indexes.values()].flatMap(index => index.impls
        .filter(impl => keyOf(index, impl.trait) === key || keyOf(index, headOf(index, impl)) === key)
        .map(impl => keyOf(index, impl)).filter(Boolean));
    const group = [...related(key, now)]; // the trait's function first
    const keys = heads.length ? heads : group.length > 1 && group[0] === key ? group.slice(1) : [key];

    return [...new Set(keys)].map(locationAt);
}

/** A place's key, of a place as it is now, as a Location. */
function locationAt(key) {
    const [file, line, character] = key.split('\n');

    return new vscode.Location(vscode.Uri.file(file), new vscode.Range(+line, +character, +line, +character));
}

/**
 * Where the struct, union or enum of the type at the position is declared: the type of a value, or a function's
 * result, through any pointers and arrays, by its spelling's tag line; none for any other type.
 */
function typeDefinition(document, position) {
    const found = recordAt(document, position);
    const detail = found?.record.detail;

    for (let type = detail && unqualified(returnType(detail) ?? detail); type; type = elementType(type)) {
        const tag = found.index.tags.get(type);

        if (tag) {
            return locationOf(found.index, tag.file, tag.line, tag.character);
        }
    }

    return null;
}

/**
 * The module-level declarations an outline shows and the trait functions, of every index, each file from the first
 * index holding it, whose name holds the query's characters in order, ignoring case; VS Code ranks them.
 */
function workspaceSymbols(query) {
    const wanted = new RegExp([...query.toLowerCase()].map(c => c.replace(/[^\w]/g, '\\$&')).join('.*'));
    const listed = r => (r.role === 'top' && OUTLINE[r.kind]) || (r.role === 'decl' && r.kind === 'method');
    const now = currentPlaces();
    const seen = new Set();
    const result = [];

    for (const index of indexes.values()) {
        for (const [file, entry] of [...index].filter(([each]) => !seen.has(each))) {
            seen.add(file);

            for (const r of entry.records.filter(listed)) {
                const name = entry.lines[r.line]?.slice(r.start, r.end); // none once the file is gone
                const at = name && wanted.test(name.toLowerCase()) && now(index, { file, line: r.line });

                if (at) {
                    const range = new vscode.Range(at.line, r.start, at.line, r.end);
                    result.push(new vscode.SymbolInformation(name, vscode.SymbolKind[OUTLINE[r.kind]], r.container,
                        new vscode.Location(vscode.Uri.file(file), range)));
                }
            }
        }
    }

    return result;
}

/**
 * A call hierarchy item for a record of `index` in `file` that names a function: its name as written there, its type
 * and the place of its declaration. It keeps the target and its index, which VS Code hands back with the item.
 */
function itemOf(index, file, record) {
    const name = index.get(file).lines[record.line].slice(record.start, record.end);
    const { file: to, line, character } = record.target;
    const at = locationOf(index, to, line, character, character + name.length);
    const kind = record.kind === 'method' ? vscode.SymbolKind.Method : vscode.SymbolKind.Function;
    const item = new vscode.CallHierarchyItem(kind, name, record.detail, at.uri, at.range, at.range);

    return Object.assign(item, { target: record.target, index });
}

/** The item of the function the record at the position names. */
function prepare(document, position) {
    const found = recordAt(document, position);
    const record = found?.record;

    return record?.target && CALLABLE.has(record.kind) ? itemOf(found.index, document.uri.fsPath, record) : null;
}

/**
 * The calls of the item's function, by the function that makes them: each use of the function or of its trait's
 * function, or of any of its group for a trait's function, inside a function's definition.
 */
function incoming(item) {
    const calls = new Map(); // caller's place -> its item and the calls' ranges
    const records = recordsOf(item.index, item.target, currentPlaces(), { narrow: true });

    for (const { index, file, record, location } of records) {
        const holding = b => FUNCTION_BLOCKS.has(b.kind) && holds(b, record);
        const block = record.role === 'use' && CALLABLE.has(record.kind) && index.blocks.get(file)?.find(holding);
        const caller = block && index.get(file).records.find(t => t.role === 'top' && startsAt(block, t));

        if (caller?.target) {
            grouped(calls, itemOf(index, file, caller), location.range);
        }
    }

    return [...calls.values()].map(({ item: from, ranges }) => new vscode.CallHierarchyIncomingCall(from, ranges));
}

/** The functions the item's function calls, by callee: each use of a function inside its definition. */
function outgoing(item) {
    const now = currentPlaces();
    const target = now(item.index, item.target);
    const body = target ? definitionOf(placeKey(target), now) : null;
    const calls = new Map(); // callee's place -> its item and the calls' ranges
    const inside = r => r.role === 'use' && r.target && CALLABLE.has(r.kind) && holds(body.block, r);

    for (const r of body ? body.index.get(body.file).records.filter(inside) : []) {
        const at = now(body.index, { file: body.file, line: r.line }); // none on a line edited since the check

        if (at) {
            grouped(calls, itemOf(body.index, body.file, r), new vscode.Range(at.line, r.start, at.line, r.end));
        }
    }

    return [...calls.values()].map(({ item: to, ranges }) => new vscode.CallHierarchyOutgoingCall(to, ranges));
}

/** Add a call's range under its item, by the item's place, to a Map of calls. */
function grouped(calls, item, range) {
    const { line, character } = item.selectionRange.start;
    const key = placeKey({ file: item.uri.fsPath, line, character });

    (calls.get(key) ?? calls.set(key, { item, ranges: [] }).get(key)).ranges.push(range);
}

/**
 * The definition of the function whose place now has `key`, in any index: the `top` record targeting it at which a
 * function's block starts.
 *
 * @returns `{ index, file, block }`, or null for a function with no body in any index.
 */
function definitionOf(key, now) {
    for (const index of indexes.values()) {
        for (const [file, entry] of index) {
            const defines = t => t.role === 'top' && t.target && now(index, t.target) &&
                placeKey(now(index, t.target)) === key;
            const starts = t => (index.blocks.get(file) ?? []).find(b => FUNCTION_BLOCKS.has(b.kind) && startsAt(b, t));
            const block = entry.records.filter(defines).map(starts).find(Boolean);

            if (block) {
                return { index, file, block };
            }
        }
    }

    return null;
}

/** Whether block `b` starts at record `r`. */
function startsAt(b, r) {
    return b.line === r.line && b.start === r.start;
}

/** Whether block `b` holds record `r`: at or after its start and at or before its end. */
function holds(b, r) {
    const after = r.line > b.line || (r.line === b.line && r.start >= b.start);

    return after && (r.line < b.endLine || (r.line === b.endLine && r.start <= b.end));
}

module.exports = { registerNavigation, CALLABLE };
