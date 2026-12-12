// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Rename Symbol (docs/editors/refactoring.md, Renaming): every record of both builds' indexes whose target is in the
// renamed declaration's group and whose text is the old name, an alias renamed in its own file only, each whole word of
// the old name in a preprocessor line as an edit to confirm; refused when a check of the proposed text finds a new
// error, or a renamed name, or one spelled like the new name, naming another declaration than before.
'use strict';

const path = require('path');
const vscode = require('vscode');
const { targetsOf } = require('./check');
const { recordAt, related, currentPlaces, placeKey, currentLines, recordsOf } = require('./index');
const { NOT_CURRENT, NOT_CHECKED, localRoot, isLocal, nameError, currentIndexes, proposedTexts, checkProposed,
    newErrors, workspaceEdit, reportUnsearched } = require('./refactor');
const { moduleOf, modulePlan, moduleRename } = require('./module');

/** The label of an edit in a preprocessor line, in VS Code's refactor preview. */
const PREPROCESSOR_LABEL = 'In a preprocessor line, which cove does not read';

/**
 * Register the rename provider.
 *
 * @param context - the extension's context.
 * @param store - index.js's store.
 * @param checkNow - check.js's, which checks a target at once.
 */
function registerRename(context, store, checkNow) {
    const provider = {
        prepareRename: (document, position) => plan(store, checkNow, document, position)
            .then(({ range, old }) => ({ range, placeholder: old })),
        provideRenameEdits: (document, position, name) => renameTo(store, checkNow, document, position, name),
    };

    context.subscriptions.push(vscode.languages.registerRenameProvider({ language: 'cove', scheme: 'file' }, provider));
}

/**
 * What renaming the name at the position renames, from indexes that read the files as they are now.
 *
 * @returns `{ targets, indexes, target, range, old, found, group, declared, only, isModule }`: the document's
 * targets and their indexes, the first target, the name's range and text, recordAt's result, the group's place keys,
 * the declaration's file, the document's file when the name is an import alias, else null, and whether it is a
 * module's name, the last segment of its path, which module.js renames.
 * @throws Error - the refusal, when the name cannot be renamed.
 */
async function plan(store, checkNow, document, position) {
    const targets = targetsOf(document.uri.fsPath);
    const indexes = await currentIndexes(store, checkNow, targets);
    const found = recordAt(document, position);

    if (!found) {
        throw new Error('Nothing cove indexed is here to rename.');
    }

    const { index, entry, record } = found;
    const old = entry.lines[record.line].slice(record.start, record.end);
    const now = currentPlaces();
    const place = record.target && now(index, record.target);
    const group = place ? related(placeKey(place), now) : new Set();
    const outside = [...group].map(placeOf).find(p => !isLocal(p.file, targets[0]));
    const at = record.target && index.get(record.target.file)?.records
        .find(r => r.line === record.target.line && r.start === record.target.character);
    const refusal = [
        [index.keywords.includes(old), `'${old}' cannot be renamed.`],
        [!record.target, `cove does not know what '${old}' names.`],
        [!place, NOT_CURRENT],
        [outside, `'${old}' is declared outside this project, in ${outside?.file}.`],
        [old === 'main' && record.kind === 'function', "'main' is the program's entry point."],
        [!at && record.kind !== 'namespace', `cove gives '${old}' no declaration to rename.`],
    ].find(([refused]) => refused);

    if (refusal) {
        throw new Error(refusal[1]);
    }

    // A module's declaration is its file, named by its path's last segment; a namespace record spelled otherwise is an
    // alias.
    const declaration = record.kind === 'namespace' ? moduleOf(record.target.file, localRoot(targets[0])).split('::')
        .pop() : index.get(record.target.file).lines[at.line].slice(at.start, at.end);

    const isModule = record.kind === 'namespace' && old === declaration && Boolean(modulePlan(record, targets[0]));
    const range = new vscode.Range(record.line, record.start, record.line, record.end);

    return { isModule, targets, indexes, target: targets[0], range, old, found, group, declared: place.file,
        only: old === declaration ? null : document.uri.fsPath };
}

/** A place key as a place, `{ file, line, character }`. */
function placeOf(key) {
    const [file, line, character] = key.split('\n');

    return { file, line: Number(line), character: Number(character) };
}

/**
 * The F2 edits: the rename's edits, each whole word of the old name in a preprocessor line to confirm, once a check of
 * each build finds the proposed text means what the text now does; every edit to confirm when cove cannot check it.
 *
 * @throws Error - the refusal, of the name at the position, of the new name, or of what the check found.
 */
