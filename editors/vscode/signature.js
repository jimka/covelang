// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Change Signature (docs/editors/refactoring.md, Changing a signature): one input box holds a function's parameter
// list, matched by name to the old one; the parameter lists of the declarations of its group and the argument lists of
// every call the indexes record, with their items, receivers and effects from the index's `list` and `item` lines, are
// rewritten, inner calls first, once a check of the changed text finds no new error; places it cannot update are listed
// in one dialog first.
'use strict';

const path = require('path');
const vscode = require('vscode');
const { targetsOf, checkTarget, checkWith, unescaped } = require('./check');
const { recordAt, related, currentPlaces, placeKey, currentLines, recordsOf } = require('./index');
const { CALLABLE } = require('./navigation');
const { NOT_CURRENT, isLocal, nameError, currentIndexes, reportUnsearched, checkedEdit, textOf, placeAt,
    within } = require('./refactor');
const { preprocessorWords } = require('./rename');

/** An identifier as cove's lexer reads one, unanchored. */
const WORD = '[A-Za-z_\\u{80}-\\u{10FFFF}][\\w\\u{80}-\\u{10FFFF}]*';

/** The blanks and comments a text starts with. */
const GAP = /^(?:\s|\/\*[\s\S]*?\*\/|\/\/[^\n]*)*/;

/** A named argument's `.name =` at an argument's start, after its blanks and comments (spec 7.16). */
const NAMED = new RegExp(`${GAP.source}\\.\\s*${WORD}\\s*=`, 'u');

/** What the input box says under its value. */
const PROMPT = "Reorder or remove parameters, change a type, or add one as 'type name = value', the value every call " +
    'passes. self is not listed; rename a parameter with F2.';

/** The dialog's line for each kind of place to look at, after the place. */
const NOTES = { preprocessor: 'a preprocessor line, which cove does not read',
    pointer: 'a use that is not a call, such as a function pointer or a mock',
    exported: 'exported to C with [[export]], so C callers keep the old parameters' };

/** What the dialog says of a removed argument, by its effect (the index's `item` lines). */
const EFFECT_NOTES = { effect: 'which may have side effects',
    macro: 'which holds a macro whose effects cove cannot tell, so it may have side effects' };

/** The end of the refusal of a list that joining on one line would make a comment of. */
const COMMENTED = 'holds a // comment; change it by hand.';

/** The dialog's button. */
const CONFIRM = 'Change Signature';

/**
 * Register the command `cove.changeSignature` and the code action that offers it on a function or method name.
 *
 * @param context - the extension's context.
 * @param store - index.js's store.
 * @param checkNow - check.js's, which checks a target at once.
 */
function registerChangeSignature(context, store, checkNow) {
    context.subscriptions.push(
        vscode.commands.registerCommand('cove.changeSignature', position => changeSignature(store, checkNow, position)),
        vscode.languages.registerCodeActionsProvider({ language: 'cove', scheme: 'file' },
            { provideCodeActions: (document, range) => actionsAt(document, range.start) },
            { providedCodeActionKinds: [vscode.CodeActionKind.RefactorRewrite] }));
}

/** The code action at a position: one, when its record is a function or method declared in the project, else none. */
function actionsAt(document, position) {
    const found = recordAt(document, position);
    const target = found?.record.target;

    if (!target || !CALLABLE.has(found.record.kind) || !isLocal(target.file, checkTarget(document.uri.fsPath))) {
        return [];
    }

    const name = found.entry.lines[found.record.line].slice(found.record.start, found.record.end);
    const action = new vscode.CodeAction(`Change signature of '${name}'…`, vscode.CodeActionKind.RefactorRewrite);
    action.command = { command: 'cove.changeSignature', title: action.title, arguments: [position] };

    return [action];
}

/**
 * The command: the box, then the edits, checked by cove and confirmed in the dialog when it has places to look at,
 * applied to the open documents unsaved; a refusal shown as an error.
 *
 * @param position - where the code action was, else the active editor's cursor.
 */
