// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Quick fixes (docs/editors/checking-and-navigation.md, Quick fixes): the fixes cove gives with its errors and
// warnings, which check.js's parseDiagnostics keeps on each diagnostic, offered as they are.
'use strict';

const vscode = require('vscode');

/**
 * Offer the fixes of the diagnostics at the cursor.
 *
 * @param context - the extension's context.
 */
function registerFixes(context) {
    context.subscriptions.push(vscode.languages.registerCodeActionsProvider({ language: 'cove', scheme: 'file' },
        { provideCodeActions: fixesFor }, { providedCodeActionKinds: [vscode.CodeActionKind.QuickFix] }));
}

/**
 * A quick fix for each fix of the diagnostics of `context`, preferred when it is its diagnostic's only one; none for a
 * diagnostic of another text than the document's, where the edits would land elsewhere, until the next check.
 */
function fixesFor(document, range, context) {
    const text = document.getText();
    const current = context.diagnostics.filter(d => d.fixes && d.text === text);
    const bytes = current.length > 0 ? Buffer.from(text) : null;
    const placeAt = offset => document.positionAt(lengthOf(bytes, offset));

    return current.flatMap(diagnostic => diagnostic.fixes.map(({ title, edits }) => {
        const action = new vscode.CodeAction(title, vscode.CodeActionKind.QuickFix);
        action.edit = new vscode.WorkspaceEdit();
        edits.forEach(({ from, to, text: replacement }) => action.edit.replace(document.uri,
            new vscode.Range(placeAt(from), placeAt(to)), replacement));
        action.diagnostics = [diagnostic];
        action.isPreferred = diagnostic.fixes.length === 1;

        return action;
    }));
}

/** How many UTF-16 units, which VS Code counts, the first `offset` bytes of `bytes`, a text's UTF-8, stand for. */
function lengthOf(bytes, offset) {
    return bytes.subarray(0, offset).toString().length;
}

module.exports = { registerFixes, fixesFor, lengthOf };
