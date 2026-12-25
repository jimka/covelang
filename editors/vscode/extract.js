// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Extract variable, Extract function and Inline variable (docs/editors/refactoring.md): code actions on any selection
// in a Cove file and on a local variable's name, whose commands ask cove what the edit needs
// (docs/build/editor-index.md, The extract query), check the edited text in both builds, apply it and open the rename
// box on the name an extraction gives. A refusal is an Error whose message VS Code shows.
'use strict';

const path = require('path');
const vscode = require('vscode');
const { checkTarget, checkWith, targetsOf } = require('./check');
const { recordAt } = require('./index');
const { isLocal, checkProposed, newErrors } = require('./refactor');
const { wordOf } = require('./rename');

/** The refusal when the document changed while cove ran, which would put the edit in the wrong place. */
const CHANGED = 'The text changed while cove read it: try again.';

/** A UTF-16 offset in a text as the byte offset in its UTF-8 encoding, which cove counts in. */
const byteOf = (text, at) => Buffer.byteLength(text.slice(0, at));

/** A byte offset in a text's UTF-8 encoding as the UTF-16 offset. */
const charOf = (text, byte) => Buffer.from(text).subarray(0, byte).toString().length;

/** The indentation step in spaces when no editor gives one: VS Code's default `editor.tabSize`, which it mirrors. */
const DEFAULT_TAB_SIZE = 4;

/** Text made only of blanks and comments. */
const BLANK = /^(?:\s|\/\/[^\n]*|\/\*[\s\S]*?\*\/)*$/;

/** The start and end of the selection in the document's text, in UTF-16 units, without the blanks around it. */
const trimmed = (document, range) => {
    const selected = document.getText().slice(document.offsetAt(range.start), document.offsetAt(range.end));
    const start = document.offsetAt(range.start) + selected.length - selected.trimStart().length;

    return [start, start + selected.trim().length];
};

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
    const command = extract => (uri, range) => extract(vscode.workspace.textDocuments
        .find(document => document.uri.fsPath === uri.fsPath), range)
        .catch(failure => vscode.window.showErrorMessage(failure.message));

    context.subscriptions.push(vscode.commands.registerCommand('cove.extractVariable', command(extractVariable)),
        vscode.commands.registerCommand('cove.extractFunction', command(extractFunction)),
        vscode.commands.registerCommand('cove.inlineVariable', command(inlineVariable)),
        vscode.languages.registerCodeActionsProvider({ language: 'cove', scheme: 'file' },
            { provideCodeActions: inlineActions }, { providedCodeActionKinds: [vscode.CodeActionKind.RefactorInline] }),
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
    const [start, end] = trimmed(document, range);
    const { text, lines } = await query(document, 'variable', start, end);
    const insert = charOf(text, Number(lines[0][1]));
    const name = freshName([text], 'value');
    const indent = /^[ \t]*/.exec(text.slice(text.lastIndexOf('\n', insert - 1) + 1))[0];
    const declaration = `auto ${name} = ${text.slice(start, end)};\n${indent}`;

    await apply(document, [{ start: insert, end, text: declaration + text.slice(insert, start) + name }],
        start + declaration.length);
}

/**
 * Turn the selected statements, without the blanks around them, into a call of a new `static` function after the
 * enclosing one, which they become the body of and which returns the variables they declare that later code uses, then
 * open the rename box on the call's name and say which objects of theirs the function passes by address. Declarations
 * at their start that cove answers must stay do, before the call.
 *
 * @throws Error - with the reason, when cove refuses the selection or finds an error in the edited text.
 */