async function changeSignature(store, checkNow, position) {
    const editor = vscode.window.activeTextEditor;

    try {
        const targets = targetsOf(editor.document.uri.fsPath);
        const indexes = await currentIndexes(store, checkNow, targets);
        const plan = planChange(editor.document, position ?? editor.selection.active, targets, indexes);
        const shown = plan.shown.join(', ');
        const old = await readParameters(targets[0], shown);

        if (old.error || old.items.some(item => item.value !== undefined)) {
            throw new Error(old.error || `'${plan.name}' has default arguments; change its signature by hand.`);
        }

        // The box asks about each text as it is typed, and its answer is the last one's.
        const read = new Map();
        const parse = async text => {
            const list = read.get(text) ?? read.set(text, readParameters(targets[0], text)).get(text);

            return matchParameters(await list, old, plan.name, plan.keywords);
        };
        const value = await vscode.window.showInputBox({ title: `Change Signature of '${plan.name}'`, prompt: PROMPT,
            value: shown, validateInput: async text => (await parse(text)).error });
        const { change, error } = value === undefined ? { change: null } : await parse(value);

        if (error) {
            throw new Error(error);
        }

        if (!change || change.every((e, k) => e.old === k && !e.changed) && change.length === plan.fixed) {
            return;
        }

        const { edits, notes } = signatureEdits(plan, change);
        const question = `Change the parameters of '${plan.name}'? Check these places:`;
        const confirm = async () => notes.length === 0 || await vscode.window.showWarningMessage(question,
            { modal: true, detail: notes.join('\n') }, CONFIRM) === CONFIRM;
        const edit = await checkedEdit(targets, indexes, edits, { preview: true, confirm });

        if (edit) {
            await vscode.workspace.applyEdit(edit);
            reportUnsearched(indexes, targets[0]);
        }
    } catch (failure) {
        vscode.window.showErrorMessage(failure.message);
    }
}

/**
 * Read a parameter list as cove's parser does (docs/build/editor-index.md, The extract query).
 *
 * @param target - a target of the project, whose directory cove runs in.
 * @returns a promise of `{ items, variadic, error }`: per fixed parameter `{ before, name, after, value }`, its text
 * around its name, '' for none, and after its `=`, undefined for none; the text of the variable arguments, undefined
 * for none; and why `text` is no parameter list, '' when it is one.
 */
async function readParameters(target, text) {
    const run = await checkWith({ ...target, args: ['check', '--extract', `parameters:${text}`] }, new Map());
    const lines = run.stdout.split('\n').filter(Boolean).map(line => line.split('\t').map(unescaped));
    const field = kind => lines.find(line => line[0] === kind)?.[1].trim();
    const items = lines.filter(line => line[0] === 'parameter')
        .map(([, before, name, after, value]) => ({ before: before.trimStart(), name, after: after.trimEnd(),
            value: value?.trim() }));

    // Status 2 is a command line cove rejects, which only a cove older than this extension does.
    const failure = run.status === 2 ? 'cove is older than this extension' : run.stderr.split('\n')[0];

    return { items, variadic: field('variadic'), error: field('refuse') ?? failure };
}

/** A parameter's text without its default. */
function textOfParameter({ before, name, after }) {
    return `${before}${name}${after}`.trim();
}

/**
 * Compare the parameters of the input box with the old ones: each is kept when its name is an old one's, with a new
 * type when its text differs but for blanks, else new with its value; variable arguments stay last.
 *
 * @param read - the box's (readParameters).
 * @param old - the first declaration's.
 * @param name - the function's name, for messages.
 * @returns `{ change, error }`: per new fixed parameter readParameters' item with `old`, its old position, undefined for
 * a new one, and `changed`; `error` the first problem, '' when there is none.
 */
function matchParameters(read, old, name, keywords) {
    const blankless = item => textOfParameter(item).replace(/\s+/g, '');
    const seen = new Set();

    if (read.error || read.variadic !== old.variadic) {
        return { change: [], error: read.error || 'Variable arguments cannot be added, removed or moved.' };
    }

    const change = read.items.map(item => {
        const k = old.items.findIndex(each => each.name === item.name);

        return { ...item, old: k < 0 ? undefined : k, changed: k >= 0 && blankless(item) !== blankless(old.items[k]) };
    });

    const problem = item => {
        const typed = textOfParameter(item);
        const [added, twice] = [item.old === undefined, seen.has(item.name)];
        seen.add(item.name);

        return !item.name ? `'${typed}' has no name.` : [
            [!added && item.value !== undefined, `'${item.name}' is a parameter already: only a new one takes '= value'.`],
            [added && item.value === undefined, `'${typed}' is not a parameter of '${name}': a new one needs the value ` +
                `calls pass, as '${typed} = 0'; to rename one, use Rename Symbol (F2).`],
            [item.value === '', `'${typed}' needs a value after '='.`],
            [twice, `'${item.name}' appears twice.`],
            [added, nameError(item.name, keywords)],
        ].find(([found, message]) => found && message)?.[1];
    };

    return { change, error: change.map(problem).find(Boolean) ?? '' };
}

