// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Document highlights, Go to Implementation, Go to Type Definition, workspace symbols and the call hierarchy, from the
// indexes index.js holds (docs/build/editor-index.md, The editor index): each starts from the record at the cursor and
// its target, as go to definition does, and compares places as they are in the files now. Highlights and calls come
// from each use's access, implementations from the index's impl lines, type definitions from its type lines, and a
// call's caller from the function block that holds it.
'use strict';

const fs = require('fs');
const path = require('path');
const vscode = require('vscode');
const { targetsOf } = require('./check');
const { indexes, OUTLINE, recordAt, locationOf, related, currentPlaces, placeKey, recordsOf, namedBy,
    ready, lineMapping } = require('./index');

/** The kinds of block that are a function's definition, from its name to its `}`. */
const FUNCTION_BLOCKS = new Set(['function', 'method', 'impl']);

/** The kinds of record that name a function, which the call hierarchy follows. */
const CALLABLE = new Set(['function', 'method']);

/** The kinds of record a call goes through without following it: a pointer, as a variable, parameter or field holds. */
const POINTERS = new Set(['variable', 'parameter', 'property']);

/**
 * What the call hierarchy says of the calls it cannot follow: a use that takes a function's address, a macro call's
 * argument that names it, a read of a value that can be called, a call through its trait's function from an impl
 * function's hierarchy, a call through a pointer and a macro's call.
 */
const UNFOLLOWED = {
    address: 'takes its address: calls through that pointer are not followed',
    macro: 'passes it to a macro: what the expansion does with it is not followed',
    read: 'reads it: calls through the value read are not followed',
    pointer: 'calls through this pointer: the functions it points to are not followed',
    expansion: 'a macro: the calls in its expansion are not followed',
};

/** What the call hierarchy says of a call Cove makes where no name is written, so that no reader looks for the name. */
const MADE = 'calls where no name is written: an operator, a subscript or a conversion';

/** How a highlight shows each access: a write as a write, a read and a call as reads, anything else as text. */
const HIGHLIGHTS = { write: 'Write', read: 'Read', call: 'Read' };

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
 * by its access (HIGHLIGHTS); where the position has no record with a target, the identifier's occurrences in the
 * text, since VS Code stops highlighting words in a language once it has a highlight provider.
 */
function highlights(document, position) {
    const found = recordAt(document, position);
    const kind = r => vscode.DocumentHighlightKind[r.role === 'use' ? HIGHLIGHTS[r.access] ?? 'Text' : 'Write'];

    if (!found?.record.target) {
        return occurrences(document, position);
    }

    return recordsOf(found.index, found.record.target, currentPlaces(),
        { only: document.uri.fsPath, named: namedBy(found.entry, found.record) })
        .map(m => new vscode.DocumentHighlight(m.location.range, kind(m.record)));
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
 * The implementations of the target at the position: for a trait, or a struct, union or enum with impls, the head of
 * each impl of the trait or on the type, through pointers and typedefs (an impl line's `type`), and for a typedef, of
 * a built-in or vector type too, each impl that applies to its type (its `alias` lines); else for a trait's function,
 * the impl functions that define it; else for a function declared before its definition, the definition; else the
 * target itself, so that a call on a known type stays at the one function it calls.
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
    // A typedef's impls are those of the struct, union or enum it names, as an impl line's `type` gives it.
    const named = found.record.kind === 'type' ? found.index.types.get(placeKey(target)) ?? target : target;
    const type = keyOf(found.index, named);
    const heads = [...indexes.values()].flatMap(index => {
        const through = new Set((index.aliases.get(placeKey(target)) ?? []).map(placeKey));

        return index.impls.filter(impl => keyOf(index, impl.trait) === key || through.has(placeKey(impl)) ||
            (type && keyOf(index, impl.type) === type)).map(impl => keyOf(index, impl)).filter(Boolean);
    });
    const group = [...related(key, now)]; // the trait's function first
    const body = definitionOf(key, now);
    const defined = body && placeKey(now(body.index, { file: body.file, line: body.block.line,
        character: body.block.start }) ?? place);
    const keys = heads.length ? heads : group.length > 1 && group[0] === key ? group.slice(1)
        : defined && defined !== key ? [defined] : [key];

    return [...new Set(keys)].map(locationAt);
}

/** A place's key, of a place as it is now, as a Location. */
function locationAt(key) {
    const [file, line, character] = key.split('\n');

    return new vscode.Location(vscode.Uri.file(file), new vscode.Range(+line, +character, +line, +character));
}

/**
 * Where the type of the declaration the record at the position names is declared, through pointers, arrays and a
 * function's result, by the declaration's `type` line, or for a macro by the use's own: a struct, union, enum,
 * typedef or type parameter; none for a built-in type.
 */
function typeDefinition(document, position) {
    const found = recordAt(document, position);
    const target = found?.record.target;
    const at = found && { file: document.uri.fsPath, line: found.record.line, character: found.record.start };
    const type = target && (found.index.types.get(placeKey(at)) ?? found.index.types.get(placeKey(target)));

    return type ? locationOf(found.index, type.file, type.line, type.character) : null;
}

/**
 * The module-level declarations an outline shows, the trait functions and the fields, each with its container, of
 * every index, each file from the first index holding it, whose name holds the query's characters in order, ignoring
 * case; VS Code ranks them.
 */
function workspaceSymbols(query) {
    const wanted = new RegExp([...query.toLowerCase()].map(c => c.replace(/[^\w]/g, '\\$&')).join('.*'));
    const listed = r => (r.role === 'top' && OUTLINE[r.kind]) ||
        (r.role === 'decl' && (r.kind === 'method' || r.kind === 'property'));
    const symbolKind = r => vscode.SymbolKind[r.kind === 'property' ? 'Field' : OUTLINE[r.kind]];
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
                    result.push(new vscode.SymbolInformation(name, symbolKind(r), r.container,
                        new vscode.Location(vscode.Uri.file(file), range)));
                }
            }
        }
    }

    return result;
}

