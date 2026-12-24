// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// What the refactorings share (docs/editors/refactoring.md, Renaming): they act only on declarations of the project and
// edit only its files, read indexes that describe the text as it is now, and check the text an edit would give with
// `cove check --unsaved` before VS Code applies it. A refusal is an Error whose message VS Code shows.
'use strict';

const fs = require('fs');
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

/**
 * The indexes of the targets, each current for every local file it holds (the store's isCurrent), so that their
 * records are in the coordinates of the open documents: when one is not, each target is checked first, one after the
 * other.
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

    const behind = target => !store.has(target) ||
        [...store.indexOf(target).keys()].some(file => isLocal(file, targets[0]) && !store.isCurrent(target, file));

    if (targets.some(behind)) {
        for (const target of targets) {
            await checkNow(target);
        }
    }

    if (targets.some(behind)) {
        throw new Error(NOT_CURRENT);
    }

    return targets.map(target => store.indexOf(target));
}

/**
 * What a refactoring did not search under the target's local root: `files`, the Cove files none of `indexes` holds, as
 * no build loads them, and `unread`, each directory that cannot be read, with a `/`, and each link that leads nowhere.
 *
 * @returns both lists, each path relative to the root's parent, sorted.
 */
function unsearched(indexes, target) {
    const root = localRoot(target);
    const real = file => { try { return fs.realpathSync(file); } catch { return file; } };
    const statOf = file => { try { return fs.statSync(file); } catch { return null; } }; // null for a link to none
    // An index may name a file through a link or not, so each counts by its real path.
    const held = new Set(indexes.flatMap(index => [...index.keys()].map(real)));
    const entered = new Set([real(root)]); // each directory walked, by its real path
    const inside = where => path.relative(real(root), where).split(path.sep)[0] !== '..';
    const [files, unread] = [[], []];

    // A name starting with `.`, as an editor's lock file `.#a.cove`, and what a dot-directory holds are no source. A
    // link to a directory outside the root is followed, one inside it is not, as its files are found under their own
    // path (as in find_test_files), and one to a directory walked already is not walked again.
    const walk = dir => {
        let entries = [];

        try {
            entries = fs.readdirSync(dir, { withFileTypes: true }).filter(entry => !entry.name.startsWith('.'));
        } catch {
            unread.push([dir, path.sep]);
        }

        for (const entry of entries) {
            const file = path.join(dir, entry.name);
            const stat = statOf(file);
            const where = real(file);

            if (!stat) {
                unread.push([file, '']);
            } else if (stat.isDirectory() && !(entry.isSymbolicLink() && inside(where)) && !entered.has(where)) {
                entered.add(where);
                walk(file);
            } else if (stat.isFile() && file.endsWith('.cove') && !held.has(where)) {
                files.push([file, '']);
            }
        }
    };

    walk(root);
    const relative = list => list.map(([file, end]) => path.relative(path.dirname(root), file) + end).sort();

    return { files: relative(files), unread: relative(unread) };
}

/** Tell, after a refactoring's edit, what it did not search under the target's root, and why, if any (unsearched). */
function reportUnsearched(indexes, target) {
    const { files, unread } = unsearched(indexes, target);

    if (files.length > 0) {
        vscode.window.showInformationMessage(`Not searched, as no build loads them: ${files.join(', ')}`);
    }

    if (unread.length > 0) {
        vscode.window.showInformationMessage(`Not searched, as they cannot be read: ${unread.join(', ')}`);
    }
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
 * The errors that cove does not report now: per file, each current cove diagnostic answers one error of its message,
 * the two compared after `normalize`, which applies to both sides, and the errors left are new.
 *
 * @param normalize - writes a message in a form that does not tell apart what the change may change, as a rename's
 * old and new name.
 */
function newErrors(errors, normalize = message => message) {
    const current = new Map(); // a file -> the count of each normalized message of its current cove errors

    return errors.filter(e => {
        if (!current.has(e.file)) {
            const counts = new Map();
            vscode.languages.getDiagnostics(vscode.Uri.file(e.file)).filter(d => d.source === 'cove')
                .forEach(d => counts.set(normalize(d.message), (counts.get(normalize(d.message)) ?? 0) + 1));
            current.set(e.file, counts);
        }

        const counts = current.get(e.file);
        const left = counts.get(normalize(e.message)) ?? 0;
        counts.set(normalize(e.message), left - 1);

        return left <= 0;
    });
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

/** A file's text, its text now by default, and the offset where each of its lines starts. */
function textOf(file, text = currentLines(file).join('\n')) {
    let at = 0;

    return { text, starts: text.split('\n').map(line => (at += line.length + 1) - line.length - 1) };
}

/** The place of an offset as `{ line, character }`, from 0. */
function placeAt(file, offset) {
    const line = file.starts.findLastIndex(start => start <= offset);

    return { line, character: offset - file.starts[line] };
}

/** Whether a record is in one of `statements`, import statements or export lines of its file; undefined for none. */
function within(statements, record) {
    const at = { line: record.line, character: record.start };
    const before = (a, b) => a.line < b.line || (a.line === b.line && a.character <= b.character);

    return (statements ?? []).some(statement => before(statement.start, at) && before(at, statement.end));
}

module.exports = { NOT_CURRENT, NOT_CHECKED, localRoot, isLocal, nameError, currentIndexes, unsearched,
    reportUnsearched, proposedTexts, checkProposed, newErrors, workspaceEdit,
    textOf, placeAt, within };
