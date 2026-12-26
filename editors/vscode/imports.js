// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Unused imports (docs/editors.md): the `unused` lines of the index, each an import, an entry of its list or its
// `{ * }` that the file does not use, shown faded as hints, with a quick fix each and "Remove all unused imports" for
// Organize Imports, both with the deletions those lines give; and a status bar item while the active file's index
// judged no import because the program had errors.
'use strict';

const vscode = require('vscode');
const { entryOf } = require('./index');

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

    const kinds = [vscode.CodeActionKind.QuickFix, vscode.CodeActionKind.SourceOrganizeImports];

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
            { provideCodeActions: actionsFor }, { providedCodeActionKinds: kinds }));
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

/** A quick fix for each finding the range meets, and "Remove all unused imports" over every finding. */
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

    const shares = findings.map(finding => finding.share).filter(Boolean);

    if (shares.length > 0) {
        const all = new vscode.CodeAction('Remove all unused imports', vscode.CodeActionKind.SourceOrganizeImports);
        all.edit = deletionOf(document.uri, shares);
        actions.push(all);
    }

    return actions;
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
