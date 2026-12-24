// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Writing an imported name with or without its module's name (docs/editors/refactoring.md, Writing a name with or
// without its module): the edits come from the index's records, and are applied only when cove's check of the edited
// text finds no new error and every name of the file still names its declaration.
'use strict';

const path = require('path');
const vscode = require('vscode');
const { checkTarget, targetsOf } = require('./check');
const { recordAt, placeKey, isExact } = require('./index');
const { insertion, removal } = require('./imports');
const { NOT_CURRENT, isLocal, currentIndexes, checkProposed, newErrors, textOf, placeAt, within,
    workspaceEdit } = require('./refactor');
const { preprocessorWords } = require('./rename');
const { GAP } = require('./signature');

/** A `::` that a text starts with, after its blanks and comments. */
const QUALIFIES = new RegExp(`${GAP.source}::`);

/**
 * Register the code action and its command.
 *
 * @param context - the extension's context.
 * @param store - index.js's store.
 * @param checkNow - check.js's, which checks a target at once.
 */
function registerQualify(context, store, checkNow) {
    const run = position => requalify(store, checkNow, position)
        .catch(failure => vscode.window.showErrorMessage(failure.message));

    context.subscriptions.push(vscode.commands.registerCommand('cove.requalify', run),
        vscode.languages.registerCodeActionsProvider({ language: 'cove', scheme: 'file' },
            { provideCodeActions: qualifyActions },
            { providedCodeActionKinds: [vscode.CodeActionKind.RefactorRewrite] }));
}

/** The action at the start of a range: one on a name of the project's file that changeAt can change, else none. */
function qualifyActions(document, { start }) {
    const file = document.uri.fsPath;
    const found = isLocal(file, checkTarget(file)) ? recordAt(document, start) : null;
    const change = found && changeAt(found.index, file, found.record);

    if (!change) {
        return [];
    }

    const action = new vscode.CodeAction(change.title, vscode.CodeActionKind.RefactorRewrite);
    action.command = { command: 'cove.requalify', title: change.title, arguments: [start] };

    return [action];
}

/**
 * The names of a file outside its import statements, in order; none when the index does not hold the file.
 *
 * @returns `{ record, text, qualifier, module }` each: `qualifier` the record before its `::`, null for none, and
 * `module` that record's text when it names a module and only blanks of their line stand beside the `::`, else ''.
 */
function namesOf(index, file) {
    const { lines, records } = index.get(file) ?? { lines: [], records: [] };
    const text = r => lines[r.line].slice(r.start, r.end);
    const outside = records.filter(r => !within(index.statements.get(file), r));

    return outside.map((record, n) => {
        const last = outside[n - 1];
        const between = last && [...lines.slice(last.line, record.line), lines[record.line].slice(0, record.start)]
            .join('\n').slice(last.end);
        const joined = last?.kind === 'namespace' && /^[ \t]*::[ \t]*$/.test(between);

        return { record, text: text(record), qualifier: last && QUALIFIES.test(between) ? last : null,
            module: joined ? text(last) : '' };
    });
}

/** Whether two targets are one declaration, or neither is known. */
function sameTarget(a, b) {
    return a && b ? placeKey(a) === placeKey(b) : !a && !b;
}

/**
 * What writing the name of a record the other way changes in its file.
 *
 * @returns `{ title, bare, qualified, edits }`, the name's two spellings and the edits, `{ from, to, text }` each; null
 * for a name that no import statement gives.
 */
function changeAt(index, file, record) {
    const { lines, records } = index.get(file);
    const names = namesOf(index, file);
    const at = names.findIndex(n => n.record === record);
    const name = names[at + 1]?.module && names[at + 1].qualifier === record ? names[at + 1] : names[at];
    // The name an entry binds, its last word: `z` of `n as z`.
    const bound = ({ end }) => /[\w\u{80}-\u{10FFFF}]*$/u.exec(lines[end.line].slice(0, end.character))[0];
    const listed = ({ start }) => records.find(r => r.line === start.line && r.start === start.character);
    // A list may hold a C name that a declaration of the file hides (spec 2.5).
    const gives = entry => (name.module ? entry.name === name.text
        : bound(entry) === name.text && sameTarget(listed(entry)?.target, name.record.target));
    const statement = name?.record.role !== 'use' || (name.qualifier && !name.module) ? null
        : index.statements.get(file)?.find(s => s.binding && (name.module ? s.binding === name.module
            : s.entries.some(gives)));

    if (!statement) {
        return null;
    }

    const entry = statement.entries.find(gives);
    const bare = entry ? bound(entry) : name.text;
    const qualified = `${statement.binding}::${entry?.name ?? name.text}`;
    // An export line may keep a qualified name, but not an unlisted one (spec 2.2).
    const uses = names.filter(n => n.record.role === 'use' && n.text === name.text && n.module === name.module &&
        (name.module ? !within(index.exportStatements.get(file), n.record) : !n.qualifier) &&
        sameTarget(n.record.target, name.record.target));
    const edits = uses.map(({ record: { line, start, end }, qualifier }) => ({
        from: { line, character: qualifier?.start ?? start }, to: { line, character: end },
        text: name.module ? bare : qualified }));
    const list = !name.module
        ? removal(lines, statement, [statement.entries.indexOf(entry)]).map(span => ({ ...span, text: '' }))
        : entry || statement.entries[0]?.name === '*' ? [] : [insertion(statement, name.text)];

    return { title: name.module ? `Write '${qualified}' as '${bare}'` : `Write '${bare}' as '${qualified}'`, bare,
        qualified, edits: [...list, ...edits] };
}

