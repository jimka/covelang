// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Go to definition, hover with the declaration's doc comment, references, the outline and semantic colours, from the
// index that `cove check --index` prints (docs/build/editor-index.md, The editor index). check.js runs the checks, and
// each index a check prints replaces its target's, which the providers read until the next.
'use strict';

const path = require('path');
const vscode = require('vscode');
const { checkTarget, keyOf, textsRead, textHash, readLines, targetsOf, unescaped, parseFix } = require('./check');

/** The index's kinds, which are VS Code's semantic token types, in the order of the legend. */
const KINDS = ['namespace', 'struct', 'enum', 'type', 'typeParameter', 'interface', 'function', 'method', 'variable',
    'parameter', 'property', 'enumMember', 'macro', 'label'];

/** The outline's symbol kind for each kind a `top` record has. */
const OUTLINE = { struct: 'Struct', enum: 'Enum', type: 'Class', interface: 'Interface', function: 'Function',
    method: 'Method', variable: 'Variable', enumMember: 'EnumMember' };

/** The kinds of the lines that hold a record. */
const ROLES = new Set(['top', 'decl', 'use']);

/** The markers of a comment's lines, which docOf takes off: an opening `/*` or `//`, a leading `*`, the closing one. */
const MARKERS = /^\s*(?:\/\*+\/?|\/\/+|\*(?!\/))\s?|\s*\*+\/$/g;

/**
 * The lines a hover shows of a declaration's signature: enough for a parameter list wrapped over several lines, while
 * a longer one, as a struct's initializer is, shows no more than a short block.
 */
const MAX_DECLARATION_LINES = 8;

/**
 * How many times lineMapping divides a range of lines. After 20 random edits of a file of std, more levels changed 1
 * mapping in 400, one level alone a third; the limit keeps its time a small multiple of any two texts' length.
 */
const MAX_RANGE_DEPTH = 3;

/** The index of each check target, by `keyOf`: each Cove file's lines as read and its records. */
const indexes = new Map();

/** The keys of the indexes a save made stale: they still answer, but their target is checked again. */
const stale = new Set();

/** The target of each index, by its key. */
const targets = new Map();

/** check.js's `settle`, which ready awaits; none until extension.js gives it (useSettle). */
let settler = null;

/** examples.js's `link`, which hoverAt gives its text to; none until registerExamples gives it (useLinks). */
let linker = null;

/**
 * Fired when a check ends, so that VS Code asks for the semantic colours again and check.js checks the open files whose
 * target has no index yet, which that check may have kept waiting.
 */
let changed = null;

/**
 * Register the five providers and the status bar item of the active document's index.
 *
 * @param context - the extension's context.
 * @returns what check.js calls: `has(target)`, whether a target has an index that is not stale, `isCurrent(target,
 * file)`, whether that index also does not hold the file or read it as it is now, `outdate(file)`, which makes every
 * index holding the file stale, `staleTargets()`, the targets of the stale indexes, `readersOf(file)`, the targets
 * whose index lists the file in its `header` lines, `update(target, text, texts)`, which marks what a check of the
 * unsaved `texts` printed `own`, `{ bodies, stopped }`, the places of the bodies its `partial` lines name, which did
 * not parse, and whether it printed none, and makes it the target's current index, unless the check left something out
 * and the target's index, whose records it keeps through lineMapping, did not stop and left out none of those bodies;
 * while the check left something out, it marks the index it keeps `kept`, the check's `own` with `earlier`, whether
 * that index is an earlier check's; `onDidChange`, the event `update` fires, `indexOf(target)`, the target's index, or
 * undefined, `useSettle(settle)`, which gives ready check.js's `settle`, and `useLinks(link)`, which gives hover
 * `link(text, index, docs)`: from its Markdown and docsAt's ranges, a promise of what it shows, or nothing for the text.
 */
function registerIndex(context) {
    const selector = { language: 'cove', scheme: 'file' };
    const legend = new vscode.SemanticTokensLegend(KINDS, ['declaration']);
    changed = new vscode.EventEmitter();
    const tokens = {
        onDidChangeSemanticTokens: changed.event,
        provideDocumentSemanticTokens: document => semanticTokens(document, legend),
    };
    const item = vscode.window.createStatusBarItem(vscode.StatusBarAlignment.Left);
    item.command = 'workbench.actions.view.problems';
    const has = target => indexes.has(keyOf(target)) && !stale.has(keyOf(target));

    context.subscriptions.push(changed, item,
        vscode.languages.registerDefinitionProvider(selector, { provideDefinition: definition }),
        vscode.languages.registerHoverProvider(selector, { provideHover: hover }),
        vscode.languages.registerReferenceProvider(selector, { provideReferences: references }),
        vscode.languages.registerDocumentSymbolProvider(selector, { provideDocumentSymbols: outline }),
        vscode.languages.registerDocumentSemanticTokensProvider(selector, tokens, legend),
        changed.event(() => showIndexState(item, has)),
        vscode.window.onDidChangeActiveTextEditor(() => showIndexState(item, has)));

    return {
        has,
        isCurrent: (target, file) => has(target) && isExact(indexes.get(keyOf(target)), file),
        outdate(file) {
            for (const [key, index] of indexes) {
                if (index.has(file)) {
                    stale.add(key);
                }
            }
        },
        staleTargets: () => [...stale].map(key => targets.get(key)).filter(Boolean),
        readersOf: file => [...indexes].filter(([, index]) => index.headers.has(file)).map(([key]) => targets.get(key)),
        onDidChange: changed.event,
        indexOf: target => indexes.get(keyOf(target)),
        update(target, text, texts = new Map()) {
            const parsed = parseIndex(target.cwd, text, texts);
            parsed.own = { bodies: [...parsed.partial.values()].flat(), stopped: !text };
            targets.set(keyOf(target), target);

            // An incomplete check keeps the index that has every body it left out, by its file, impl and name, if any.
            const held = indexes.get(keyOf(target));
            const same = body => b => b.file === body.file && b.container === body.container && b.name === body.name;
            const reads = body => !held.own.bodies.some(same(body));
            const incomplete = parsed.own.stopped || parsed.own.bodies.length > 0;
            const earlier = incomplete && Boolean(held) && !held.own.stopped && parsed.own.bodies.every(reads);
            const stored = earlier ? held : parsed;
            stored.kept = incomplete ? { ...parsed.own, earlier } : undefined;
            indexes.set(keyOf(target), stored);

            stale.delete(keyOf(target));
            changed.fire();
        },
        useSettle(settle) {
            settler = settle;
        },
        useLinks(link) {
            linker = link;
        },
    };
}

/**
 * Show the active Cove document's state in `item`: its index kept, as while a body does not parse, naming that body,
 * or after a check that printed none; or its file in no build, under a project's `source/` with every index of its
 * targets current, printed by its last check, and none holding it; else nothing.
 *
 * @param has - the store's `has`.
 */
function showIndexState(item, has) {
    const document = vscode.window.activeTextEditor?.document;
    const file = document?.languageId === 'cove' ? document.uri.fsPath : null;
    // A file no index holds shows its own target's kept state, which may be why.
    const index = file ? entryOf(document)?.index ?? indexes.get(keyOf(checkTarget(file))) : undefined;
    const kept = index?.kept;
    const body = kept?.bodies[0];
    // Only indexes of checks that printed one tell: a kept index may be of a check before the file was loaded.
    const leaves = target => has(target) && !indexes.get(keyOf(target)).kept && !indexes.get(keyOf(target)).has(file);
    const unbuilt = file && !kept && checkTarget(file).key !== file && targetsOf(file).every(leaves);

    const cause = body ? `${path.basename(body.file)}:${body.line + 1}: the body of '${body.name}' does not parse`
        : 'The last check stopped before name resolution, as after a syntax error outside a function body';
    const answers = kept?.earlier ? `the editor answers from an earlier check${leftOut(index)}`
        : body ? 'the editor knows none of its names yet' : 'the editor has no index';
    item.text = kept?.earlier ? '$(history) Cove: earlier index' : kept ? '$(warning) Cove: incomplete index'
        : '$(circle-slash) Cove: not in any build';
    item.tooltip = kept ? `${cause}, so ${answers}` : 'No build of this project loads this file, so no check reads it';

    if (kept || unbuilt) {
        item.show();
    } else {
        item.hide();
    }
}

