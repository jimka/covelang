// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// What the refactorings share (docs/editors.md, Renaming): they act only on declarations of the project and edit only
// its files, read indexes that describe the text as it is now, and check the text an edit would give with
// `cove check --unsaved` before VS Code applies it. A refusal is an Error whose message VS Code shows.
'use strict';

const path = require('path');
const vscode = require('vscode');
const { checkWith, parseDiagnostics } = require('./check');
const { parseIndex, currentLines } = require('./index');

/** The refusal while an index has not read the text as it is now. */
const NOT_CURRENT = 'The index does not match the text yet: fix the syntax errors, or try again.';

/** The start of the label of every edit of a refactoring cove could not check, before the reason. */
const NOT_CHECKED = 'Not checked by cove: ';

/**
 * The refusal in a workspace not trusted, where no check runs (check.js), since cove runs pkg-config and passes the
 * project's C flags to libclang.
 */
const UNTRUSTED = 'Refactorings run cove, which waits until the workspace is trusted.';

/** An identifier as cove's lexer reads one: a letter, `_` or any character from U+0080 up, then digits too. */
const IDENTIFIER = /^[A-Za-z_\u{80}-\u{10FFFF}][\w\u{80}-\u{10FFFF}]*$/u;

/** The directory whose Cove files a target's refactorings may edit: a project's `source/`, else the file's own. */
function localRoot(target) {
    return target.key === target.cwd ? path.join(target.cwd, 'source') : target.cwd;
}

/** Whether a file is a Cove file under the target's local root: never a C header, also not one inside it. */
function isLocal(file, target) {
    return file.endsWith('.cove') && file.startsWith(localRoot(target) + path.sep);
}

/**
 * Why a name cannot name a Cove declaration.
 *
 * @param keywords - the index's keywords.
 * @returns the message, '' when the name can.
 */
function nameError(name, keywords) {
    const error = [
        [!IDENTIFIER.test(name), `'${name}' is not an identifier.`],
        [keywords.includes(name), `'${name}' is a keyword.`],
        [name.includes('__'), "A Cove name may not contain '__' (spec 3.6)."],
    ].find(([found]) => found);

    return error ? error[1] : '';
}

/** Whether an index read a file as it is now, open or saved; true when the index does not hold it. */
function isExact(index, file) {
    const entry = index.get(file);

    return !entry || entry.lines.join('\n') === currentLines(file).join('\n');
}

/**
 * The indexes of the targets, each having read every local file it holds as the file is now (isExact), so that their
 * records are in the coordinates of the open documents: when one is missing or has not, each target is checked first,
 * one after the other.
 *
 * @param store - index.js's store.
 * @param checkNow - check.js's, which checks a target at once.
 * @param targets - a document's targets, from targetsOf, whose first gives the local root.
 * @returns the indexes, in the order of the targets.
 * @throws Error - in a workspace not trusted, and when an index is still behind, as while a function body does not
 * parse.
 */
async function currentIndexes(store, checkNow, targets) {
    if (!vscode.workspace.isTrusted) {
        throw new Error(UNTRUSTED);
    }

    const behind = index => !index ||
        [...index.keys()].some(file => isLocal(file, targets[0]) && !isExact(index, file));

    if (targets.some(target => behind(store.indexOf(target)))) {
        for (const target of targets) {
            await checkNow(target);
        }
    }

    if (targets.some(target => behind(store.indexOf(target)))) {
        throw new Error(NOT_CURRENT);
    }

    return targets.map(target => store.indexOf(target));
}

/**
 * The texts edits give, and where a place of the text now is in them.
 *
 * @param edits - `{ file, line, start, end, text }` each, within one line, none overlapping, in UTF-16 units from 0.
 * @param linesOf - a file's lines now.
 * @returns `texts`, a Map from each edited file to its new text, and `moved(place)`, the place in that text, its
 * character shifted by the edits on its line that end at or before it.
 */
function proposedTexts(edits, linesOf) {
    const lines = new Map(); // edited file -> its lines, being edited
    const sameLine = place => e => e.file === place.file && e.line === place.line;

    for (const e of [...edits].sort((a, b) => b.start - a.start)) {
        const edited = lines.get(e.file) ?? lines.set(e.file, [...linesOf(e.file)]).get(e.file);
        edited[e.line] = edited[e.line].slice(0, e.start) + e.text + edited[e.line].slice(e.end);
    }

    const moved = place => ({ ...place, character: edits.filter(sameLine(place)).filter(e => e.end <= place.character)
        .reduce((at, e) => at + e.text.length - (e.end - e.start), place.character) });

    return { texts: new Map([...lines].map(([file, text]) => [file, text.join('\n')])), moved };
}

/**
 * Check each target, in turn, with the proposed texts in place of their files'.
 *
 * @param texts - a Map from each edited file to its proposed text.
 * @returns `{ target, index, errors }` per target: the index of the check, null when it printed none, and its errors,
 * `{ file, line, message }`, line from 0.
 * @throws Error - with `notChecked` set, when cove cannot start or rejects the command line, as an older cove does.
 * Call it after currentIndexes, which refuses in a workspace not trusted.
 */
async function checkProposed(targets, texts) {
    const results = [];

    for (const target of targets) {
        const run = await checkWith(target, texts).catch(error => ({ failure: error.message }));
        // Status 2 is a command line cove rejects, which only a cove older than this extension does.
        const failure = run.failure ?? (run.status === 2 ? 'cove is older than this extension' : '');

        if (failure) {
            throw Object.assign(new Error(failure), { notChecked: true });
        }

        const errors = [...parseDiagnostics(target.cwd, run.stderr, run.texts)].flatMap(([file, found]) => found
            .filter(d => d.severity === vscode.DiagnosticSeverity.Error)
            .map(d => ({ file, line: d.range.start.line, message: d.message })));
        results.push({ target, index: run.stdout ? parseIndex(target.cwd, run.stdout, run.texts) : null, errors });
    }

    return results;
}

/**
 * The errors that cove does not report now: those whose message no current cove diagnostic of their file has, either
 * as it is or rewritten.
 *
 * @param rewrite - turns a message of the proposed text into its form now, as a new name back into the old.
 */
function newErrors(errors, rewrite) {
    return errors.filter(e => !vscode.languages.getDiagnostics(vscode.Uri.file(e.file))
        .some(d => d.source === 'cove' && (d.message === e.message || d.message === rewrite(e.message))));
}

/**
 * The WorkspaceEdit of edits, `{ file, line, start, end, text }` each, with `endLine`, the line of `end`, when that is
 * not `line`: `edits` applied at once, `confirm` needing confirmation in VS Code's refactor preview, under `label`.
 */
function workspaceEdit(edits, confirm, label) {
    const edit = new vscode.WorkspaceEdit();
    const range = e => new vscode.Range(e.line, e.start, e.endLine ?? e.line, e.end);

    edits.forEach(e => edit.replace(vscode.Uri.file(e.file), range(e), e.text));
    confirm.forEach(e => edit.replace(vscode.Uri.file(e.file), range(e), e.text, { needsConfirmation: true, label }));

    return edit;
}

module.exports = { NOT_CURRENT, NOT_CHECKED, localRoot, isLocal, nameError, isExact, currentIndexes, proposedTexts,
    checkProposed, newErrors, workspaceEdit };
