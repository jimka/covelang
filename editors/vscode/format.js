// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Format Document (docs/editors/checking-and-navigation.md, Formatting): `cove fmt --print` of the editor's text, in
// the file's project or on the file alone (docs/build/commands.md, Formatting), applied as one edit of the part that
// changed, so that the cursor outside it stays put.
'use strict';

const path = require('path');
const vscode = require('vscode');
const { checkTarget, checkWith } = require('./check');

/**
 * Format each Cove document on Format Document, and on save where `editor.formatOnSave` is on.
 *
 * @param context - the extension's context.
 */
function registerFormatting(context) {
    context.subscriptions.push(vscode.languages.registerDocumentFormattingEditProvider('cove',
        { provideDocumentFormattingEdits: format }));
}

/**
 * The edit that makes the document's text what `cove fmt` prints for it, in a trusted workspace. A failure shows its
 * message: cove's first error, or why cove did not run.
 *
 * @param document - the document to format.
 * @returns no edit when the text is formatted already, when it changed while cove ran or when cove failed; else one.
 */
async function format(document) {
    const file = document.uri.fsPath;
    const { version } = document;
    const text = document.getText();
    const target = checkTarget(file);

    if (!vscode.workspace.isTrusted) {
        vscode.window.showErrorMessage('Format Document runs cove, which waits until the workspace is trusted.');
        return [];
    }

    const args = ['fmt', '--print', file, ...(target.key === file ? [path.basename(file)] : [])];
    const run = await checkWith({ cwd: target.cwd, args }, new Map([[file, text]]))
        .catch(error => ({ failure: error.message }));
    const failure = run.failure ?? [
        // Status 2 is a command line cove rejects, which only a cove older than this extension does.
        [run.status === 2, 'This cove does not know fmt; point cove.path at a cove built with the extension.'],
        [run.status !== 0, run.stderr.split('\n')[0] || `cove gave no answer (status ${run.status}).`],
    ].find(([found]) => found)?.[1];

    if (failure) {
        vscode.window.showErrorMessage(failure);
    }

    // A warning about this file, such as for a body cove fmt does not brace, comes with status 0; cove names the file
    // relative to the directory it runs in.
    const own = line => line.match(/^(.+?):\d+:\d+: warning: /)?.[1] === path.relative(target.cwd, file);
    (failure ? [] : run.stderr.split('\n').filter(own)).forEach(line => vscode.window.showWarningMessage(line));

    if (failure || document.version !== version || run.stdout === text) {
        return [];
    }

    return [changedPart(document, text, run.stdout)];
}

/**
 * One edit that replaces only what lies between the longest common prefix and suffix of the old and new text.
 *
 * @param document - the document, whose positions the edit's range takes.
 * @param old - its text.
 * @param formatted - the text it is to have.
 * @returns the edit.
 */
function changedPart(document, old, formatted) {
    const most = Math.min(old.length, formatted.length);
    let start = 0;
    let end = 0;

    while (start < most && old[start] === formatted[start]) {
        start++;
    }

    while (end < most - start && old[old.length - 1 - end] === formatted[formatted.length - 1 - end]) {
        end++;
    }

    const range = new vscode.Range(document.positionAt(start), document.positionAt(old.length - end));

    return vscode.TextEdit.replace(range, formatted.slice(start, formatted.length - end));
}

module.exports = { registerFormatting };