async function renameTo(store, checkNow, document, position, name) {
    const p = await plan(store, checkNow, document, position);

    if (p.isModule) {
        return moduleRename(p.found.record, p.target, p.indexes, name);
    }

    const error = nameError(name, p.indexes[0].keywords);

    if (error) {
        throw new Error(error);
    }

    if (name === p.old) {
        return new vscode.WorkspaceEdit();
    }

    const edits = renameEdits(p.indexes, p.found, p.old, p.target, p.only).map(e => ({ ...e, text: name }));
    const files = new Set([p.only ?? p.declared, ...edits.map(e => e.file)]);
    const skips = file => p.indexes.flatMap(index => index.skips?.get(file) ?? []);
    const words = [...files].flatMap(file => preprocessorWords(file, currentLines(file), p.old, name, skips(file)));
    const proposed = proposedTexts(edits, currentLines);
    let results;

    try {
        results = await checkProposed(p.targets, proposed.texts);
    } catch (failure) {
        if (!failure.notChecked) {
            throw failure;
        }

        return workspaceEdit([], [...edits, ...words], NOT_CHECKED + failure.message);
    }

    const problem = results.map(result => problemOf(result, p, edits, proposed.moved, name)).find(Boolean);

    if (problem) {
        throw new Error(problem);
    }

    reportUnsearched(p.indexes, p.target);

    return workspaceEdit(edits, words, PREPROCESSOR_LABEL);
}

/**
 * The records to rename: those of the group of the target of a record (recordsOf), in local files that the targets'
 * indexes hold, or in the file `only` alone, whose text is the old name, each where the file has it now, since another
 * index, which nothing made current, may give a place's record.
 *
 * @param indexes - the targets' indexes, current (currentIndexes).
 * @param found - recordAt's result for the record.
 * @param target - the target whose local root bounds the files.
 * @returns `{ file, line, start, end }` each.
 */
function renameEdits(indexes, found, old, target, only) {
    const held = file => isLocal(file, target) && indexes.some(index => index.has(file));
    const spelled = m => m.index.get(m.file).lines[m.record.line].slice(m.record.start, m.record.end) === old;

    return recordsOf(found.index, found.record.target, currentPlaces(), { only })
        .filter(m => held(m.file) && spelled(m))
        .map(({ file, record: r, location: at }) => ({ file, line: at.range.start.line, start: r.start, end: r.end }));
}

/**
 * Each whole word `old` in a file's preprocessor lines, as an edit to `text`: a line starting with `#` after blanks,
 * the lines after one that ends with `\`, and the lines of `skips`, the runs `{ first, last }` the build skips, which
 * no record covers.
 */
function preprocessorWords(file, lines, old, text, skips = []) {
    const word = wordOf(old);
    const words = [];
    let continued = false;

    lines.forEach((line, n) => {
        const skipped = skips.some(run => run.first <= n && n <= run.last);
        const directive = continued || skipped || /^\s*#/.test(line);

        for (const m of directive ? line.matchAll(word) : []) {
            words.push({ file, line: n, start: m.index, end: m.index + old.length, text });
        }

        continued = directive && line.endsWith('\\');
    });

    return words;
}

/** A message with each whole word that is `old` or `name` written alike, so that the messages of a rename compare. */
function namesAlike(old, name) {
    return message => message.replace(wordOf(old), '\u0000').replace(wordOf(name), '\u0000');
}

/** A pattern of each whole word `name`, an identifier, not part of a longer one. */
function wordOf(name) {
    return new RegExp(`(?<![\\w\\u{80}-\\u{10FFFF}])${name}(?![\\w\\u{80}-\\u{10FFFF}])`, 'gu');
}

/**
 * Why one build's check of the proposed text refuses the rename: it printed no index, it reports an error cove does
 * not report now, compared with each whole word that is the old or the new name written alike on both sides, or a
 * name binds otherwise (rebound).
 *
 * @returns the message, with the place, '' when nothing does.
 */
function problemOf({ target, index, errors }, p, edits, moved, name) {
    const where = (file, line) => `${path.relative(target.cwd, file)}:${line + 1}`;
    const first = index ? newErrors(errors, namesAlike(p.old, name))[0] : errors[0];

    if (first) {
        return `${where(first.file, first.line)}: ${first.message}`;
    }

    return index ? rebound(index, p, edits, moved, name, where) : 'cove found errors in the renamed text.';
}

/**
 * Whether a name binds otherwise in the index of the proposed text: an edited place whose record does not name the
 * group, now at its places moved by the edits, or a record spelled like the new name, which no edit made, that does.
 *
 * @param where - a file and line as a message gives them.
 * @returns the message, '' when every name binds as before.
 */
function rebound(index, p, edits, moved, name, where) {
    const group = new Set([...p.group].map(key => placeKey(moved(placeOf(key)))));
    const edited = edits.map(e => moved({ file: e.file, line: e.line, character: e.start }));
    const keys = new Set(edited.map(placeKey));
    const names = r => r.target && group.has(placeKey(r.target));
    const lost = edited.find(e => index.has(e.file) &&
        !index.get(e.file).records.some(r => r.line === e.line && r.start === e.character && names(r)));

    if (lost) {
        return `${where(lost.file, lost.line)}:${lost.character + 1}: '${name}' would name another declaration.`;
    }

    for (const [file, entry] of [...index].filter(([each]) => isLocal(each, p.target))) {
        const gained = entry.records.find(r => names(r) && entry.lines[r.line].slice(r.start, r.end) === name &&
            !keys.has(placeKey({ file, line: r.line, character: r.start })));

        if (gained) {
            return `${where(file, gained.line)}:${gained.start + 1}: '${name}' would name the renamed declaration.`;
        }
    }

    return '';
}

module.exports = { registerRename, renameEdits, preprocessorWords, wordOf, namesAlike };