/** The first body the check of `index` left out, as `, which left out …` after that check is named; '' for none. */
function leftOut(index) {
    const body = index.own.bodies[0];

    return body ? `, which left out the body of '${body.name}' in ${path.basename(body.file)}` : '';
}

/** Whether an index read a file as it is now, open or saved; true when the index does not hold it. */
function isExact(index, file) {
    const entry = index.get(file);

    return !entry || entry.lines.join('\n') === currentLines(file).join('\n');
}

/**
 * Run `answer` once the indexes it reads have read the document as it is now: after check.js's settle, of its own
 * target or with `all` of all its targets and every stale index; at once when no settle was given.
 *
 * @param later - wait for the check due after the last change instead of starting it now.
 * @returns `answer`'s result, or a promise of it.
 */
function ready(document, all, answer, later = false) {
    const settled = settler?.(document, all, later);

    return settled ? settled.then(answer) : answer();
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
 * The keyword, attribute name, import line word or clang builtin at a position of a document, with its entry and text;
 * or null.
 */
function wordAt(document, position) {
    const found = entryOf(document);
    const line = found ? found.mapping.toSaved(position.line) : -1;
    const word = found?.entry.words.find(w => w.line === line && w.start <= position.character &&
        position.character <= w.end);

    return word ? { ...found, word, text: found.index.wordDocs.get(word.key) ?? '' } : null;
}

/**
 * A place of an index as a Location in the file as it is now (currentLines), its line following the edits made since
 * the index read the file. A place on a line edited since is where the edited lines start, below the last line before
 * it that the file still has: at `start` while that line has the same text up to the end of the name there, else at 0.
 */
function locationOf(index, file, line, start, end = start) {
    const [saved, current] = [linesIn(index, file), currentLines(file)];
    const { toCurrent } = lineMapping(saved, current);
    let kept = line;

    while (kept >= 0 && toCurrent(kept) < 0) {
        kept--;
    }

    const now = toCurrent(kept) + (kept < line ? 1 : 0); // the file's first line when none before it is kept
    const named = text => text?.slice(0, start) + /^\w*/.exec(text?.slice(start) ?? '')[0];
    const column = kept === line || (current[now] && named(current[now]) === named(saved[line])) ? start : 0;
    const range = new vscode.Range(now, column, now, kept === line ? end : column);

    return new vscode.Location(vscode.Uri.file(file), range);
}

/** The target of the record at the position. */
function definition(document, position) {
    return ready(document, false, () => {
        const found = recordAt(document, position);
        const target = found?.record.target;

        return target ? locationOf(found.index, target.file, target.line, target.character) : null;
    });
}

/** The records, calls made where no name is written included, in the group of the position's target (recordsOf). */
function references(document, position, context) {
    return ready(document, true, () => {
        const found = recordAt(document, position);
        const shown = r => context.includeDeclaration || r.role === 'use';

        return found?.record.target ? recordsOf(found.index, found.record.target, currentPlaces(),
            { made: true, named: namedBy(found.entry, found.record) })
            .filter(m => shown(m.record)).map(m => m.location) : [];
    });
}

/**
 * Every record of every index whose target is in the group of `target`, a target of `index`, each place once: both
 * builds of a project, and a library's uses in each project that imports it. Places compare by `comparing` and show as
 * they are in the files now, since a stale index read a file before its last save.
 *
 * @param now - currentPlaces' function.
 * @param options - `narrow`, whether to keep only the target and its trait's function, leaving out the trait's other
 * impls, `only`, a file whose records alone are wanted, `made`, whether to read each file's calls made where no
 * name is written after its records, and `named`, the record whose name alone is wanted of what a C declaration's place
 * declares (cKeys), as one macro call can declare several.
 * @returns `{ index, file, record, location }` for each record, `location` where it is now.
 */
function recordsOf(index, target, now, { narrow = false, only = null, made = false, named = null } = {}) {
    const { place, key, searched, keyIn } = comparing(index, target, now);
    const group = place ? [...related(key, now)] : [key];
    const keys = new Set(narrow && group[0] !== key ? [key, group[0]] : group);
    const other = (each, entry, r) => named && each.cdecls.has(placeKey(r.target)) &&
        cKeys(namedBy(entry, r))[0] !== cKeys(named)[0];
    const places = new Map(); // place key -> its record, so that a file two indexes hold gives each record once

    for (const each of searched) {
        for (const [file, entry] of only ? [[only, each.get(only)]].filter(([, held]) => held) : each) {
            for (const record of made ? [...entry.records, ...entry.made] : entry.records) {
                const matched = keys.has(keyIn(each, record.target)) && !other(each, entry, record);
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

/**
 * How the places of indexes compare with `target` of `index`: as they are in the files now, in every index, or for a
 * target on a line edited since its index read the file as that index has them, within it alone.
 *
 * @param now - currentPlaces' function.
 * @returns `place`, the target's now, or null, `key`, its placeKey, `searched`, the indexes that compare, and
 * `keyIn(index, place)`, the key of a place of an index, null for no place and for one that does not compare.
 */
function comparing(index, target, now) {
    const place = now(index, target);
    const keyIn = (each, at) => {
        const to = at && (place ? now(each, at) : each === index && at);

        return to ? placeKey(to) : null;
    };

    return { place, key: placeKey(place ?? target), searched: place ? [...indexes.values()] : [index], keyIn };
}

/** A record of a file's entry with its `name`, as the file writes it. */
function namedBy(entry, record) {
    return { ...record, name: entry.lines[record.line].slice(record.start, record.end) };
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
        const lines = linesIn(index, place.file);

        if (!mappings.has(lines)) {
            mappings.set(lines, lineMapping(lines, currentLines(place.file)));
        }

        const line = mappings.get(lines).toCurrent(place.line);

        return line < 0 ? null : { ...place, line };
    };
}

/** The lines of a file, a C header too, as the check of `index` read them; none where that cannot be told. */
function linesIn(index, file) {
    return index.sections.get(file)?.lines ?? [];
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

/**
 * The declaration's signature, from its first line to its signature's last, for a C function that a doc statement
 * documents its declaration with that comment's names (documentedSignature), or `module <name>` for a module, for a
 * use of a value its type, for a macro's call the call's type or why Cove cannot tell it, for a number type's keyword
 * or typedef the type's size and limits (limitsOf), and the declaration's doc comment, a C header's as plain text
 * unless a doc statement gives its own Markdown, or the module's doc comment; then
 * a keyword's, attribute's or import line word's text, after its key where no name is; from a kept index, a last line
 * saying why it is kept.
 */
function hover(document, position) {
    return ready(document, false, () => hoverAt(document, position));
}

/** hover's answer, from the index as it is. */
function hoverAt(document, position) {
    const words = wordAt(document, position);
    const found = recordAt(document, position) ?? (words && { ...words, record: words.word });

    if (!found) {
        return null;
    }

    const { record, mapping } = found;
    const target = record.target;
    const text = new vscode.MarkdownString();
    const inCove = found.index.scopes.has(target?.file);
    const here = { file: document.uri.fsPath, line: record.line, character: record.start };
    const why = found.index.untyped.get(placeKey(here));
    const linesOf = file => linesIn(found.index, file);
    const name = found.entry.lines[record.line].slice(record.start, record.end);
    const cdoc = target && cdocOf(found.index, target, { ...record, name });
    let doc = '';

    if (target) {
        const { first, signature } = spanOf(found.index, target);
        const range = docRangeOf(found.index, target, { ...record, name });
        const documented = documentedSignature(cdoc, linesOf);
        text.appendCodeblock(record.kind === 'namespace' ? `module ${found.index.modules.get(target.file)}`
            : documented ? `${documented.label};`
            : declarationOf(linesOf(target.file), first, signature, range), inCove ? 'cove' : 'c');
        doc = docTextOf(found.index, target, linesOf, { ...record, name }, document.uri.fsPath);
    } else if (found.word) {
        text.appendCodeblock(record.key, 'cove');
    }

    // A macro's call (a `macrocall` line), a function-like one's or one through an object-like macro's value, as of
    // glibc's `sa_handler` or `#define cb real`, has the call's type, as a direct call of a function, or an `untyped`
    // reason; any other use of a macro its value's, which `detail` gives.
    const callType = found.index.macroCalls.get(placeKey(here));

    if (callType !== undefined) {
        text.appendMarkdown(why ? `\n\nCove cannot tell this call's type: ${why}`
            : callType ? `\n\nType of this call: \`${callType}\`` : '');
    } else if (record.detail && record.role === 'use' && record.kind !== 'function' && record.kind !== 'method') {
        text.appendMarkdown(`\n\nType: \`${record.detail}\``);
    }

    const limits = limitsOf(found.index, target ?? here, name);

    if (limits) {
        text.appendMarkdown(`\n\n${limits}`);
    }

    if (doc && (inCove || cdoc)) {
        text.appendMarkdown(`\n\n${doc}`);

        if (cdoc?.hidden.length) {
            const { uri: file, range: { start } } = locationOf(found.index, cdoc.file, cdoc.line, cdoc.character);
            const uri = file.with({ fragment: `${start.line + 1},${start.character + 1}` });
            text.appendMarkdown(`\n\n*[The whole comment](${uri}) documents other names too.*`);
        }
    } else if (doc) {
        text.appendMarkdown('\n\n');
        text.appendText(doc);
    }

    if (words?.text) {
        text.appendMarkdown(`\n\n${words.text}`);
    }

    const { kept } = found.index;
    const body = kept?.bodies[0];

    if (kept?.earlier) {
        const cause = body ? `${path.basename(body.file)}:${body.line + 1} does not parse`
            : 'the last check stopped before name resolution';
        text.appendMarkdown(`\n\n*From an earlier check${leftOut(found.index)}: ${cause}.*`);
    }

    const line = mapping.toCurrent(record.line);

    const range = new vscode.Range(line, record.start, line, record.end);
    const linked = target && linker?.(text, found.index, docsAt(found.index, target, { ...record, name }));

    return linked ? linked.then(contents => new vscode.Hover(contents, range)) : new vscode.Hover(text, range);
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
 * Read an index (docs/build/editor-index.md, The editor index), section by section: one whose digest an index of the
 * store has is that index's, so that after an edit only what changed is read. A record has its places in VS Code's
 * UTF-16 units from 0; its `access` says how a use uses its value, its `container` is an impl function's impl, a
 * field's struct or union or a trait function's trait, and for a use of a C member the name of its struct or union, as
 * a `cdoc` line names it.
 *
 * @param cwd - the directory relative paths start from.
 * @param text - the index cove printed.
 * @param texts - the unsaved text the check read of each file it was given, which the others have as saved now.
 * @returns a Map from each Cove file to `{ lines, records, words, made }`, `words` its keywords, attribute names,
 * import line words and uses of clang builtins, `{ line, start, end, key }`, `made` the calls the checker makes where
 * no name is written, as records with the called function's `name`, which references and the call hierarchy read, with
 * properties, a Joined for each Map or Set: `members`, from each type, as `dots` name it, to its members in rank order,
 * `{ name, kind, file, line, character, type, rank, scoped, container, applies, path }`, `container` a C member's
 * struct or union, as for a record, `applies` whether `x.name` can call it, `path` the composed fields that reach its
 * struct, as `a.c`, '' for the type's own; `dots`, from a file to its `.`, `->` and `?.` with their receiver's type,
 * `<file>\n<file as cove names it>\n<name>`, `{ line, character, type }`; `spans`, from a declaration's
 * placeKey to its lines and its first token's character, `{ first, signature, last, start }`; `takes`, from a function's or a generic type's to
 * `{ parameters, typeParameters }`, the number of the one, `self` left out, and the names of the other; `types`, from a
 * declaration's placeKey, or the use's of a macro or a C member, to its type's declaration's place; `untyped`, from a
 * use's placeKey to why Cove cannot tell its macro call's type; `tags`, from a
 * file to the tags it can name, `{ keyword, name, file, line, character }`; `cnames`, from a module's file to the C
 * names a Cove declaration's export line shadows, read as export lines are; `cprivates`, from a module's file to the C
 * names its own headers make visible to it that it does not pass on, read so too; `statics`, from the placeKey of `T`
 * in `T::` to the static functions `T::f` reaches from the place's module, or each candidate of an ambiguous call, read
 * as export lines are, with `applies` as for members; `scopes`, from each module's file to the files of the modules
 * whose impls it can call; `exports`, from a module's file to its export lines, `{ name, kind, file, line, character,
 * isStatic }`; `passes`, from a module's file to the files of the modules whose exports it inherits; `tests`, the Set
 * of test files; `imports`, from a file to the names its imports bind, read as export lines are; `bindings`, from a
 * file to its module names, `{ name, file }`; `blocks`, from a file to its blocks, sorted by their start, `{ line,
 * start, endLine, end, kind }`; `keywords`, the keywords; `implements`, pairs of an impl function's place and its trait
 * function's, each `{ file, line, character }` as a record's target; `impls`, each impl's head as such a place, with
 * its trait's and its type's declaration's places or null as `trait` and `type`; `partial`, from a file to the place,
 * `name` and `container` (its impl, else '') of each function whose body did not parse; `headers`, the Set of files the
 * checks' header reading read; `unused`, from a file to its unused imports and entries of their lists, `{ from, to,
 * message, title, removal, share }`, `removal` the span `{ from, to }` whose deletion removes it and `share` its
 * part of the deletion of all of them, null when another's holds it; `paused`, the error count of a check that
 * judged no import, else 0; `skips`, from a file to the runs of lines the build skips, `{ first, last }` from 0;
 * `statements`, from a file to its import statements, `{ start, pathStart, pathEnd, headEnd, end, path, binding,
 * list, entries }`, its places `{ line, character }` or null for none, `list` the insertion `{ at, text }` that
 * lists a name, written `*` in `text`, `entries` its list's `{ start, end, name, removal }`; `exportStatements`,
 * from a file to its export lines, `{ start, end, pathStart, pathEnd, path }`, placed so too; `exporteds`, from a
 * declaration's placeKey to its `[[export]]` C name; `docs`, from a declaration's placeKey, a C one's with its key
 * (docRangeOf), to its doc comment's range, `{ line, character, endLine, end }`; `cdocs`, from a C declaration's
 * place and key (cdocOf) to its doc comment's range with its `file`, a function's `prototype` and the lines that belong
 * only to other names, `hidden`, each `[from, to]` from 0; `cdecls`, the C declarations' placeKeys;
 * `modules`, from a module's file to its name; `lists`, from the placeKey of a
 * callee's or a declared function's name to its list, `{ open, close, receiver, comment, items }`, its brackets'
 * places, whether its first item is a receiver and whether a `//` comment is inside, and its items in order, `{ start,
 * end, effect, name }`, `name` a parameter's name's place or null; `parameters`, from the placeKey of a parameter's
 * name to the place of its function's name and its number in that list from 0, `{ list, number }`; `typeParameters`,
 * from the placeKey of a type parameter to the declarations whose doc comments describe it, its own first, `{ owner,
 * name }`, the places of the declaration's name and of its own type parameter there; `qualifiers`, the placeKeys of the
 * segments before `::`; `callables`, the placeKeys of the values that can be called by their type; `designates`, from
 * the placeKey of an object-like macro's use to the function its value designates there, `{ use, target, name }`, the
 * use's place and the function's place and name; `macroCalls`, from the placeKey of a macro's name at a call to the
 * call's type, '' for one Cove cannot tell; `importable`, each module an import could name, `{ file, name, test }`,
 * sorted by name, `test` for a test file of the source root; `values`, from an enum's placeKey to its enumerators in
 * order, each a place with its `value` in decimal, or `-` and the `reason` Cove cannot tell it; `named`, from the
 * placeKey of a named argument's `.` not finished to the parameters it may name, in order, `{ name, type, file, line,
 * character }`, the place its name's; `calls`, from a file to its calls whose parameters Cove can tell, each the place
 * of the called name, which `lists` has, with `passes`, the number of the parameter each argument gives or null, and
 * for a callee no Cove function declares `signature` and `ranges`, each parameter's `[start, end]` in it; `wordDocs`,
 * from a word's key to its text; `aliases`, from the placeKey of a typedef to the places of the heads and functions of
 * the impls that name its type through it and apply to it (the last field of their `alias` lines), each with the
 * typedef's place as `typedef`; `unreached`, the Set of the keys `<typedef's placeKey>\n<module file>\n<function's
 * placeKey>` of the impl functions that the module can call but that its call through the typedef does not reach;
 * `shadowed`, the Set of the keys `<type>\n<module file>\n<path>\n<method's placeKey>` of the methods of a type's
 * members, by their path, that the module can call but that its call `x.name()` does not reach; `limits`, from a number
 * type to its size and limits; `numbers`, from `<placeKey>\t<C name>` to the number type of the keyword or the typedef
 * there, the C name '' for Cove's own, or null where two modules read it as different types.
 */
function parseIndex(cwd, text, texts = new Map()) {
    const held = [...indexes.values()].filter(index => index.cwd === cwd);
    const textOf = textsRead(texts);
    // Each section's file -> its digest and texts: several for one that `--names` prints in parts, or that cove names in
    // two ways, as a header read through two others.
    const parts = new Map();

    for (const part of text.split('\nsection').slice(1)) {
        const [, name = '', digest = ''] = part.slice(0, part.indexOf('\n')).split('\t');
        const file = name && path.resolve(cwd, name);
        const before = parts.get(file);
        // Together they have a digest if each has one, which a part of `--names` may not.
        parts.set(file, before ? { digest: before.digest && digest && `${before.digest} ${digest}`,
            texts: [...before.texts, part] } : { digest, texts: [part] });
    }

    const sections = new Map([...parts].map(([file, { digest, texts: written }]) => {
        const same = digest && held.map(index => index.sections.get(file)).find(section => section?.digest === digest);

        return [file, same || parseSection(cwd, file, digest, written, textOf)];
    }));
    const all = [...sections.values()];
    const files = new Map(all.filter(section => section.entry).map(section => [section.file, section.entry]));
    const program = sections.get('') ?? parseSection(cwd, '', '', [], textOf);

    for (const kind of JOINED) {
        files[kind] = new Joined(sections, kind);
    }

    return Object.assign(files, { cwd, sections, implements: all.flatMap(section => section.implements),
        impls: all.flatMap(section => section.impls), keywords: program.keywords, importable: program.importable,
        headers: new Set(all.filter(section => section.isHeader).map(section => section.file)),
        wordDocs: program.wordDocs, limits: program.limits, reaches: program.reaches, paused: program.paused });
}

/** The Maps and Sets of an index's sections that a Joined reads as one, by their name in an index (parseIndex). */
const JOINED = ['members', 'scopes', 'exports', 'passes', 'tests', 'imports', 'bindings', 'blocks', 'partial', 'unused',
    'skips', 'dots', 'spans', 'takes', 'types', 'untyped', 'tags', 'cnames', 'cprivates', 'statics', 'statements',
    'exportStatements', 'exporteds', 'docs', 'cdecls', 'modules', 'lists', 'qualifiers', 'callables', 'values', 'named',
    'cdocs', 'designates', 'macroCalls', 'aliases', 'unreached', 'shadowed', 'rewrites', 'parameters', 'typeParameters',
    'calls', 'numbers'];

/**
 * A Map or a Set over an index's sections, read by a key that starts with a file, alone or before a newline: each
 * section holds its part under the rest of the key, '' for the file alone.
 */
class Joined {
    constructor(sections, kind) {
        Object.assign(this, { sections, kind });
    }

    /**
     * The answer of `method`, `get` or `has`, for `key`, if any; undefined where its section holds none of the kind.
     */
    ask(method, key = '') {
        const end = key.indexOf('\n');
        const part = this.sections.get(end < 0 ? key : key.slice(0, end))?.[this.kind];

        return part?.[method](end < 0 ? '' : key.slice(end + 1));
    }

    get(key) {
        return this.ask('get', key);
    }

    has(key) {
        return this.ask('has', key) ?? false;
    }

    values() {
        return [...this].map(([, value]) => value);
    }

    /** Each key and its value, a Set's key twice, section by section. */
    *[Symbol.iterator]() {
        for (const [file, section] of this.sections) {
            for (const [rest, value] of section[this.kind]?.entries() ?? []) {
                yield [rest ? `${file}\n${rest}` : file, value];
            }
        }
    }
}

/**
 * Read the section of `file`, '' for the program's, from its `written` texts: `entry`, the file's lines, records, words
 * and calls made (parseIndex), undefined for a file without any, and the section's part of each Map and Set of JOINED
 * it has something in, under the rest of a Joined's key, and of parseIndex's other properties; `lines`, the file's for
 * linesIn, none for a header whose text is not the one the check read, and `isHeader`, true for a C header.
 *
 * @param textOf - textsRead's answer for the check.
 */
function parseSection(cwd, file, digest, written, textOf) {
    const { bytes, lines } = file ? textOf(file) : { bytes: [], lines: [] };
    // Whether they are those the check read, by the hash in each part's `section` line, which cove made of its text.
    const known = !file || written.every(part => part.slice(0, part.indexOf('\n')).endsWith(`\t${textHash(bytes)}`));
    // Without a digest no later index takes the section, and with it lines that may not be those the check read.
    const section = { file, digest: known ? digest : '', implements: [], impls: [], keywords: [], importable: [],
        wordDocs: new Map(), limits: new Map(), reaches: new Map(), paused: 0 };
    const entry = { lines: [], records: [], words: [], made: [] };
    const [entries, items] = [new Map(), new Map()];
    let paths = []; // by number: none, the section's own file, then those of its `path` lines
    let names = []; // the same as cove names them
    // Two parses that name a header differently give two types, so a type's key holds both the file and its name.
    const typeKey = (number, type) => `${paths[number]}\n${names[number]}\n${type}`;
    // A column as VS Code counts it: after a `/` where cove's count of bytes differs.
    const units = field => Number(field.slice(field.indexOf('/') + 1));
    const spot = (f, i) => (f[i] ? { line: f[i] - 1, character: units(f[i + 1] || '1') - 1 } : null);
    const here = f => ({ file, ...spot(f, 1) });
    const placeAt = (f, i) => (f[i] ? { file: paths[f[i]], ...spot(f, i + 1) } : null);
    const spanAt = (f, i) => (f[i] ? { from: spot(f, i), to: spot(f, i + 2) } : null);
    const own = place => `${place.line}\n${place.character}`;
    const range = f => ({ line: f[1] - 1, start: units(f[2]) - 1, end: units(f[2]) - 1 + Number(f[3]) });
    const push = (map, key, value) => (map.get(key) ?? map.set(key, []).get(key)).push(value);
    const set = (kind, key, value) => (section[kind] ??= new Map()).set(key, value);
    const add = (kind, key, value) => push(section[kind] ??= new Map(), key, value);
    const note = (kind, key) => (section[kind] ??= new Set()).add(key);
    const declared = f => ({ name: f[1], kind: f[2], ...(placeAt(f, 3) ?? { file: '', line: -1 }) });
    const reading = {
        member: f => add('members', `${names[1]}\n${f[1]}`, { name: f[2], kind: f[3],
            ...(placeAt(f, 4) ?? { file: '', line: -1 }), type: f[7] ?? '', rank: Number(f[8]), scoped: f[9] === '1',
            container: f[10] ?? '', applies: f[11] === '1', path: f[12] ?? '' }),
        shadowed: f => note('shadowed', `${names[1]}\n${f[1]}\n${paths[f[2]]}\n${f[3]}\n${placeKey(placeAt(f, 4))}`),
        export: f => add('exports', '', { ...declared(f), isStatic: f[6] === '1' }),
        import: f => add('imports', '', { ...declared(f), isStatic: f[6] === '1' }),
        cname: f => add('cnames', '', declared(f)),
        cprivate: f => add('cprivates', '', declared(f)),
        static: f => add('statics', own(here(f)), { name: f[3], kind: 'function', ...placeAt(f, 4), type: f[7],
            applies: f[8] === '1' }),
        scope: f => add('scopes', '', paths[f[1]]),
        passes: f => add('passes', '', paths[f[1]]),
        test: () => note('tests', ''),
        module: f => set('modules', '', f[1]),
        binding: f => add('bindings', '', { name: f[1], file: paths[f[2]] }),
        tag: f => add('tags', '', { keyword: f[1], name: f[2], ...placeAt(f, 3) }),
        partial: f => add('partial', '', here(f)),
        unused: f => add('unused', '', { ...spanAt(f, 1), message: f[5], title: f[6], removal: spanAt(f, 7),
            share: spanAt(f, 11) }),
        rewrite: f => add('rewrites', '', { from: Number(f[1]), to: Number(f[2]), ...parseFix(unescaped(f[3])) }),
        skip: f => add('skips', '', { first: f[1] - 1, last: f[2] - 1 }),
        block: f => {
            const [from, to] = [spot(f, 1), spot(f, 3)];
            add('blocks', '', { line: from.line, start: from.character, endLine: to.line, end: to.character,
                kind: f[5] });
        },
        implements: f => section.implements.push([here(f), placeAt(f, 3)]),
        impl: f => section.impls.push({ ...here(f), trait: placeAt(f, 3), type: placeAt(f, 6) }),
        alias: f => f[1] && f[7] === '1' && add('aliases', own(here(f)), { ...placeAt(f, 3), typedef: here(f) }),
        unreached: f => note('unreached', `${own(here(f))}\n${paths[f[3]]}\n${placeKey(placeAt(f, 4))}`),
        dot: f => add('dots', '', { ...spot(f, 1), type: typeKey(f[3] || 0, f[4]) }),
        argument: f => add('named', own(here(f)), { name: f[3], type: f[4] ?? '', ...placeAt(f, 5) }),
        call: f => {
            const signature = f[4] ?? '';
            const unitsOf = bytes => Buffer.from(signature).subarray(0, bytes).toString().length;
            add('calls', '', { ...here(f), signature,
                passes: f[3].split(',').map(number => (number === '-' ? null : Number(number))),
                ranges: (f[5] ?? '').split(',').filter(Boolean).map(each => each.split('-').map(unitsOf)) });
        },
        value: f => f[3] && add('values', own(spot(f, 4)), { ...here(f), value: f[6], reason: f[7] ?? '' }),
        importstmt: f => add('statements', '', { key: own(here(f)), start: spot(f, 1), pathStart: spot(f, 3),
            pathEnd: spot(f, 5), headEnd: spot(f, 7), end: spot(f, 9), path: f[11] ?? '', binding: f[12] ?? '',
            list: { at: spot(f, 13), text: f[15] ?? '' } }),
        exportstmt: f => add('exportStatements', '', { start: spot(f, 1), end: spot(f, 3), pathStart: spot(f, 5),
            pathEnd: spot(f, 7), path: f[9] ?? '' }),
        importentry: f => push(entries, own(here(f)), { start: spot(f, 3), end: spot(f, 5), name: f[7],
            removal: spanAt(f, 8) }),
        place: f => {
            const [key, marks] = [own(here(f)), f[3] ?? ''];
            marks.includes('c') && note('cdecls', key);
            marks.includes('f') && note('callables', key);
            marks.includes('q') && note('qualifiers', key);
            marks.includes('m') && set('macroCalls', key, f[15] ?? '');
            f[4] && set('types', key, placeAt(f, 4));
            f[7] && set('spans', key, { first: f[7] - 1, signature: f[9] - 1, last: f[11] - 1,
                start: spot(f, 7).character });
            (f[12] || f[13]) && set('takes', key, { parameters: Number(f[12]),
                typeParameters: f[13] ? f[13].split(',') : [] });
            f[14] && set('exporteds', key, f[14]);
            f[16] && set('untyped', key, f[16]);
            f[20] && set('designates', key, { use: here(f), target: placeAt(f, 17), name: f[20] });
        },
        doc: f => {
            const to = spot(f, 5);
            set('docs', own(here(f)) + (f[7] ? `\t${f[7]}` : ''), { ...spot(f, 3), endLine: to.line,
                end: to.character });
        },
        number: f => {
            const key = `${own(here(f))}\t${f[4] ?? ''}`;
            const known = section.numbers?.get(key);
            set('numbers', key, known === undefined || known === f[3] ? f[3] : null);
        },
        cdoc: f => {
            const to = spot(f, 7);
            set('cdocs', `${own(here(f))}\t${f[3]}`, { file: paths[f[4]], ...spot(f, 5), endLine: to.line,
                end: to.character, prototype: f[9] ?? '',
                hidden: f[10] ? f[10].split(',').map(range => range.split('-').map(line => line - 1)) : [] });
        },
        list: f => set('lists', own(here(f)), { open: spot(f, 3), close: spot(f, 5), receiver: f[7] === '1',
            comment: f[8] === '1' }),
        item: f => {
            const [list, number, at] = [here(f), Number(f[3]), spot(f, 9)];
            push(items, own(list), { number, start: spot(f, 4), end: spot(f, 6), effect: f[8] ?? '',
                name: at && { file, ...at } });
            at && set('parameters', own(at), { list, number });
        },
        typeparam: f => add('typeParameters', own(here(f)), { owner: placeAt(f, 3), name: placeAt(f, 6) }),
        word: f => entry.words.push({ ...range(f), key: f[4] }),
        made: f => entry.made.push({ role: 'use', ...range(f), kind: 'method', target: placeAt(f, 4), name: f[7],
            access: 'call', made: true }),
        header: () => (section.isHeader = true),
        importable: f => section.importable.push({ file: path.resolve(cwd, f[1]), name: f[2], test: f[3] === '1' }),
        reach: f => section.reaches.set(path.resolve(cwd, f[1]), { qualifier: f[2], offset: Number(f[3]),
            text: unescaped(f[4] ?? '') }),
        keyword: f => section.keywords.push(f[1]),
        limits: f => section.limits.set(f[1], f[2]),
        paused: f => (section.paused = Number(f[1])),
        worddoc: f => section.wordDocs.set(f[1], [...section.wordDocs.has(f[1]) ? [section.wordDocs.get(f[1])] : [],
            f[2] ?? ''].join('\n')),
    };

    for (const part of written) {
        paths = ['', file];
        names = ['', part.slice(1, part.indexOf('\n')).split('\t')[0]];

        // A copy, as V8 keeps the whole index alive for a part of it that a record holds.
        for (const f of Buffer.from(part).toString().split('\n').slice(1).map(row => row.split('\t'))) {
            if (ROLES.has(f[0])) {
                entry.records.push({ role: f[0], ...range(f), kind: f[4], target: placeAt(f, 5), detail: f[8] ?? '',
                    access: f[9] ?? '', container: f[10] ?? '' });
            } else if (f[0] === 'path') {
                paths.push(path.resolve(cwd, f[1]));
                names.push(f[1]);
            } else {
                reading[f[0]]?.(f);
            }
        }
    }

    if (entry.records.length || entry.words.length || entry.made.length) {
        entry.lines = lines;
        section.entry = entry;
    }

    section.lines = section.entry || known ? lines : [];

    const byStart = (a, b) => a.start.line - b.start.line || a.start.character - b.start.character;
    section.blocks?.get('').sort((a, b) => a.line - b.line || a.start - b.start);
    section.typeParameters?.forEach((list, key) => list.sort((a, b) =>
        (placeKey(b.name) === `${file}\n${key}`) - (placeKey(a.name) === `${file}\n${key}`)));
    section.values?.forEach(list => list.sort((a, b) => a.line - b.line || a.character - b.character));
    section.lists?.forEach((list, key) => (list.items = (items.get(key) ?? []).sort((a, b) => a.number - b.number)));
    section.statements?.get('').sort(byStart)
        .forEach(statement => (statement.entries = (entries.get(statement.key) ?? []).sort(byStart)));

    // A body's name, and its impl, which tells two impls' functions of one name apart: that of the `top` record there.
    for (const body of section.partial?.get('') ?? []) {
        body.name = /^\w*/.exec(lines[body.line]?.slice(body.character) ?? '')[0];
        body.container = entry.records.find(r => r.role === 'top' && r.line === body.line &&
            r.start === body.character)?.container ?? '';
    }

    return section;
}

/**
 * Relate the text a check read to a document's lines now, so that edits in several places leave the lines between them
 * their records: the equal lines at the start and at the end, then each line written once in both ranges between
 * (writtenOnce), and the ranges around those in the same way. An edited line has none until the next index, nor has a
 * line repeated in its range, such as a `}`, that no related line leads to. A `\r` that ends a line does not count: VS
 * Code gives a document one line end, also where its file mixes them.
 *
 * @returns `toCurrent` and `toSaved`, which give -1 for such a line; the lines they relate have the same text and come
 * in the same order in both.
 */
function lineMapping(saved, current) {
    const bare = line => (line.endsWith('\r') ? line.slice(0, -1) : line);
    const [before, after] = [saved, current].map(lines => lines.map(bare));
    const now = new Int32Array(saved.length).fill(-1); // each saved line's line in the document
    const then = new Int32Array(current.length).fill(-1); // each line of the document's saved line

    // Relates the saved lines from `from` up to `end` to the document's from `to` up to `toEnd`.
    const relate = (from, to, end, toEnd, depth) => {
        for (; from < end && to < toEnd && before[from] === after[to]; from++, to++) {
            [now[from], then[to]] = [to, from];
        }

        for (; from < end && to < toEnd && before[end - 1] === after[toEnd - 1]; end--, toEnd--) {
            [now[end - 1], then[toEnd - 1]] = [toEnd - 1, end - 1];
        }

        const pairs = depth < MAX_RANGE_DEPTH ? writtenOnce(before.slice(from, end), after.slice(to, toEnd)) : [];

        // Each range after the first starts with its pair, which the first loop relates with the equal lines below it.
        for (const [n, [line, at]] of pairs.length ? [[0, 0], ...pairs].entries() : []) {
            const [next, nextAt] = pairs[n] ?? [end - from, toEnd - to];
            relate(from + line, to + at, from + next, to + nextAt, depth + 1);
        }
    };

    relate(0, 0, saved.length, current.length, 0);

    return { toCurrent: line => now[line] ?? -1, toSaved: line => then[line] ?? -1 };
}

/**
 * The lines written once in each of two texts, as pairs of their line numbers, without those that moved past others:
 * the most pairs whose numbers rise in both (patience diff).
 */
function writtenOnce(saved, current) {
    const numbers = lines => {
        const found = new Map(); // a line -> its number, -1 for one written twice
        lines.forEach((line, n) => found.set(line, found.has(line) ? -1 : n));

        return found;
    };

    const places = numbers(current);
    const last = []; // by length less one, the last pair of the run of rising pairs that long that ends first

    for (const [text, line] of numbers(saved)) {
        const at = places.get(text) ?? -1;

        if (line >= 0 && at >= 0) {
            let [length, longest] = [0, last.length]; // of the longest run this pair can follow, by halving

            while (length < longest) {
                const middle = (length + longest) >> 1;
                [length, longest] = last[middle].at < at ? [middle + 1, longest] : [length, middle];
            }

            last[length] = { line, at, before: last[length - 1] };
        }
    }

    const pairs = [];

    for (let pair = last.at(-1); pair; pair = pair.before) {
        pairs.push([pair.line, pair.at]);
    }

    return pairs.reverse();
}

/**
 * The lines of the declaration whose name is at `target`, `{ first, signature, last }` from 0, from its `span` line;
 * its name's line alone when it has none, as a label or a type parameter.
 */
function spanOf(index, target) {
    return index.spans.get(placeKey(target)) ?? { first: target.line, signature: target.line, last: target.line };
}

/**
 * A declaration's lines as hover shows them, from line `first` to `last`, up to MAX_DECLARATION_LINES; each without
 * the first line's indentation, the last cut where `doc`, its doc comment's range (parseIndex's `docs`), starts on it
 * and without a `{` at its end. Comments inside the lines are shown as written. For no lines (linesIn), it says so.
 */
function declarationOf(lines, first, last = first, doc = undefined) {
    if (lines.length === 0) {
        return "/* cannot tell: the text the check read may not be the one in the declaration's file */";
    }

    const indent = /^\s*/.exec(lines[first] ?? '')[0].length;
    const shown = lines.slice(first, Math.min(last, first + MAX_DECLARATION_LINES - 1) + 1)
        .map((code, n) => (doc?.line === first + n ? code.slice(0, doc.character) : code))
        .map(code => code.slice(Math.min(indent, /^\s*/.exec(code)[0].length)));

    return shown.map(code => code.trimEnd()).join('\n').replace(/\s*\{$/, '');
}

/**
 * The lines of a doc comment of `lines` at `doc`, its range (parseIndex's `docs`), none for no range: each its `text`,
 * without its marker and the space after it but with its indentation, its `line` in `lines` and the `language` of the
 * fence it is inside, '' for a fence that names none, undefined outside one and on its own two lines: from a line
 * starting with three backticks to the next line of three alone, or to the end of its comment, a line starting with the
 * closing marker, or the next comment's start, so that in a range of several comments one left open does not reach the
 * next. A doc statement's lines for other names (`hidden` of its `cdocs`) are left out.
 */
function commentLines(lines, doc) {
    if (!doc || lines.length === 0) { // no lines where they cannot be told (linesIn)
        return [];
    }

    const text = lines.slice(doc.line, doc.endLine + 1);
    text[text.length - 1] = text.at(-1).slice(0, doc.end);
    text[0] = text[0].slice(doc.character);
    let fence; // the language of the fence the line is in

    return text.map((line, n) => {
        fence = /^\s*(?:\/\*|\*+\/)/.test(line) ? undefined : fence;

        const bare = line.trimEnd().replace(MARKERS, '').trimEnd();
        const trimmed = bare.trim();
        const language = trimmed === '```' ? undefined : fence;
        const opened = fence === undefined ? /^```\s*(\S*)/.exec(trimmed)?.[1] : undefined;
        fence = language ?? opened;

        return { text: bare, language, line: doc.line + n };
    }).filter(({ line }) => !doc.hidden?.some(([from, to]) => from <= line && line <= to));
}

/**
 * The text of a doc comment of `lines` at `doc` (commentLines), each line without its indentation but one inside a
 * fence, so that code keeps its own; '' for none. A `Cost:` label line outside a fence ends with two spaces, Markdown's
 * hard line break, so hover shows the label on its own line.
 */
function docOf(lines, doc) {
    return commentLines(lines, doc).map(({ text, language }) => (language === undefined
        ? text.trim().replace(/^Cost:$/, 'Cost:  ') : text)).join('\n').trim();
}

/** The record declaring what is at `place`, a target, or undefined. */
function declaredAt(index, place) {
    return index.get(place.file)?.records.find(r => r.role !== 'use' && r.line === place.line &&
        r.start === place.character);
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

/** What `m::name` reaches from `file`, `module` being `m`'s file, by name (exportsOf), statics only in a test file. */
function reachedFrom(index, file, module, done = new Map()) {
    return new Map([...exportsOf(index, module, done)].filter(([, e]) => !e.isStatic || index.tests.has(file)));
}

/** The names of `file`'s own declarations among those it binds without a qualifier: its export lines declared in it. */
function ownNames(index, file, done = new Map()) {
    return [...exportsOf(index, file, done).values()].filter(e => e.file === file);
}

/**
 * How `file` writes the Cove declaration at `place` before `::`, at its top level (spec 2.5): by a name it binds
 * without a qualifier, its own declaration's (its export lines declared in `file`) or one its imports bind (its
 * `import` lines), unless one of its module names is that name, which wins before `::`; else as `m::name` for the
 * first of its module names `m` (its `binding` lines) whose `m::` reaches it (exportsOf), a static one only from a test
 * file (reachedFrom); undefined when it can write it neither way.
 */
function nameBefore(index, file, place) {
    const key = placeKey(place);
    const modules = index.bindings.get(file) ?? [];
    const bare = [...ownNames(index, file), ...index.imports.get(file) ?? []]
        .find(e => placeKey(e) === key && !modules.some(m => m.name === e.name));
    const reached = m => [...reachedFrom(index, file, m.file).values()].find(e => placeKey(e) === key);
    const through = modules.find(reached);

    return bare?.name ?? (through && `${through.name}::${reached(through).name}`);
}

/**
 * The keys that may tell what a record or an item of a C declaration names from what else its place declares, its name
 * in its name space of C (C23 6.2.3): a member after its struct's or union's name, its `container`, a tag after its
 * keyword, any other name as it is.
 */
function cKeys({ name, kind, container }) {
    return kind === 'property' ? [`${container}.${name}`]
        : kind === 'struct' ? [`struct ${name}`, `union ${name}`] : kind === 'enum' ? [`enum ${name}`] : [name];
}

/** The entry of `named`, a record or an item, at its place `place` in `map`, by its cKeys; undefined for none. */
function cEntry(map, place, named) {
    return cKeys(named).map(key => map.get(`${placeKey(place)}\t${key}`)).find(Boolean);
}

/** The `cdoc` line of the C declaration at `place` that documents what `named` names (spec 2.8); undefined for none. */
function cdocOf(index, place, named) {
    return cEntry(index.cdocs, place, named);
}

/** The range of the doc comment of the declaration `named` at `place`, its `doc` line's; undefined for none. */
function docRangeOf(index, place, named) {
    return index.docs.get(placeKey(place)) ?? cEntry(index.docs, place, named);
}

/**
 * The declaration of the function that `cdoc`, a cdocOf answer, documents, `{ label, ranges, items }`: each parameter
 * with the name of the `Parameters:` item at its position, its `[start, end]` in `label`, and the items. Null for no
 * function, and where the items are not one per parameter, as where functions with other parameters share the comment.
 */
function documentedSignature(cdoc, linesOf) {
    if (!cdoc?.prototype) {
        return null;
    }

    const parts = cdoc.prototype.split(/[{}]/); // the parameters at the odd positions
    const items = docItems(commentLines(linesOf(cdoc.file), cdoc), 'Parameters:');
    const ranges = [];
    let label = '';

    if (parts.length !== 2 * items.length + 1 ||
        items.some(({ name }, n) => (name === '`...`') !== (parts[2 * n + 1] === '...'))) {
        return null;
    }

    for (const [n, part] of parts.entries()) {
        const from = label.length; // a function gives the replacement, in which `$` has no meaning
        label += n % 2 ? part.replace('@', () => items[(n - 1) / 2].name.slice(1, -1)) : part;
        ranges.push([from, label.length]);
    }

    return { label, ranges: ranges.filter((_, n) => n % 2), items };
}

/** The size and limits of the number type `type` as hover shows them, or '' where the index has none. */
function limitsText(index, type) {
    return index.limits.has(type) ? `\`${type}\`: ${index.limits.get(type)}` : '';
}

/** limitsText of the number type that the keyword or typedef at `place` names, by `name` where C declares it. */
function limitsOf(index, place, name) {
    const key = placeKey(place);

    return limitsText(index, index.numbers.get(`${key}\t${index.cdecls.has(key) ? name : ''}`));
}

/** The place of the trait's function that the impl's function at `place` defines, or undefined. */
function traitOf(index, place) {
    return index.implements.find(([impl]) => placeKey(impl) === placeKey(place))?.[1];
}

/** The ranges, each with its `file`, of the whole doc comments docTextOf shows for `place`, in order, not of items. */
function docsAt(index, place, named) {
    const rangeAt = at => at && index.docs.has(placeKey(at)) && { file: at.file, ...index.docs.get(placeKey(at)) };
    const items = index.parameters.has(placeKey(place)) || index.typeParameters.has(placeKey(place));

    const own = cdocOf(index, place, named) ?? docRangeOf(index, place, named);

    return items ? [] : [own && { file: place.file, ...own }, rangeAt(traitOf(index, place))].filter(Boolean);
}

/**
 * The text hover and completion show for the declaration at `place`, a target: its doc comment (docOf), or for a C
 * declaration that a doc statement documents (spec 2.8), that statement's comment (cdocOf); for a function of a trait
 * impl, then a line "From `<trait>::<name>`:" and the trait function's doc comment, when it has one (its `implements`
 * pair); for a function's parameter, its item in each of the two instead of the whole comments (parameterDoc); for a
 * type parameter, its item in each doc comment that describes it (typeParameterDoc); for a struct, union or enum of a
 * Cove file, then the list of its members (memberList); for a typedef of a Cove file's top level, then its lists
 * (typedefLists).
 *
 * @param linesOf - gives a file's lines.
 * @param named - the use or the item, `{ name, kind, container }`, its name as spelled, which with its kind and
 * container tells apart the C declarations one place declares.
 * @param file - the file whose hover or completion asks.
 */
function docTextOf(index, place, linesOf, named, file) {
    const cdoc = cdocOf(index, place, named);
    const own = cdoc ? docOf(linesOf(cdoc.file), cdoc)
        : docOf(linesOf(place.file), docRangeOf(index, place, named));
    const parameter = index.parameters.get(placeKey(place));
    const of = parameter?.list ?? place;
    const trait = traitOf(index, of);
    const textAt = at => (parameter ? parameterDoc(index, at, parameter.number, linesOf)
        : docOf(linesOf(at.file), index.docs.get(placeKey(at))));
    const item = parameter ? textAt(of) : '';
    const inherited = trait ? textAt(trait) : '';
    const from = inherited && fromLine(index, trait, linesOf) + inherited;

    return [own, item, from, typeParameterDoc(index, place, linesOf), memberList(index, place, linesOf),
        typedefLists(index, place, linesOf, file)].filter(Boolean).join('\n\n');
}

/** The line that names the declaration at `place` before a text of its doc comment, and the blank line after it. */
function fromLine(index, place, linesOf) {
    const path = [declaredAt(index, place)?.container, declaredName(index, place, linesOf)].filter(Boolean);

    return `From \`${path.join('::')}\`:\n\n`;
}

/**
 * The items of the type parameter at `place`, a target, in the doc comments that describe it (parseIndex's
 * `typeParameters`), another declaration's after a line that names it; '' for none and for anything else.
 */
function typeParameterDoc(index, place, linesOf) {
    return (index.typeParameters.get(placeKey(place)) ?? []).map(({ owner, name }) => {
        const comment = commentLines(linesOf(owner.file), index.docs.get(placeKey(owner)));
        const item = docItem(comment, 'Type parameters:', declaredName(index, name, linesOf));

        return item && placeKey(name) !== placeKey(place) ? fromLine(index, owner, linesOf) + item : item;
    }).filter(Boolean).join('\n\n');
}

/** The name declared at `place`, a target, as its file writes it; '' for none. */
function declaredName(index, place, linesOf) {
    const record = declaredAt(index, place);

    return record ? linesOf(place.file)[record.line].slice(record.start, record.end) : '';
}

/**
 * The item of parameter `number`, from 0, of the function whose name is at `place`, in that function's doc comment;
 * '' for a parameter without a name or an item.
 */
function parameterDoc(index, place, number, linesOf) {
    const at = index.lists.get(placeKey(place))?.items[number]?.name;
    const comment = commentLines(linesOf(place.file), index.docs.get(placeKey(place)));

    return at ? docItem(comment, 'Parameters:', declaredName(index, at, linesOf)) : '';
}

/** The item of `name` or `...name` under `label` in `comment`, a doc comment's lines (docItems); '' for none. */
function docItem(comment, label, name) {
    return docItems(comment, label).find(each => [`\`${name}\``, `\`...${name}\``].includes(each.name))?.item ?? '';
}

/**
 * The items under `label`, a line such as `Parameters:`, in `comment`, a doc comment's lines (commentLines), one per
 * name in order, `{ name, item }`: `name` in its backticks, one of the names before the item's `:`, and `item` the item
 * as written but for its `- ` and the indentation that goes with it. None for a section not laid out as
 * docs/conventions.md (Doc comments) says: a paragraph of the label line and, directly below it, items whose further
 * lines are indented.
 */
function docItems(comment, label) {
    const starts = ({ text, language }, n) => language === undefined && text === label && !comment[n - 1]?.text;
    const from = comment.findIndex(starts) + 1;
    // Up to a blank line, but for one inside the list, which the layout does not have.
    const section = comment.slice(from).map(({ text }) => text).join('\n').trimEnd().split(/\n\n(?!\n*(?: |- ))/)[0];
    const labels = item => /^`[^`]+`(?:, `[^`]+`)*(?=:)/.exec(item)?.[0].split(', ') ?? [];
    const items = from && /^- .*(?:\n(?:- |  ).*)*$/.test(section) ? section.slice(2).split('\n- ') : [];

    return items.flatMap(item => labels(item).map(name => ({ name, item: item.replace(/\n {2}/g, '\n') })));
}

/**
 * The list a struct, union or enum of a Cove file, or a typedef of an anonymous one, shows after its doc comment,
 * generated from its members' records, those whose container is its name, in their order, those whose name starts with
 * `_` left out: "Fields:" and each field's declaration as its line writes it, up to its `;`, or its name and type where
 * its `;` is on another line; or "Values:" and each enumerator with its value, or why Cove cannot tell it (its `value`
 * line). Each item ends with the member's doc comment on one line. '' for anything else, or a type with no listed
 * member.
 */
function memberList(index, place, linesOf) {
    const type = declaredAt(index, place);

    if (!type || index.cdecls.has(placeKey(place)) || !['struct', 'enum', 'type'].includes(type.kind)) {
        return '';
    }

    const lines = linesOf(place.file);
    const nameAt = at => /^\w*/.exec(lines[at.line]?.slice(at.character) ?? '')[0];
    const doc = at => docOf(lines, index.docs.get(placeKey(at))).replace(/\n/g, ' ');
    // A field's declaration from its first token to its `;`, or its name and type.
    const field = at => {
        const span = spanOf(index, at);
        const text = span.first === at.line ? lines[at.line].slice(span.start) : '';

        return text.includes(';') ? `\`${text.split(';')[0]}\`` : `\`${nameAt(at)}\` (\`${at.detail}\`)`;
    };
    const value = at => `\`${nameAt(at)}\`${at.value === '-' ? ` (value unknown: ${at.reason})` : ` = ${at.value}`}`;
    const { first, last } = spanOf(index, place);
    const members = type.kind === 'enum' ? index.values.get(placeKey(place)) ?? []
        : index.get(place.file).records.filter(r => r.role === 'decl' && r.kind === 'property' &&
            r.container === nameAt(place) && r.line >= first && r.line <= last)
            .map(r => ({ file: place.file, line: r.line, character: r.start, detail: r.detail }));
    const item = at => {
        const comment = doc(at);

        return `- ${type.kind === 'enum' ? value(at) : field(at)}${comment ? `: ${comment}` : ''}`;
    };
    const items = members.filter(at => !nameAt(at).startsWith('_')).map(item);

    return items.length ? [type.kind === 'enum' ? 'Values:' : 'Fields:', ...items].join('\n') : '';
}

/**
 * The lists a typedef of a Cove file's top level shows after its doc comment, generated from the index: for a vector,
 * how its lanes are named and what its operators do (spec 7.11), and for a matrix, its columns and operators (spec
 * 7.17), told from the type its `top` record's detail spells as cove's messages do, `float<4>` or `float<3,4>`; then
 * `Impls in scope:`, each impl that names its type through it and applies to it (its `alias` lines) whose functions
 * `file` can call (its `scope` lines, spec 3.5), its head as written with its module, and each function as `file` calls
 * it: a method as `.name` and a static function as `T::name`, `T` the typedef as `file` writes it before `::`
 * (nameBefore); one that an `unreached` line names for `file` by its trait, written so too, as `Tr::name(p)` or
 * `T::Tr::name`; one `file` can write no call of, or whose name starts with `_`, left out, and an impl with none left
 * not listed; in the order of their files and lines. '' for anything else, or a typedef with neither list.
 *
 * @param file - the file whose hover or completion asks.
 */
function typedefLists(index, place, linesOf, file) {
    const typedef = declaredAt(index, place);

    if (typedef?.role !== 'top' || typedef.kind !== 'type') {
        return '';
    }

    const [, lane, count, rows] = /^([a-z ]+)<(\d+)(?:,(\d+))?>$/.exec(typedef.detail) ?? [];
    const indexes = `\`[0]\` to \`[${count - 1}]\``;
    const letters = [...'xyzw'].slice(0, Number(count));
    const lanes = Number(count) <= 4 ? `- ${letters.map(l => `\`.${l}\``).join(', ')}, or ${indexes}; a swizzle ` +
        `such as \`.${[...letters].reverse().join('')}\` names 1 to 4 of them (spec 7.11)`
        : `- ${indexes}; no swizzles past 4 lanes (spec 7.11)`;
    const shape = rows ? [`Matrix of ${count} \`${lane}<${rows}>\` columns:`,
        `- ${indexes}, each a vector, \`[c][r]\` an element (spec 7.17)`, '- `*` with a matrix or a vector is the ' +
        'product; `+` and `-` with a matrix, `+`, `-`, `*`, `/` with a scalar, and unary `-`, `+` act per element']
        : lane ? [`Vector of ${count} \`${lane}\` lanes:`, lanes, '- operators act lane by lane, `<`, `<=`, `>` and ' +
        "`>=` giving a lane mask and `==`, `!=` one `bool`; `&&`, `||` and `!` keep C's rules"] : [];
    const name = nameBefore(index, file, place); // the typedef as `file` writes it before `::`
    const scope = index.scopes.get(file) ?? [];
    const groups = new Map(); // each impl's head, its `alias` place -> its functions as called
    const byPlace = (a, b) => a.file.localeCompare(b.file) || a.line - b.line || a.character - b.character;
    let head; // the head of the impl of the functions that follow, its `alias` line first by place
    let trait; // that impl's trait as `file` writes it before `::`; null or undefined for none

    for (const at of [...(index.aliases.get(placeKey(place)) ?? [])].sort(byPlace)) {
        const record = scope.includes(at.file) ? declaredAt(index, at) : undefined;
        const called = record && linesOf(at.file)[record.line].slice(record.start, record.end);
        const impl = index.impls.find(i => placeKey(i) === placeKey(at));
        head = impl ? at : head;
        trait = impl ? impl.trait && nameBefore(index, file, impl.trait) : trait;
        const reached = !index.unreached.has(`${placeKey(place)}\n${file}\n${placeKey(at)}`);
        const call = record?.kind === 'method' ? (reached ? `.${called}` : trait && `${trait}::${called}(p)`)
            : name && (reached ? `${name}::${called}` : trait && `${name}::${trait}::${called}`);

        if (['method', 'function'].includes(record?.kind) && !called.startsWith('_') && call) {
            (groups.get(head) ?? groups.set(head, []).get(head)).push(`\`${call}\``);
        }
    }

    const impls = [...groups].map(([at, names]) => `- \`${declarationOf(linesOf(at.file), spanOf(index, at).first,
        spanOf(index, at).signature)}\`, \`${index.modules.get(at.file)}\`: ${names.join(', ')}`);

    return [shape.join('\n'), impls.length ? ['Impls in scope:', ...impls].join('\n') : ''].filter(Boolean)
        .join('\n\n');
}

module.exports = { registerIndex, parseIndex, lineMapping, declarationOf, docOf, docTextOf, spanOf, entryOf, related,
    currentPlaces, placeKey, indexes, OUTLINE, recordAt, locationOf, recordsOf, currentLines, ready, isExact, linesIn,
    exportsOf, reachedFrom, ownNames, declaredAt, commentLines, cdocOf, docRangeOf, namedBy, documentedSignature,
    limitsText, limitsOf, comparing };