/**
 * What changing the signature of the function at the position changes, from indexes that read the files as they are.
 *
 * @param targets - the document's targets, from targetsOf.
 * @param indexes - their indexes, current (currentIndexes).
 * @returns `{ targets, indexes, name, shown, fixed, keywords, declarations, uses, fileOf, at }`: the declaration's
 * name, the parameters of the group's first declaration, how many are not variable arguments, the index's keywords,
 * the records of the group in project files the indexes hold, each with its `file`, `line` now and `list` (listOf), a
 * file's `{ text, starts }`, its text now and the offset of each line, and a place as messages write it: the file
 * relative to the first target's directory, line and column from 1.
 * @throws Error - the refusal, when the function's signature cannot change.
 */
function planChange(document, position, targets, indexes) {
    const { index, record, now, group } = functionAt(document, position, targets);
    const at = (file, line, character) => `${path.relative(targets[0].cwd, file)}:${line + 1}:${character + 1}`;
    const files = new Map(); // file -> { text, starts }
    const fileOf = file => files.get(file) ?? files.set(file, textOf(file)).get(file);
    const held = file => isLocal(file, targets[0]) && indexes.some(each => each.has(file));
    const records = recordsOf(index, record.target, now).filter(m => held(m.file)).map(m => ({ ...m,
        line: m.location.range.start.line, list: listOf(m, fileOf(m.file)) }));
    const declarations = records.filter(m => m.record.role !== 'use');
    const first = declarations.find(m => placeKey({ ...m, character: m.record.start }) === group[0]);
    const name = currentLines(first.file)[first.line].slice(first.record.start, first.record.end);
    const shown = first.list?.items.map(item => item.text) ?? [];
    const keywords = indexes[0].keywords;
    const missing = declarations.find(m => !m.list);
    const unnamed = (first.list?.items ?? []).findIndex(item => !item.text.startsWith('...') && !item.param);
    const refusal = [
        [name === 'main' && first.record.kind === 'function' && !first.record.container,
            "'main' is the program's entry point."],
        [missing, `No parameter list follows '${name}' at ${missing && at(missing.file, missing.line,
            missing.record.start)}.`],
        [unnamed >= 0, `Parameter ${unnamed + 1} of '${name}' has no name; name it first.`],
        [first.list?.unsafe, `The list at ${at(first.file, first.line, first.record.start)} ${COMMENTED}`],
    ].find(([refused]) => refused);

    if (refusal) {
        throw new Error(refusal[1]);
    }

    return { targets, indexes, name, shown, fixed: shown.filter(text => !text.startsWith('...')).length, keywords,
        declarations, uses: records.filter(m => m.record.role === 'use'), fileOf, at };
}

/**
 * The project's function or method whose name is at the position.
 *
 * @returns recordAt's `index` and `record`, `now`, currentPlaces' function, and `group`, the place keys of the
 * record's target's group (related).
 * @throws Error - the refusal when the name is not one.
 */
function functionAt(document, position, targets) {
    const found = recordAt(document, position);

    if (!found) {
        throw new Error('Nothing cove indexed is here.');
    }

    const { index, entry, record } = found;
    const now = currentPlaces();
    const place = record.target && now(index, record.target);
    const group = place ? [...related(placeKey(place), now)] : [];
    const outside = group.map(key => key.split('\n')[0]).find(file => !isLocal(file, targets[0]));
    const spelled = entry.lines[record.line].slice(record.start, record.end);
    const refusal = [
        [!CALLABLE.has(record.kind) || !record.target, `'${spelled}' is not a function or method.`],
        [!place, NOT_CURRENT],
        [outside, `'${spelled}' is declared outside this project, in ${outside}.`],
    ].find(([refused]) => refused);

    if (refusal) {
        throw new Error(refusal[1]);
    }

    return { index, record, now, group };
}

/**
 * The list of a record of planChange's, from its index's `list` and `item` lines, with offsets into `file`'s text now:
 * `{ open, close, receiver, unsafe, items }`, the offsets of its `(` and `)`, whether its first item is a receiver
 * (`Tr::m(p)`) and whether a `//` comment is inside, and per item its `start` and `end`, after the `(` or `,` before
 * it and at the `,` or `)` after it, its trimmed `text` and its `offset`, its `effect` and, for a named parameter, its
 * name and the name's place, `param`, as the item line gives it; null when the index has none, as for a name that is
 * not called.
 *
 * @param m - a record of recordsOf's, of an index that read its file as it is now.
 */
