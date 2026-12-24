// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Quick fixes (docs/editors/checking-and-navigation.md, Quick fixes): the fixes cove gives with its errors and
// warnings, which check.js's parseDiagnostics keeps on each diagnostic, offered as they are.
'use strict';

const vscode = require('vscode');
const { entryOf } = require('./index');

/**
 * Offer the fixes of the diagnostics at the cursor, and the rewrites there, which need no diagnostic.
 *
 * @param context - the extension's context.
 */
function registerFixes(context) {
    const register = (provideCodeActions, kind) => context.subscriptions.push(
        vscode.languages.registerCodeActionsProvider({ language: 'cove', scheme: 'file' }, { provideCodeActions },
            { providedCodeActionKinds: [kind] }));
    register(fixesFor, vscode.CodeActionKind.QuickFix);
    register(rewritesFor, vscode.CodeActionKind.RefactorRewrite);
}

/** A code action of `kind` that makes a fix's edits, whose byte offsets are in the document's text as `bytes`. */
function actionOf(document, bytes, { title, edits }, kind) {
    const action = new vscode.CodeAction(title, kind);
    const placeAt = offset => document.positionAt(lengthOf(bytes, offset));
    action.edit = new vscode.WorkspaceEdit();
    edits.forEach(({ from, to, text }) => action.edit.replace(document.uri,
        new vscode.Range(placeAt(from), placeAt(to)), text));

    return action;
}

/**
 * A quick fix for each fix of the diagnostics of `context`, preferred when it is its diagnostic's only one; none for a
 * diagnostic of another text than the document's, where the edits would land elsewhere, until the next check.
 */
function fixesFor(document, range, context) {
    const text = document.getText();
    const current = context.diagnostics.filter(d => d.fixes && d.text === text);
    const bytes = current.length > 0 ? Buffer.from(text) : null;

    return current.flatMap(diagnostic => diagnostic.fixes.map(fix => {
        const action = actionOf(document, bytes, fix, vscode.CodeActionKind.QuickFix);
        action.diagnostics = [diagnostic];
        action.isPreferred = diagnostic.fixes.length === 1;

        return action;
    }));
}

/** The index's rewrites (docs/build/editor-index.md) whose place `range` touches; none while the text has changed. */
function rewritesFor(document, range) {
    const text = document.getText();
    const found = entryOf(document);
    const rewrites = found?.entry.lines.join('\n') === text ? found.index.rewrites.get(document.uri.fsPath) ?? [] : [];
    const [start, end] = [range.start, range.end].map(at => Buffer.byteLength(text.slice(0, document.offsetAt(at))));

    return rewrites.filter(({ from, to }) => start <= to && from <= end)
        .map(rewrite => actionOf(document, Buffer.from(text), rewrite, vscode.CodeActionKind.RefactorRewrite));
}

/** How many UTF-16 units, which VS Code counts, the first `offset` bytes of `bytes`, a text's UTF-8, stand for. */
function lengthOf(bytes, offset) {
    return bytes.subarray(0, offset).toString().length;
}

module.exports = { registerFixes, fixesFor, rewritesFor, lengthOf };
