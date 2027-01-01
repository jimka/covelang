// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Unused imports (docs/editors.md): the `unused` lines of the index, each an import, an entry of its list or its
// `{ * }` that the file does not use, shown faded as hints, with a quick fix each, the deletion its line gives; Organize
// Imports, which makes all those deletions and sorts the imports, and Sort Imports, which only sorts, by `cove fmt
// --only-imports`; and a status bar item while the active file's index judged no import because the program had errors.
'use strict';

const vscode = require('vscode');
const { layOut } = require('./format');
const { entryOf } = require('./index');

/** The kind of Sort Imports, apart from Organize Imports', so that each command has one action and runs at once. */
const SORT_IMPORTS = vscode.CodeActionKind.Source.append('sortImports');

/**
 * Register the hints, their code actions and the status bar item, refreshed when an index changes, when a document
 * opens or changes, and when the active editor changes.
 *
 * @param context - the extension's context.
 * @param index - index.js's store, whose `onDidChange` fires after each check.
 */
function registerUnusedImports(context, index) {
    const collection = vscode.languages.createDiagnosticCollection('cove-unused');
    const item = vscode.window.createStatusBarItem(vscode.StatusBarAlignment.Left);
    item.command = 'workbench.actions.view.problems';
    item.tooltip = 'Cove shows unused imports again once the program checks without errors';

    const refresh = document => {
        if (document.languageId === 'cove' && document.uri.scheme === 'file') {
            collection.set(document.uri, unusedIn(document).map(diagnosticOf));
        }
    };

    // Shown while the active Cove file has an import and its index is paused, with the error count; not while the
    // index is kept, which index.js's item says, with why.
    const showPause = () => {
        const document = vscode.window.activeTextEditor?.document;
        const index = document && entryOf(document)?.index;
        const statements = index?.statements.get(document.uri.fsPath) ?? [];
        const paused = statements.length > 0 && !index.kept && index.paused;
        item.text = `$(eye-closed) Unused imports paused: ${paused} error${paused === 1 ? '' : 's'}`;

        if (paused) {
            item.show();
        } else {
            item.hide();
        }
    };

    const kinds = [vscode.CodeActionKind.QuickFix, vscode.CodeActionKind.SourceOrganizeImports, SORT_IMPORTS];

    context.subscriptions.push(collection, item,
        index.onDidChange(() => {
            vscode.workspace.textDocuments.forEach(refresh);
            showPause();
        }),
        vscode.window.onDidChangeActiveTextEditor(showPause),
        vscode.workspace.onDidOpenTextDocument(refresh),
        vscode.workspace.onDidChangeTextDocument(event => refresh(event.document)),
        vscode.workspace.onDidCloseTextDocument(document => collection.delete(document.uri)),
        vscode.languages.registerCodeActionsProvider({ language: 'cove', scheme: 'file' },
            { provideCodeActions: actionsFor, resolveCodeAction: resolveSort }, { providedCodeActionKinds: kinds }),
        vscode.commands.registerCommand('cove.sortImports', () => vscode.commands.executeCommand(
            'editor.action.codeAction', { kind: SORT_IMPORTS.value, apply: 'first' })));
}

/** The findings of a document, from its index's `unused` lines; none while paused or kept. */
function unusedIn(document) {
    const found = entryOf(document);
    const index = found?.index;
    const current = found && !index.paused && !index.kept;

    return current ? findingsIn(index.unused.get(document.uri.fsPath) ?? [], found.mapping) : [];
}

/**
 * The findings of an index (parseIndex's `unused`) in the document as it is now, each only while every line of it and
 * of its removal keeps one shift through `mapping`, lineMapping's from the lines the check read to the document's, and
 * its `share` only while its own lines do, else null.
 */
function findingsIn(findings, mapping) {
    return findings.flatMap(finding => {
        const [found, removal, share] = [finding, finding.removal, finding.share].map(span => span &&
            movedSpan(span, mapping));

        return found && removal ? [{ ...finding, ...found, removal, share }] : [];
    });
}

/** A span moved to the document, or null when one of its lines was edited, or lines came or went between them. */
function movedSpan({ from, to }, mapping) {
    const shift = mapping.toCurrent(from.line) - from.line;
    const last = to.character === 0 && to.line > from.line ? to.line - 1 : to.line;

    for (let line = from.line; line <= last; line++) {
        if (mapping.toCurrent(line) < 0 || mapping.toCurrent(line) !== line + shift) {
            return null;
        }
    }

    return { from: { ...from, line: from.line + shift }, to: { ...to, line: to.line + shift } };
}

/** A quick fix for each finding the range meets, and Organize Imports and Sort Imports without edits (resolveSort). */
function actionsFor(document, range, context) {
    const findings = unusedIn(document);
    const actions = findings.filter(finding => rangeOf(finding).intersection(range)).map(finding => {
        const action = new vscode.CodeAction(finding.title, vscode.CodeActionKind.QuickFix);
        action.edit = deletionOf(document.uri, [finding.removal]);
        action.diagnostics = context.diagnostics.filter(d => d.message === finding.message &&
            d.range.start.line === finding.from.line && d.range.start.character === finding.from.character);
        action.isPreferred = true;

        return action;
    });

    return [...actions, ...[['Organize imports', vscode.CodeActionKind.SourceOrganizeImports],
        ['Sort imports', SORT_IMPORTS]].map(([title, kind]) =>
        Object.assign(new vscode.CodeAction(title, kind), { document }))];
}

/**
 * Give Organize Imports or Sort Imports its edit, one for what it removes and the lines cove sorts. Organize Imports
 * removes the shares of the document's findings, of which there are none while cove cannot tell what is unused.
 */
async function resolveSort(action) {
    const { document } = action;
    const shares = action.kind === SORT_IMPORTS ? [] : unusedIn(document).map(finding => finding.share).filter(Boolean);
    const last = shares.sort((a, b) => b.from.line - a.from.line || b.from.character - a.from.character);
    const text = last.map(rangeOf).reduce((left, { start, end }) =>
        left.slice(0, document.offsetAt(start)) + left.slice(document.offsetAt(end)), document.getText());
    action.edit = new vscode.WorkspaceEdit();
    action.edit.set(document.uri, await layOut(document, text, ['--only-imports'], action.title));

    return action;
}

/** The edit that deletes spans of a document, which do not overlap. */
function deletionOf(uri, spans) {
    const edit = new vscode.WorkspaceEdit();
    spans.forEach(span => edit.delete(uri, rangeOf(span)));

    return edit;
}

/** The range of a finding or another span. */
function rangeOf({ from, to }) {
    return new vscode.Range(from.line, from.character, to.line, to.character);
}

/** A finding as a hint tagged unnecessary, which VS Code shows faded and the Problems view leaves out. */
function diagnosticOf(finding) {
    const diagnostic = new vscode.Diagnostic(rangeOf(finding), finding.message, vscode.DiagnosticSeverity.Hint);
    diagnostic.tags = [vscode.DiagnosticTag.Unnecessary];
    diagnostic.source = 'cove';

    return diagnostic;
}

module.exports = { registerUnusedImports, findingsIn };