function listOf(m, file) {
    const list = m.index.lists.get(placeKey({ file: m.file, line: m.record.line, character: m.record.start }));
    const offset = place => file.starts[place.line] + place.character;
    const records = m.index.get(m.file)?.records ?? [];
    const named = place => records.find(r => r.role === 'decl' && r.line === place.line && r.start === place.character);

    return list && { open: offset(list.open), close: offset(list.close), receiver: list.receiver, unsafe: list.comment,
        items: list.items.map(item => {
            const [start, end] = [offset(item.start), offset(item.end)];
            const slice = file.text.slice(start, end);
            const param = item.name && named(item.name);

            return { start, end, text: slice.trim(), offset: start + slice.length - slice.trimStart().length,
                effect: item.effect, param: param && { line: param.line, character: param.start,
                    name: file.text.slice(offset({ line: param.line, character: param.start }),
                        offset({ line: param.line, character: param.end })) } };
        }) };
}

/**
 * The edits of a change: the declarations' parameter lists and the calls' argument lists of each file, rewritten
 * inside out (rewriteFile), with the places to look at.
 *
 * @param plan - planChange's result.
 * @param change - matchParameters' `change`.
 * @returns `{ edits, notes }`: edits for checkedEdit, and the dialog's lines.
 * @throws Error - the refusal: a removed parameter still used, a call with another number of arguments, or a list to
 * rewrite that holds a `//` comment.
 */
function signatureEdits(plan, change) {
    const kept = new Set(change.map(e => e.old));
    const removed = [...Array(plan.fixed).keys()].filter(k => !kept.has(k));
    const notes = [];
    const byFile = new Map(); // file -> the lists to rewrite in it
    const add = (m, rewrite) => (byFile.get(m.file) ?? byFile.set(m.file, []).get(m.file)).push({ ...m.list, rewrite,
        at: plan.at(m.file, m.line, m.record.start) });

    for (const d of plan.declarations) {
        refuseUsed(plan, d, removed);
        add(d, declarationItems(plan, change, d));

        if (d.index.exporteds.has(placeKey({ file: d.file, line: d.record.line, character: d.record.start }))) {
            notes.push(`${plan.at(d.file, d.line, d.record.start)}: ${NOTES.exported}`);
        }
    }

    for (const u of plan.uses.filter(m => !importing(plan, m))) {
        if (!u.list) {
            notes.push(`${plan.at(u.file, u.line, u.record.start)}: ${NOTES.pointer}`);
        } else {
            add(u, callItems(plan, change, u, removed, notes));
        }
    }

    const local = plan.indexes.flatMap(index => [...index.keys()]).filter(file => isLocal(file, plan.targets[0]));
    const skips = file => plan.indexes.flatMap(index => index.skips?.get(file) ?? []);
    const words = [...new Set(local)]
        .flatMap(file => preprocessorWords(file, currentLines(file), plan.name, '', skips(file)))
        .map(w => `${plan.at(w.file, w.from.line, w.from.character)}: ${NOTES.preprocessor}`);

    return { edits: [...byFile].flatMap(([file, lists]) => rewriteFile(file, plan.fileOf(file), lists)),
        notes: [...words, ...notes] };
}

/**
 * Whether a use is in an import statement or an export line of its file, as the index's `importstmt` and `exportstmt`
 * lines place them.
 */
function importing(plan, m) {
    return within(m.index.statements.get(m.file), m.record) || within(m.index.exportStatements.get(m.file), m.record);
}

/**
 * Refuse a change that removes a parameter a declaration's body still uses.
 *
 * @param d - a declaration of planChange's.
 * @param removed - the old positions of the removed parameters.
 * @throws Error - naming the parameter and a use of it.
 */
function refuseUsed(plan, d, removed) {
    for (const { param } of removed.map(k => d.list.items[k])) {
        const key = param && placeKey({ file: d.file, line: param.line, character: param.character });
        const use = plan.indexes.flatMap(index => index.get(d.file)?.records ?? [])
            .find(r => r.role === 'use' && r.target && placeKey(r.target) === key);

        if (use) {
            throw new Error(`'${param.name}' is still used at ${plan.at(d.file, use.line, use.start)}; remove that ` +
                'use first.');
        }
    }
}

