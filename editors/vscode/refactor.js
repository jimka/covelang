// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// What the refactorings share (docs/editors/refactoring.md, Renaming): they act only on declarations of the project and
// edit only its files, read indexes that describe the text as it is now, and pass their edits to checkedEdit, which
// checks the text they give with `cove check --unsaved` before VS Code applies them. An edit is `{ file, from, to,
// text }`, `from` and `to` places `{ line, character }`. A refusal is an Error whose message VS Code shows.
'use strict';

const fs = require('fs');
const path = require('path');
const vscode = require('vscode');
const { checkWith, parseDiagnostics } = require('./check');
const { parseIndex, currentLines, isExact } = require('./index');

/** The refusal while an index has not read the text as it is now. */
const NOT_CURRENT = 'The index does not match the text yet: fix the syntax errors, or try again.';

/** The refusal when a text changed since cove or an index read it, which would put the edits in the wrong place. */
const CHANGED = 'The text changed while cove read it: try again.';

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
 * @param edits - none overlapping, those at one place in the order of their texts.
 * @returns `texts`, a Map from each edited file to its new text, and `moved(place)`, which moves a place with its `file`
 * by the edits that end at or before it.
 */
function proposal(edits) {
    const files = new Map(); // edited file -> its new text and its own `moved`

    for (const file of new Set(edits.map(e => e.file))) {
        const now = textOf(file);
        const offset = place => now.starts[place.line] + place.character;
        const spans = edits.filter(e => e.file === file)
            .map(e => ({ from: offset(e.from), to: offset(e.to), text: e.text })).sort((a, b) => a.from - b.from);
        const kept = spans.map((e, n) => now.text.slice(spans[n - 1]?.to ?? 0, e.from) + e.text);
        const edited = textOf('', kept.join('') + now.text.slice(spans.at(-1).to));

        const moved = at => spans.filter(e => e.to <= at).reduce((sum, e) => sum + e.text.length - (e.to - e.from), at);

        files.set(file, { text: edited.text,
            moved: place => ({ ...place, ...placeAt(edited, moved(offset(place))) }) });
    }

    return { texts: new Map([...files].map(([file, { text }]) => [file, text])),
        moved: place => files.get(place.file)?.moved(place) ?? place };
}

/**
 * The WorkspaceEdit of a refactoring's edits, once they are safe to apply, the one way from edits to the text: the text
 * of each file they are in is what they were made from, before cove checks the text they give and after it; and that
 * check finds no error in any build that cove does not report now.
 *
 * @param targets - the targets to check, from targetsOf.
 * @param read - what the edits were made from: indexes, or Maps from a file to `{ lines }`, its text as cove read it.
 * @param options - `clash({ target, index, errors }, n, moved)` gives a better reason than the first of `errors`, the
 * new ones that the check of target `n` found, or why its `index` refuses the edits without one, else ''; `normalize` is
 * newErrors'; `preview`, when cove cannot check, gives every edit to confirm rather than refusing; `words` are more
 * edits to confirm, under `label`; `confirm` asks the user, once cove has checked.
 * @returns a promise of the edit, null when the user does not confirm.
 * @throws Error - the refusal.
 */
async function checkedEdit(targets, read, edits, { clash = () => '', normalize, preview = false, words = [], label = '',
    confirm = () => true } = {}) {
    const refuseChanged = () => {
        if (edits.some(e => read.some(index => !isExact(index, e.file)))) {
            throw new Error(CHANGED);
        }
    };

    refuseChanged();

    const { texts, moved } = proposal(edits);
    let unchecked = '';
    const results = await checkProposed(targets, texts).catch(failure => {
        if (!preview || !failure.notChecked) {
            throw failure;
        }

        unchecked = NOT_CHECKED + failure.message;

        return [];
    });

    for (const [n, { target, index, errors }] of results.entries()) {
        const found = [...newErrors(errors, normalize), ...(index ? [] : errors)]; // an old error can stop the index
        const [first] = found;
        const reason = index && clash({ target, index, errors: found }, n, moved);

        if (reason || first || !index) {
            throw new Error(reason || (first ? `In the changed text, ${path.relative(target.cwd, first.file)}:` +
                `${first.line + 1}: ${first.message}` : 'cove cannot read the changed text.'));
        }
    }

    if (!await confirm()) {
        return null;
    }

    refuseChanged();

    return unchecked ? workspaceEdit([], [...edits, ...words], unchecked) : workspaceEdit(edits, words, label);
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

/** The WorkspaceEdit that applies `edits` at once, and `confirm` once confirmed in VS Code's preview, under `label`. */
function workspaceEdit(edits, confirm = [], label = '') {
    const edit = new vscode.WorkspaceEdit();
    const add = (e, ...how) => edit.replace(vscode.Uri.file(e.file), new vscode.Range(e.from.line, e.from.character,
        e.to.line, e.to.character), e.text, ...how);

    edits.forEach(e => add(e));
    confirm.forEach(e => add(e, { needsConfirmation: true, label }));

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

/** A function giving the place in `text` of an offset in bytes of its UTF-8, which cove counts in. */
function bytePlaces(text) {
    const [bytes, file] = [Buffer.from(text), textOf('', text)];

    return offset => placeAt(file, bytes.subarray(0, offset).toString().length);
}

/** The edits of a fix of cove's (check.js's parseFix), whose offsets count the bytes of `text`, that of `file`. */
function editsOf(file, text, fix) {
    const placed = bytePlaces(text);

    return fix.edits.map(e => ({ file, from: placed(e.from), to: placed(e.to), text: e.text }));
}

/** Whether a record is in one of `statements`, import statements or export lines of its file; undefined for none. */
function within(statements, record) {
    const at = { line: record.line, character: record.start };
    const before = (a, b) => a.line < b.line || (a.line === b.line && a.character <= b.character);

    return (statements ?? []).some(statement => before(statement.start, at) && before(at, statement.end));
}

module.exports = { NOT_CURRENT, localRoot, isLocal, nameError, currentIndexes, unsearched, reportUnsearched,
    checkedEdit, newErrors, workspaceEdit, bytePlaces, editsOf, textOf, placeAt, within };
