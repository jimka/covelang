// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Extract variable, Extract function and Inline variable (docs/editors/refactoring.md): code actions on any selection
// in a Cove file and on a local variable's name, whose commands ask cove for the edit (docs/build/editor-index.md, The
// extract query), apply it once checked and open the rename box on the name an extraction gives. A refusal is an Error
// whose message VS Code shows.
'use strict';

const vscode = require('vscode');
const { checkTarget, checkWith, parseFix, targetsOf } = require('./check');
const { recordAt } = require('./index');
const { bytePlaces, checkedEdit, editsOf, isLocal } = require('./refactor');

/** The indentation step in spaces when no editor gives one: VS Code's default `editor.tabSize`, which it mirrors. */
const DEFAULT_TAB_SIZE = 4;

/**
 * Offer Extract variable and Extract function for every non-empty selection, and Inline variable on a local variable's
 * name, without running anything, and register their commands, which show a refusal as an error.
 *
 * @param context - the extension's context.
 */
function registerExtract(context) {
    const provideCodeActions = (document, range) => (range.isEmpty ? [] : ['variable', 'function'].map(kind => {
        const action = new vscode.CodeAction(`Extract ${kind}`, vscode.CodeActionKind.RefactorExtract.append(kind));
        const command = `cove.extract${kind[0].toUpperCase()}${kind.slice(1)}`;
        action.command = { command, title: action.title, arguments: [document.uri, range] };

        return action;
    }));
    const inlineActions = (document, { start }) => {
        const { entry, record } = recordAt(document, start) ?? {};
        const target = record?.target;
        const action = new vscode.CodeAction('Inline variable', vscode.CodeActionKind.RefactorInline);
        action.command = { command: 'cove.inlineVariable', title: action.title, arguments: [document.uri, start] };

        // A local variable's declaration has a `decl` record; a file's own variable has a `top` one.
        return target?.file === document.uri.fsPath && entry.records.some(r => r.role === 'decl' &&
            r.kind === 'variable' && r.line === target.line && r.start === target.character) ? [action] : [];
    };
    // A code action gives a range, Inline variable's the place of the name.
    const command = kind => (uri, at) => refactor(vscode.workspace.textDocuments
        .find(document => document.uri.fsPath === uri.fsPath), kind, at.start ?? at, at.end ?? at)
        .catch(failure => vscode.window.showErrorMessage(failure.message));

    context.subscriptions.push(vscode.commands.registerCommand('cove.extractVariable', command('variable')),
        vscode.commands.registerCommand('cove.extractFunction', command('function')),
        vscode.commands.registerCommand('cove.inlineVariable', command('inline')),
        vscode.languages.registerCodeActionsProvider({ language: 'cove', scheme: 'file' },
            { provideCodeActions: inlineActions }, { providedCodeActionKinds: [vscode.CodeActionKind.RefactorInline] }),
        vscode.languages.registerCodeActionsProvider({ language: 'cove', scheme: 'file' }, { provideCodeActions },
            { providedCodeActionKinds: [vscode.CodeActionKind.RefactorExtract] }));
}

/**
 * Make cove's edit for the selection from `start` to `end`, once checked, open the rename box on the name it gives,
 * when the active editor shows the document, and say what cove adds.
 *
 * @param kind - the extract query's kind, `variable`, `function` or `inline`.
 * @throws Error - with the refusal, cove's or checkedEdit's.
 */
async function refactor(document, kind, start, end) {
    const file = document.uri.fsPath;
    const text = document.getText();
    const answer = await query(file, text, `${kind}:${[start, end].map(at => Buffer.byteLength(text
        .slice(0, document.offsetAt(at)))).join(':')}:${file}`);
    const read = new Map([[file, { lines: text.split('\n') }]]);
    const edits = editsOf(file, text, parseFix(answer.fix));

    await vscode.workspace.applyEdit(await checkedEdit(targetsOf(file), [read], edits));

    const editor = vscode.window.activeTextEditor;

    if (answer.rename && editor?.document === document) {
        const { line, character } = bytePlaces(document.getText())(Number(answer.rename));
        const at = new vscode.Position(line, character);
        editor.selection = new vscode.Selection(at, at);
        await vscode.commands.executeCommand('editor.action.rename');
    }

    if (answer.message) {
        vscode.window.showInformationMessage(answer.message);
    }
}

/**
 * Ask cove's extract query about `text`, that of `file`, a file of the project in a trusted workspace.
 *
 * @returns a promise of the answer, each line's fields by its kind.
 * @throws Error - with the refusal, or cove's first error when it gives no answer.
 */
async function query(file, text, request) {
    const target = checkTarget(file);

    if (!isLocal(file, target) || !vscode.workspace.isTrusted) {
        throw new Error(isLocal(file, target) ? 'This refactoring runs cove, which waits until the workspace is trusted.'
            : 'This refactoring edits only files of this project.');
    }

    const options = vscode.window.activeTextEditor?.options;
    const indent = options?.insertSpaces === false ? 'tab' : String(Number(options?.tabSize) || DEFAULT_TAB_SIZE);
    const args = [...target.args.filter(arg => arg !== '--index'), '--extract', request, '--indent', indent];
    const run = await checkWith({ ...target, args }, new Map([[file, text]]));
    const answer = Object.fromEntries(run.stdout.split('\n').map(line => /^(\w+)\t(.*)$/.exec(line)?.slice(1) ?? []));

    if (!answer.fix) {
        // Status 2 is a command line cove rejects, which only a cove older than this extension does.
        throw new Error(run.status === 2
            ? 'This cove does not know --extract as the extension asks it; point cove.path at a cove built with it.'
            : answer.refuse || run.stderr.split('\n')[0] || `cove gave no answer (status ${run.status}).`);
    }

    return answer;
}

module.exports = { registerExtract };