async function extractFunction(document, range) {
    const [start, end] = trimmed(document, range);
    const { text, lines } = await query(document, 'function', start, end);
    const [head, close, first, next] = lines[0].slice(1).map(byte => charOf(text, Number(byte)));

    if (!BLANK.test(text.slice(start, first)) || !BLANK.test(text.slice(end, next))) {
        throw new Error('Select whole statements of one block.');
    }

    const kept = lines.find(line => line[0] === 'kept');
    const from = kept ? charOf(text, Number(kept[1])) : start;
    const name = freshName([text], 'helper');
    const [params, results, passed] = ['param', 'result', 'passed'].map(kind => lines.filter(line => line[0] === kind));
    const body = lines.filter(([kind]) => kind === 'use').reverse().reduce((code, [, byte, local]) => {
        const at = charOf(text, Number(byte)) - from;

        return `${code.slice(0, at)}(*${local})${code.slice(at + local.length)}`;
    }, text.slice(from, end));
    const outer = /^[ \t]*/.exec(text.slice(text.lastIndexOf('\n', head - 1) + 1))[0];
    const options = vscode.window.activeTextEditor?.options;
    const step = options?.insertSpaces === false ? '\t' : ' '.repeat(Number(options?.tabSize) || DEFAULT_TAB_SIZE);
    const prefix = text.slice(text.lastIndexOf('\n', from - 1) + 1, from);
    const after = text.includes('\n', close) ? text.indexOf('\n', close) : text.length;
    // The results' declarations at the call, and the return type, which a function pointer's puts around the name.
    const target = results.length ? `${results.map(result => result[2]).join(', ')} = ` : '';
    const types = `(${results.map(([, , , before, behind]) => (before + behind).trim()).join(', ')}) `;
    const [before, behind] = results.length === 1 ? results[0].slice(3) : [results.length ? types : 'void ', ''];
    const returned = results.length ? `\n${outer}${step}return ${results.map(result => result[1]).join(', ')};` : '';
    const args = params.map(([, local, how]) => (how === 'pointer' ? `&${local}` : local)).join(', ');
    const call = `${target}${name}(${args});`;
    const helper = `\n\n${outer}static ${before}${name}(${params.map(param => param[3]).join(', ')})${behind} {\n`
        + `${reindent(body, prefix, outer + step)}${returned}\n${outer}}`;

    await apply(document, [{ start: from, end, text: call }, { start: after, end: after, text: helper }],
        from + target.length);

    if (passed.length) {
        vscode.window.showInformationMessage('The new function returns copies. If a call in it keeps the address of '
            + `${passed.map(([, object]) => object).join(', ')}, that address is invalid once the function returns.`);
    }
}

/**
 * Replace every use of the local variable at `position` by its initializer and remove its declaration, with its line
 * when nothing else is on it.
 *
 * @throws Error - with the reason, when cove refuses the variable or finds an error in the edited text.
 */
async function inlineVariable(document, position) {
    const at = document.offsetAt(position);
    const { text, lines } = await query(document, 'inline', at, at);
    const [start, end, from, to] = lines[0].slice(1).map(byte => charOf(text, Number(byte)));
    const uses = lines.slice(1).map(([, byte, length, before, after]) => {
        const use = charOf(text, Number(byte));

        return { start: use, end: use + Number(length), text: before + text.slice(from, to) + after };
    });
    const line = text.lastIndexOf('\n', start - 1) + 1;
    const [blanks, newline] = /^[ \t]*(\r?\n)?/.exec(text.slice(end));
    const before = text.slice(line, newline ? start : line).trimEnd().length;
    const removed = { start: newline ? line + before : start, end: end + (before ? 0 : blanks.length), text: '' };

    await apply(document, [removed, ...uses]);
}

/**
 * The lines of `body` re-indented: the first gets `indent`, every other one that is not blank loses the indentation
 * common to them and to `prefix` when that is blank, and gets `indent`; blank lines become empty.
 *
 * @param prefix - the text before `body` on its first line.
 */
function reindent(body, prefix, indent) {
    const lines = body.split('\n');
    const common = Math.min(...lines.slice(1).filter(line => line.trim()).concat(prefix.trim() ? [] : [prefix])
        .map(line => /^[ \t]*/.exec(line)[0].length));

    return lines.map((line, i) => (i === 0 ? indent + line : line.trim() && indent + line.slice(common))).join('\n');
}

/**
 * Ask cove's extract query about bytes `start` to `end` of the document's text, in a file of the project and a trusted
 * workspace.
 *
 * @param kind - the query's kind, `variable`, `function` or `inline`.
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
        throw new Error(isLocal(file, target) ? 'This refactoring runs cove, which waits until the workspace is trusted.'
            : 'This refactoring edits only files of this project.');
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
 * @param at - where the name to rename is in the edited text; undefined when there is none.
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
                : 'cove found errors in the edited text.');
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

    if (at !== undefined && editor?.document === document) {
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

module.exports = { registerExtract, extractVariable, extractFunction, inlineVariable, freshName, reindent };