/**
 * A declaration's new parameters from its own: a kept one keeps its text unless the box changed it, when it takes the
 * box's text with its own name, which its `decl` record gives; a new one the box's text; the variable arguments stay
 * last.
 *
 * @param d - a declaration of planChange's, with its list.
 * @returns the function from the list's current item texts to its new ones.
 */
function declarationItems(plan, change, d) {
    return now => {
        const fixed = now.filter(text => !text.startsWith('...'));
        const own = k => d.list.items[k].param?.name ?? '';

        return [...change.map(e => (e.old === undefined ? textOfParameter(e)
            : e.changed ? textOfParameter({ ...e, name: own(e.old) }) : fixed[e.old])),
            ...now.slice(fixed.length)];
    };
}

/**
 * A call's new arguments: `self` for `Tr::m(p, …)`, then for each new parameter the argument at its old position or
 * its value, then the variable arguments. Notes each removed argument whose effect (the index's `item` lines) is not
 * `none`. An argument after a named one is written named too (spec 7.16).
 *
 * @param u - a use of planChange's, with its list.
 * @returns the function from the list's current item texts to its new ones.
 * @throws Error - when the call passes another number of arguments than the function takes.
 */
function callItems(plan, change, u, removed, notes) {
    const file = plan.fileOf(u.file);
    const self = u.list.receiver ? 1 : 0;
    const passed = u.list.items.length - self;
    const variadic = plan.fixed < plan.shown.length;

    if (passed < plan.fixed || (!variadic && passed > plan.fixed)) {
        throw new Error(`The call at ${plan.at(u.file, u.line, u.record.start)} passes ${passed} ` +
            `argument${passed === 1 ? '' : 's'}, where '${plan.name}' takes ${plan.fixed}.`);
    }

    for (const item of removed.map(k => u.list.items[self + k]).filter(each => EFFECT_NOTES[each.effect])) {
        const at = placeAt(file, item.offset);
        notes.push(`${plan.at(u.file, at.line, at.character)}: removes the argument '${item.text}', ` +
            EFFECT_NOTES[item.effect]);
    }

    // Once one argument is named, every later one is, so that positional arguments stay first (spec 7.16).
    return now => {
        let named = false;
        const items = change.map(e => {
            const text = e.old === undefined ? e.value : now[self + e.old];
            named ||= NAMED.test(text);

            return named && !NAMED.test(text) ? `.${e.name} = ${text}` : text;
        });

        return [...now.slice(0, self), ...items, ...now.slice(self + plan.fixed)];
    };
}

/**
 * Rewrite a file's lists from the last `(` to the first, each from its items' original text with the edits that lie
 * inside them applied, so a call in another's arguments is rewritten first; only a list whose text changes gets an
 * edit, which takes the place of the edits inside it.
 *
 * @param file - the file's path.
 * @param now - its text and line starts (textOf).
 * @param lists - listOf's results, each with `rewrite`, from its item texts to its new ones, and `at`, its name's
 * place as messages write it.
 * @returns the file's edits.
 * @throws Error - when a list to edit holds a `//` comment, which joining on one line would make swallow the rest.
 * A preprocessor line can stand only in a struct body inside a list, which joining makes a syntax error the check
 * refuses.
 */
function rewriteFile(file, now, lists) {
    let edits = []; // { from, to, text }: offsets into the text now, none inside another
    const applied = (from, to) => edits.filter(e => from <= e.from && e.to <= to).sort((a, b) => b.from - a.from)
        .reduce((text, e) => text.slice(0, e.from - from) + e.text + text.slice(e.to - from), now.text.slice(from, to));

    for (const list of [...lists].sort((a, b) => b.open - a.open)) {
        const text = list.rewrite(list.items.map(item => applied(item.start, item.end).trim())).join(', ');

        if (text === list.items.map(item => item.text).join(', ')) {
            continue;
        }

        if (list.unsafe) {
            throw new Error(`The list at ${list.at} ${COMMENTED}`);
        }

        edits = [...edits.filter(e => e.from <= list.open || list.close < e.to), { from: list.open + 1, to: list.close,
            text }];
    }

    return edits.map(e => ({ file, from: placeAt(now, e.from), to: placeAt(now, e.to), text: e.text }));
}

module.exports = { registerChangeSignature, readParameters, matchParameters, planChange, signatureEdits, GAP };
