// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Renaming and moving modules (docs/editors/refactoring.md, Renaming and moving modules): F2 on a module's name gives
// the renames of the module's files and its test file, and the handler of VS Code's file-rename event, which runs for
// those and for the Explorer's, gives the import edits: each import path of a moved module, from the index's
// `importstmt` lines, and each use before `::` of a name that changed, from its records and `qualifier` lines; refused
// when the new path, or the name it binds, would clash.
'use strict';

const fs = require('fs');
const path = require('path');
const vscode = require('vscode');
const { checkTarget, targetsOf } = require('./check');
const { placeKey } = require('./index');
const { localRoot, isLocal, nameError, currentIndexes, workspaceEdit, reportUnsearched } = require('./refactor');

/** The refusal of a move of the module `main`, or of one to it. */
const ENTRY = "'main' is the program's entry, source/main.cove.";

/**
 * Register the handler of VS Code's file-rename event, which gives the import edits of the modules a rename moves.
 *
 * @param context - the extension's context.
 * @param store - index.js's store.
 * @param checkNow - check.js's, which checks a target at once.
 */
function registerModuleMoves(context, store, checkNow) {
    // VS Code takes the promise only during the event, so it is passed at once.
    context.subscriptions.push(vscode.workspace.onWillRenameFiles(event =>
        event.waitUntil(moveEdit(store, checkNow, event.files))), vscode.workspace.onDidRenameFiles(warnUnasked));
}

/**
 * Warn after a move of a Cove file or a folder when `files.participants.timeout` is 0, with which VS Code runs no
 * handler of the rename event, so that the imports stayed as they were.
 */
function warnUnasked({ files }) {
    const timeout = vscode.workspace.getConfiguration('files').get('participants.timeout');
    const moved = ({ newUri }) => newUri.fsPath.endsWith('.cove') || fs.statSync(newUri.fsPath, { throwIfNoEntry: false })
        ?.isDirectory();

    if (timeout === 0 && files.some(moved)) {
        vscode.window.showWarningMessage('Imports were not updated: files.participants.timeout is 0, so VS Code did ' +
            'not ask the Cove extension');
    }
}

/** A module path's last segment. */
function last(P) {
    return P.split('::').pop();
}

/** A file's path from the project's directory, for a message. */
function rel(root, file) {
    return path.relative(path.dirname(root), file);
}

/**
 * The module a file under a local root holds: its path below the root, without `.cove` and a target file's `.<arch>`,
 * written with `::`, such as `util::text` for `util/text.cove` and `util/text.x86_64.cove`.
 *
 * @returns the module path, null for a file outside the root or not ending in `.cove`.
 */
function moduleOf(file, root) {
    const relative = path.relative(root, file);

    if (relative.startsWith('..') || path.isAbsolute(relative) || !relative.endsWith('.cove')) {
        return null;
    }

    const parts = relative.slice(0, -'.cove'.length).split(path.sep);

    return [...parts.slice(0, -1), parts.at(-1).replace(/\.\w+$/, '')].join('::');
}

/** The files of a module, a valid path (pathError): `<path>.cove` and each target file `<path>.<arch>.cove`. */
function moduleFiles(root, P) {
    const base = path.join(root, ...P.split('::'));
    const dir = path.dirname(base);
    const pattern = new RegExp(`^${path.basename(base)}(\\.\\w+)?\\.cove$`, 'u');

    return fs.existsSync(dir) ? fs.readdirSync(dir).filter(name => pattern.test(name)).map(n => path.join(dir, n)) : [];
}

/** Why a module path cannot name a project module: a segment's nameError, or `std`; '' when it can. */
function pathError(Q, keywords) {
    const error = Q.split('::').map(segment => nameError(segment, keywords)).find(Boolean);

    return error ?? (Q.split('::')[0] === 'std' ? "'std' is reserved for the standard library (spec 2.6)." : '');
}

/**
 * The module paths of a file's imports and export lines, from its index's `importstmt` and `exportstmt` lines. An
 * export line binds no name, so it counts as aliased: no use before `::` is renamed through it.
 *
 * @returns `{ line, start, endLine, end, path, aliased }` each: the path's place, in UTF-16 units from 0, the path
 * with its segments joined by `::`, and whether no use is renamed through it, as an `as` alias follows it.
 */