/**
 * A call hierarchy item for a record of `index` in `file` that names a function, a pointer or a macro: its name as
 * written there, or the record's `name` (called), `detail`, by default its type, and the place of its declaration, of
 * the symbol kind `kind`. It keeps the target and its index, which VS Code hands back with the item.
 */
function itemOf(index, file, record, kind = record.kind === 'method' ? 'Method' : 'Function', detail = record.detail) {
    const name = record.name ?? index.get(file).lines[record.line].slice(record.start, record.end);
    const { file: to, line, character } = record.target;
    const at = locationOf(index, to, line, character, character + name.length);
    const item = new vscode.CallHierarchyItem(vscode.SymbolKind[kind], name, detail, at.uri, at.range, at.range);

    return Object.assign(item, { target: record.target, index });
}

/** The item of the function the record at the position names, or calls through a macro that designates it. */
function prepare(document, position) {
    const found = recordAt(document, position);
    const record = found?.record && called(found.index, document.uri.fsPath, found.record);

    return record?.target && CALLABLE.has(record.kind) ? itemOf(found.index, document.uri.fsPath, record) : null;
}

/**
 * What a use in `file` uses: for a use of an object-like macro whose value designates a function there (a `designates`
 * line), a use of that function at the macro's name, with the function's `name`, a read taking its address as a
 * function's does; else the use.
 */
function called(index, file, r) {
    const used = ['call', 'address', 'read', 'macro'].includes(r.access);
    const designated = used && index.designates.get(placeKey({ file, line: r.line, character: r.start }));
    const access = r.access === 'read' ? 'address' : r.access;

    return designated ? { ...r, kind: 'function', target: designated.target, name: designated.name, access } : r;
}

/**
 * The uses of the item's function, by the function that makes them and by how (UNFOLLOWED): each call, taken address
 * and macro argument naming the function or its trait's function, or any of its group for a trait's function, and
 * each such use of a macro that designates the function in any index (called); a call of the trait's function from an
 * impl function's hierarchy says it may call another impl; a call Cove makes where no name is written says so (MADE);
 * a use outside every function body under an item for its file, its detail prefixed by `file scope: `.
 */
function incoming(item) {
    const now = currentPlaces();
    const here = now(item.index, item.target);
    const trait = here && [...related(placeKey(here), now)][0]; // the trait's function, else the item's own
    const calls = new Map(); // caller and how -> its item and the calls' ranges
    const throughMacros = new Map(); // the placeKey of each use of a macro that designates the function -> the use

    for (const index of here ? indexes.values() : []) {
        for (const { use, target } of index.designates.values()) {
            const at = placeKey(now(index, target) ?? target) === placeKey(here) && now(index, use);
            const spelled = r => r.line === use.line && r.start === use.character;
            const record = at && index.get(use.file)?.records.find(spelled);
            const range = record && new vscode.Range(at.line, record.start, at.line, record.end);

            if (range && !throughMacros.has(placeKey(at))) {
                throughMacros.set(placeKey(at), { index, file: use.file, record: called(index, use.file, record),
                    location: new vscode.Location(vscode.Uri.file(use.file), range) });
            }
        }
    }

    for (const { index, file, record, location } of [...recordsOf(item.index, item.target, now, { narrow: true,
        made: true }), ...throughMacros.values()]) {
        const holding = b => FUNCTION_BLOCKS.has(b.kind) && holds(b, record);
        const used = record.role === 'use' && ['call', 'address', 'macro'].includes(record.access);
        const block = used && index.blocks.get(file)?.find(holding);
        const caller = block && index.get(file).records.find(t => t.role === 'top' && startsAt(block, t));
        const to = now(index, record.target);
        const viaTrait = record.access === 'call' && to && placeKey(to) !== placeKey(here) && placeKey(to) === trait;
        const how = viaTrait ? `calls through trait '${traitOf(index, record.target)}', which may call another impl`
            : record.made ? MADE : UNFOLLOWED[record.access] ?? '';

        if (used && caller?.target) {
            grouped(calls, now, itemOf(index, file, caller, undefined, how || caller.detail), location.range, how);
        } else if (used && !block) {
            grouped(calls, now, fileItem(file, `file scope${how ? `: ${how}` : ''}`), location.range, how);
        }
    }

    return [...calls.values()].map(({ item: from, ranges }) => new vscode.CallHierarchyIncomingCall(from, ranges));
}