/** The command: the change of the name at `position` of the active editor, applied once cove has checked it. */
async function requalify(store, checkNow, position) {
    const { document } = vscode.window.activeTextEditor;
    const file = document.uri.fsPath;
    const targets = targetsOf(file);
    const indexes = await currentIndexes(store, checkNow, targets);
    const found = recordAt(document, position);
    const change = found && changeAt(found.index, file, found.record);

    if (!change) {
        throw new Error('No import of this file gives the name here.');
    }

    // A `geo::size` on a line that cove does not read stays right; a bare `size` there may not.
    const unread = indexes.flatMap(index => preprocessorWords(file, index.get(file)?.lines ?? [], change.bare, '',
        index.skips.get(file)).filter(w => !/::\s*$/.test(index.get(file).lines[w.line].slice(0, w.start))))[0];

    if (unread) {
        throw new Error(`${path.basename(file)}:${unread.line + 1}: a preprocessor line or one that an #if skips, ` +
            `which cove does not read, holds '${change.bare}'.`);
    }

    const { text, moved } = proposal(textOf(file), change.edits);
    const results = await checkProposed(targets, new Map([[file, text]]));
    const problem = results.map((result, n) => problemOf(result, indexes[n], file, change, moved)).find(Boolean);

    if (problem || indexes.some(index => !isExact(index, file))) {
        throw new Error(problem || NOT_CURRENT);
    }

    await vscode.workspace.applyEdit(workspaceEdit(change.edits.map(e => ({ file, line: e.from.line,
        start: e.from.character, endLine: e.to.line, end: e.to.character, text: e.text })), [], ''));
}

/** The text of a file (textOf) after edits, and `moved`, which gives a target of that file, outside them, in it. */
function proposal(now, edits) {
    const offset = place => now.starts[place.line] + place.character;
    const spans = edits.map(e => ({ from: offset(e.from), to: offset(e.to), text: e.text }))
        .sort((a, b) => b.from - a.from);
    const text = spans.reduce((t, e) => t.slice(0, e.from) + e.text + t.slice(e.to), now.text);
    const edited = textOf('', text);
    const moved = place => ({ ...place, ...placeAt(edited, spans.filter(e => e.to <= offset(place))
        .reduce((at, e) => at + e.text.length - (e.to - e.from), offset(place))) });

    return { text, moved };
}

/**
 * Why a build's check of the edited text refuses the change: a name of the file names another declaration than in
 * `was`, the build's index of the text now, or cove reports an error it does not report now; '' when nothing does.
 */
function problemOf({ target, index, errors }, was, file, change, moved) {
    // The changed name's own qualifiers come or go; every other name stays, in order.
    const names = each => namesOf(each, file).filter((n, k, all) => all[k + 1]?.qualifier !== n.record ||
        `${n.text}::${all[k + 1].text}` !== change.qualified);
    const [before, after] = [names(was), index ? names(index) : []];
    const expected = place => (place?.file === file ? moved(place) : place);
    const other = before.find((n, k) => after[k] && !sameTarget(expected(n.record.target), after[k].record.target));
    const [error] = [...newErrors(errors), ...(index ? [] : errors)]; // an old error can be why there is no index

    if (other) {
        return `${path.basename(file)}:${other.record.line + 1}: '${change.bare}' would name another declaration.`;
    }

    return error ? `In the changed text, ${path.relative(target.cwd, error.file)}:${error.line + 1}: ${error.message}`
        : index && before.length === after.length ? '' : 'cove cannot read the changed text.';
}

module.exports = { registerQualify, changeAt, proposal, problemOf };