function importsOf(index, file) {
    const exported = (index.exportStatements.get(file) ?? []).filter(line => line.path)
        .map(line => ({ ...line, headEnd: null }));

    return [...(index.statements.get(file) ?? []).filter(statement => statement.path), ...exported].map(statement => {
        const { pathStart, pathEnd, headEnd } = statement;

        return { line: pathStart.line, start: pathStart.character, endLine: pathEnd.line, end: pathEnd.character,
            path: statement.path, aliased: headEnd === null || headEnd.line !== pathEnd.line ||
                headEnd.character !== pathEnd.character };
    });
}

/** Whether a record of a file is a segment before `::` outside an import, as the index's `qualifier` lines say. */
function beforeColons(index, file, r) {
    return index.qualifiers.has(placeKey({ file, line: r.line, character: r.start }));
}

/** The text of a record of an entry. */
function spelled(entry, r) {
    return entry.lines[r.line].slice(r.start, r.end);
}

/**
 * Refuse a move when a file that imports the module without `as` cannot bind its new last segment: the file binds that
 * name to another module, or spells a type or trait so before `::`, where a module name would win (spec 2.5).
 *
 * @param own - the moved module's files.
 * @throws Error - the refusal.
 */
function refuseClash(index, file, entry, name, own, root) {
    const bound = (index.bindings.get(file) ?? []).find(b => b.name === name && !own.has(b.file));

    const used = entry.records.find(r => r.kind !== 'namespace' && spelled(entry, r) === name &&
        beforeColons(index, file, r));

    if (bound || used) {
        throw new Error(bound ? `${rel(root, file)}: '${name}' names another module there already.`
            : `${rel(root, file)}:${used.line + 1}:${used.start + 1}: '${name}' would name the module there.`);
    }
}

/**
 * The import edits of the moves, in the local files of the indexes: each import path of a moved module, and, where its
 * last segment changes and no `as` follows, each use of the old name before `::` that names the module.
 *
 * @param indexes - the targets' indexes, current (currentIndexes).
 * @param moves - a Map from each moved module's path to its new one.
 * @returns `{ file, line, start, endLine, end, text }` each.
 * @throws Error - the refusal, when a new path or a name it binds would clash.
 */
function moveEdits(indexes, moves, target) {
    const root = localRoot(target);
    const owner = new Map([...moves.keys()].flatMap(P => moduleFiles(root, P).map(file => [file, P])));
    const taken = new Set(moves.values());
    const found = new Map(); // place key -> its edit, so that a file both indexes hold is edited once

    const add = (file, line, start, end, text, endLine = line) => found.set(placeKey({ file, line, character: start }),
        { file, line, start, endLine, end, text });

    for (const index of indexes) {
        for (const [file, entry] of [...index].filter(([each]) => isLocal(each, target))) {
            for (const im of importsOf(index, file)) {
                const Q = moves.get(im.path);

                if (Q === undefined && taken.has(im.path)) {
                    throw new Error(`${rel(root, file)}:${im.line + 1}: '${im.path}' already names a module, which ` +
                        'the move would replace.');
                }

                const [old, neu] = [last(im.path), Q && last(Q)];

                if (Q !== undefined) {
                    add(file, im.line, im.start, im.end, Q, im.endLine);
                }

                if (Q === undefined || im.aliased || old === neu) {
                    continue;
                }

                refuseClash(index, file, entry, neu, new Set(moduleFiles(root, im.path)), root);

                entry.records.filter(r => r.kind === 'namespace' && owner.get(r.target?.file) === im.path &&
                    spelled(entry, r) === old && beforeColons(index, file, r))
                    .forEach(r => add(file, r.line, r.start, r.end, neu));
            }
        }
    }

    return [...found.values()];
}

/**
 * The modules that file renames move: those of the old files that are project modules, to the other modules of the new
 * files under the root, when every file of a module moves to one new module.
 *
 * @param pairs - `[old file, new file]` each.
 * @returns a Map from each moved module's path to its new one.
 * @throws Error - the refusal, of a new path, or of a module whose files do not move together.
 */
function movesOf(pairs, root, keywords) {
    const moves = new Map();
    const moved = new Set(); // the old files of the pairs that move a module

    for (const [from, to] of pairs) {
        const [P, Q] = [moduleOf(from, root), moduleOf(to, root)];

        if (P === null || pathError(P, keywords) || Q === null || P === Q) {
            continue;
        }

        const split = moves.has(P) && moves.get(P) !== Q ? `Module '${P}' would move to ${moves.get(P)} and ${Q}.` : '';
        const error = pathError(Q, keywords) || split;

        if (error) {
            throw new Error(error);
        }

        moves.set(P, Q);
        moved.add(from);
    }

    for (const P of moves.keys()) {
        const left = moduleFiles(root, P).find(file => !moved.has(file));

        if (left) {
            throw new Error(`${rel(root, left)} still holds module '${P}'.`);
        }
    }

    return moves;
}

