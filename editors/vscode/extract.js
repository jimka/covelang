// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Extract variable (docs/editors.md, Extracting a variable): a code action on any selection in a Cove file, whose
// command asks cove where the selected expression's statement starts (docs/build.md, The extract query), checks the
// edited text in both builds, applies it and opens the rename box on the new variable. A refusal is an Error whose
// message VS Code shows.
'use strict';

const path = require('path');
const vscode = require('vscode');
const { checkTarget, checkWith, targetsOf } = require('./check');
const { isLocal, checkProposed, newErrors } = require('./refactor');
const { wordOf } = require('./rename');

/** The refusal when the document changed while cove ran, which would put the edit in the wrong place. */
const CHANGED = 'The text changed while cove read it: try again.';

/** A UTF-16 offset in a text as the byte offset in its UTF-8 encoding, which cove counts in. */
const byteOf = (text, at) => Buffer.byteLength(text.slice(0, at));

/** A byte offset in a text's UTF-8 encoding as the UTF-16 offset. */
const charOf = (text, byte) => Buffer.from(text).subarray(0, byte).toString().length;

/**
 * Offer Extract variable for every non-empty selection, without running anything, and register its command, which
 * shows a refusal as an error.
 *
 * @param context - the extension's context.
 */
function registerExtract(context) {
    const provideCodeActions = (document, range) => {
        if (range.isEmpty) {
            return [];
        }

        const action = new vscode.CodeAction('Extract variable', vscode.CodeActionKind.RefactorExtract.append('variable'));
        action.command = { command: 'cove.extractVariable', title: action.title, arguments: [document.uri, range] };

        return [action];
    };
    const command = (uri, range) => extractVariable(vscode.workspace.textDocuments
        .find(document => document.uri.fsPath === uri.fsPath), range)
        .catch(failure => vscode.window.showErrorMessage(failure.message));

    context.subscriptions.push(vscode.commands.registerCommand('cove.extractVariable', command),
        vscode.languages.registerCodeActionsProvider({ language: 'cove', scheme: 'file' }, { provideCodeActions },
            { providedCodeActionKinds: [vscode.CodeActionKind.RefactorExtract] }));
}

/**
 * Turn the selected expression, without its surrounding blanks, into `auto <name> = <expression>;` before its
 * statement, `<name>` where it was, then open the rename box on that name.
 *
 * @throws Error - with the reason, when cove refuses the selection or finds an error in the edited text.
 */
async function extractVariable(document, range) {
    const selected = document.getText().slice(document.offsetAt(range.start), document.offsetAt(range.end));
    const start = document.offsetAt(range.start) + selected.length - selected.trimStart().length;
    const end = start + selected.trim().length;
    const { text, lines } = await query(document, 'variable', start, end);
    const insert = charOf(text, Number(lines[0][1]));
    const name = freshName([text], 'value');
    const indent = /^[ \t]*/.exec(text.slice(text.lastIndexOf('\n', insert - 1) + 1))[0];
    const declaration = `auto ${name} = ${text.slice(start, end)};\n${indent}`;

    await apply(document, [{ start: insert, end, text: declaration + text.slice(insert, start) + name }],
        start + declaration.length);
}

/**
 * Ask cove's extract query about bytes `start` to `end` of the document's text, in a file of the project and a trusted
 * workspace.
 *
 * @param kind - the query's kind, `variable`.
 * @param start - the selection's start, in UTF-16 units from 0.
 * @param end - its end.
 * @returns the text cove read and the answer's lines, each split into its fields, the first of kind `kind`.
 * @throws Error - with the refusal, or cove's first error when it gives no answer.
 */
async function query(document, kind, start, end) {
    const file = document.uri.fsPath;
    const target = checkTarget(file);
    const { version } = document;
    const text = document.getText();

    if (!isLocal(file, target) || !vscode.workspace.isTrusted) {
        throw new Error(isLocal(file, target) ? 'Extract runs cove, which waits until the workspace is trusted.'
            : 'Extract edits only files of this project.');
    }

    const args = [...target.args.filter(arg => arg !== '--index'), '--extract',
        `${kind}:${byteOf(text, start)}:${byteOf(text, end)}:${file}`];
    const run = await checkWith({ ...target, args }, new Map([[file, text]]));
    const lines = run.stdout.split('\n').filter(line => line).map(line => line.split('\t'));
    const refusal = [
        // Status 2 is a command line cove rejects, which only a cove older than this extension does.
        [run.status === 2, 'This cove does not know --extract; point cove.path at a cove built with the extension.'],
        [document.version !== version, CHANGED],
        [lines[0]?.[0] === 'refuse', lines[0]?.[1]],
        [lines[0]?.[0] !== kind, run.stderr.split('\n')[0] || `cove gave no answer (status ${run.status}).`],
    ].find(([found]) => found);

    if (refusal) {
        throw new Error(refusal[1]);
    }

    return { text, lines };
}

/**
 * Check the edited text in both builds, then apply the edits and, when the active editor shows the document, open the
 * rename box at `at`.
 *
 * @param edits - `{ start, end, text }` each, in UTF-16 units of the document's text, ascending, not overlapping.
 * @param at - where the name to rename is in the edited text.
 * @throws Error - with the first error a build reports that cove does not report now, or when the document changed
 * meanwhile.
 */
async function apply(document, edits, at) {
    const file = document.uri.fsPath;
    const { version } = document;
    const proposed = [...edits].reverse().reduce((text, e) => text.slice(0, e.start) + e.text + text.slice(e.end),
        document.getText());

    for (const { target, index, errors } of await checkProposed(targetsOf(file), new Map([[file, proposed]]))) {
        const first = index ? newErrors(errors, message => message)[0] : errors[0];

        if (first || !index) {
            throw new Error(first ? `${path.relative(target.cwd, first.file)}:${first.line + 1}: ${first.message}`
                : 'cove found errors in the extracted text.');
        }
    }

    if (document.version !== version) {
        throw new Error(CHANGED);
    }

    const edit = new vscode.WorkspaceEdit();
    const range = e => new vscode.Range(document.positionAt(e.start), document.positionAt(e.end));
    edits.forEach(e => edit.replace(document.uri, range(e), e.text));
    await vscode.workspace.applyEdit(edit);

    const editor = vscode.window.activeTextEditor;

    if (editor?.document === document) {
        editor.selection = new vscode.Selection(document.positionAt(at), document.positionAt(at));
        await vscode.commands.executeCommand('editor.action.rename');
    }
}

/**
 * A name that is no word of any of the texts, so that it binds nothing they name: `base`, else `base2`, `base3`…
 *
 * @param texts - the texts the name must not occur in.
 */
function freshName(texts, base) {
    let name = base;

    for (let n = 2; texts.some(text => wordOf(name).test(text)); n++) {
        name = `${base}${n}`;
    }

    return name;
}

module.exports = { registerExtract, extractVariable, freshName };