/** The trait whose function is at `target` in `index`, from its `decl` record's container. */
function traitOf(index, target) {
    const records = index.get(target.file)?.records ?? [];

    return records.find(r => r.role === 'decl' && r.line === target.line && r.start === target.character)?.container;
}

/** A call hierarchy item for uses outside every function of `file`: the file, named by its base name. */
function fileItem(file, detail) {
    const start = new vscode.Range(0, 0, 0, 0);

    return new vscode.CallHierarchyItem(vscode.SymbolKind.File, path.basename(file), detail, vscode.Uri.file(file),
        start, start);
}

/**
 * The calls the item's function makes, by callee: each call inside its definition, of a function or method, also
 * through a macro that designates it (called), through a pointer a variable, parameter or field holds, or of any other
 * macro, the last two with what they cannot follow (UNFOLLOWED); and by callee and how, each function, method or value
 * that can be called by its type (a `callable` line) whose address it takes, that it passes to a macro or whose value
 * it reads, with what that use cannot follow; and by callee and how, each call Cove makes where no name is written,
 * which says so (MADE).
 */
function outgoing(item) {
    const now = currentPlaces();
    const target = now(item.index, item.target);
    const body = target ? definitionOf(placeKey(target), now) : null;
    const calls = new Map(); // callee and how -> its item and the calls' ranges
    const callable = r => CALLABLE.has(r.kind) || body.index.callables.has(placeKey(r.target));
    const passed = r => ['address', 'macro', 'read'].includes(r.access) && callable(r);
    const inside = r => r.role === 'use' && r.target && (r.access === 'call' || passed(r)) && holds(body.block, r);

    const entry = body?.index.get(body.file);
    const records = body ? [...entry.records.map(u => called(body.index, body.file, u)), ...entry.made] : [];

    for (const r of records.filter(inside)) {
        const at = now(body.index, { file: body.file, line: r.line }); // none on a line edited since the check
        const kind = CALLABLE.has(r.kind) ? undefined : 'Variable';
        const shown = r.made ? [undefined, MADE] : r.access !== 'call' ? [kind, UNFOLLOWED[r.access]]
            : CALLABLE.has(r.kind) ? [undefined, r.detail]
                : r.kind === 'macro' && !callable(r) ? ['Constant', UNFOLLOWED.expansion]
                    : POINTERS.has(r.kind) || r.kind === 'macro' ? ['Variable', UNFOLLOWED.pointer] : null;

        if (at && shown) {
            const range = new vscode.Range(at.line, r.start, at.line, r.end);
            const how = r.made ? 'made' : r.access === 'call' ? '' : r.access;
            grouped(calls, now, itemOf(body.index, body.file, r, ...shown), range, how);
        }
    }

    return [...calls.values()].map(({ item: to, ranges }) => new vscode.CallHierarchyOutgoingCall(to, ranges));
}

/** Add a call's range under its item, by its target, else its file, and `how`, what its detail says, to the calls. */
function grouped(calls, now, item, range, how = '') {
    const { index, target } = item;
    const linesIn = each => each.get(target.file)?.lines ?? [];
    const placeIn = each => ({ ...target, line: lineMapping(linesIn(index), linesIn(each)).toCurrent(target.line) });
    const place = target ? now(index, target) : { file: item.uri.fsPath };
    // An edited target can share the place it shows: it goes by its place in the first index whose text has its line,
    // or in its own, which a later check may have replaced since the item was made.
    const places = place ? [place] : [...[...indexes.values()].map(placeIn), target];
    const first = place ? 0 : places.findIndex(({ line }) => line >= 0);
    const key = `${place ? '' : first}\n${placeKey(places[first])}\n${how}`;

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