/**
 * What F2 on a module's name renames, which rename.js asks once its own refusals passed.
 *
 * @param record - the `namespace` record whose text is the last segment of its module's path.
 * @param target - the first target of the cursor's file.
 * @returns `{ P, root }`, the module's path and the local root.
 * @throws Error - for a file outside a project, and for the module `main`.
 */
function modulePlan(record, target) {
    const root = localRoot(target);
    const P = moduleOf(record.target.file, root);

    const refusal = target.key !== target.cwd
        ? 'Renaming a module needs a project: a directory with cove.project and source/.' : P === 'main' ? ENTRY : '';

    if (refusal) {
        throw new Error(refusal);
    }

    return { P, root };
}

/**
 * F2's edit for a module: the renames of its files and its test file, with no text edit, since the file-rename handler
 * gives the import edits when VS Code applies them. A new name with `::` is the new path, else the new last segment.
 *
 * @param indexes - the targets' indexes, current (currentIndexes).
 * @throws Error - the refusal, of the module, of the new path, or of the edits the move would need.
 */
function moduleRename(record, target, indexes, newName) {
    const { P, root } = modulePlan(record, target);
    const Q = newName.includes('::') ? newName : [...P.split('::').slice(0, -1), newName].join('::');
    const edit = new vscode.WorkspaceEdit();

    if (Q === P) {
        return edit;
    }

    const tests = last(Q).endsWith('_test') !== last(P).endsWith('_test');

    const refusal = pathError(Q, indexes[0].keywords) || (Q === 'main' ? ENTRY : '') ||
        (tests ? "A test file's name ends in '_test', and no other module's does (spec 7.8)." : '');

    if (refusal) {
        throw new Error(refusal);
    }

    const [base, to] = [P, Q].map(M => path.join(root, ...M.split('::')));
    const test = `${base}_test.cove`;
    const files = [...moduleFiles(root, P), ...(fs.existsSync(test) && !P.endsWith('_test') ? [test] : [])];
    const pairs = files.map(file => [file, to + file.slice(base.length)]);
    const existing = [...pairs.map(([, file]) => file), ...moduleFiles(root, Q)].find(file => fs.existsSync(file));

    if (existing) {
        throw new Error(`${rel(root, existing)} exists already.`);
    }

    moveEdits(indexes, movesOf(pairs, root, indexes[0].keywords), target);
    pairs.forEach(([from, into]) => edit.renameFile(vscode.Uri.file(from), vscode.Uri.file(into)));

    return edit;
}

/** A renamed file as itself, a folder as each `.cove` file below it: `[old file, new file]` each. */
function expand(from, to) {
    if (!fs.statSync(from, { throwIfNoEntry: false })?.isDirectory()) {
        return [[from, to]];
    }

    return fs.readdirSync(from, { recursive: true }).filter(name => name.endsWith('.cove'))
        .map(name => [path.join(from, name), path.join(to, name)]);
}

/**
 * The import edits of file renames, in a project whose modules they move, with no check started for renames that move
 * none; none, with a warning, when a refusal stops them, since VS Code moves the files whatever the handler gives.
 *
 * @param files - the event's `{ oldUri, newUri }` each.
 * @returns a promise of the WorkspaceEdit, or of undefined.
 */
async function moveEdit(store, checkNow, files) {
    const pairs = files.flatMap(({ oldUri, newUri }) => expand(oldUri.fsPath, newUri.fsPath));
    const first = pairs.find(([from]) => from.endsWith('.cove'));
    const target = first && checkTarget(first[0]);
    const root = target && localRoot(target);

    const moves = pair => pair.every(file => moduleOf(file, root)) &&
        moduleOf(pair[0], root) !== moduleOf(pair[1], root);

    if (!target || target.key !== target.cwd || !pairs.some(moves)) {
        return undefined;
    }

    try {
        const indexes = await currentIndexes(store, checkNow, targetsOf(first[0]));
        const edit = workspaceEdit(moveEdits(indexes, movesOf(pairs, root, indexes[0].keywords), target), [], '');
        reportUnsearched(indexes, target);

        return edit;
    } catch (error) {
        vscode.window.showWarningMessage(`Imports were not updated: ${error.message}`);

        return undefined;
    }
}

module.exports = { registerModuleMoves, moduleOf, modulePlan, moduleRename, importsOf };
