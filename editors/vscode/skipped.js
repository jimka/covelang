// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Lines a build skips (docs/editors.md): each run of lines the index's `skip` lines give, which the preprocessor leaves
// out of the document's build, faded as an unnecessary hint whose message is its hover, in a collection of its own.
'use strict';

const vscode = require('vscode');
const { entryOf } = require('./index');

/** What a skipped run's hint says, on hover. */
const MESSAGE = 'Not compiled in this build: the preprocessor skips these lines';

/**
 * Fade each run of lines a build skips, with its reason on hover, from the index of each open document's own build,
 * refreshed when an index changes and as documents open and change.
 *
 * @param context - the extension's context.
 * @param index - index.js's store, whose `onDidChange` fires after each check.
 */
function registerSkipped(context, index) {
    const collection = vscode.languages.createDiagnosticCollection('cove-skipped');
    const refresh = document => {
        if (document.languageId === 'cove' && document.uri.scheme === 'file') {
            collection.set(document.uri, skippedIn(document));
        }
    };

    context.subscriptions.push(collection,
        index.onDidChange(() => vscode.workspace.textDocuments.forEach(refresh)),
        vscode.workspace.onDidOpenTextDocument(refresh),
        vscode.workspace.onDidChangeTextDocument(event => refresh(event.document)),
        vscode.workspace.onDidCloseTextDocument(document => collection.delete(document.uri)));
}

/** A hint over each skipped run of a document, on its lines now; a run with a line edited since the check, none. */
function skippedIn(document) {
    const found = entryOf(document);
    const lines = document.getText().split('\n');

    return (found?.index.skips.get(document.uri.fsPath) ?? []).flatMap(run => {
        const now = Array.from({ length: run.last - run.first + 1 }, (_, n) => found.mapping.toCurrent(run.first + n));
        const [first, last] = [now[0], now.at(-1)];

        // A line edited or inserted inside the run, which may change what the preprocessor keeps.
        if (now.some(line => line < 0) || last - first !== run.last - run.first) {
            return [];
        }

        const range = new vscode.Range(first, 0, last, lines[last]?.length ?? 0);
        const hint = new vscode.Diagnostic(range, MESSAGE, vscode.DiagnosticSeverity.Hint);
        hint.source = 'cove';
        hint.tags = [vscode.DiagnosticTag.Unnecessary];

        return [hint];
    });
}

module.exports = { registerSkipped, skippedIn };
