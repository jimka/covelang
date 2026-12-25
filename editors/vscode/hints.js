// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Parameter hints: the signature of the function whose call holds the cursor, with the parameter its argument gives,
// from the index of a check of the text as it is, whose `call` lines say which one (docs/build/editor-index.md).
'use strict';

const vscode = require('vscode');
const { readLines } = require('./check');
const { before } = require('./completion');
const { cdocOf, commentLines, docItems, docTextOf, entryOf, isExact, placeKey, ready, spanOf } = require('./index');

/**
 * Register the parameter hints, which a typed `(` or `,` opens and VS Code asks for again at each key while they show:
 * such a request waits for the check due after the pause in typing, any other has the text checked at once.
 */
function registerParameterHints(context) {
    const typing = vscode.SignatureHelpTriggerKind.ContentChange;
    const provider = { provideSignatureHelp: (document, position, token, { triggerKind }) => ready(document, false,
        () => (token.isCancellationRequested ? null : hintAt(document, position)), triggerKind === typing) };
    context.subscriptions.push(vscode.languages.registerSignatureHelpProvider({ language: 'cove', scheme: 'file' },
        provider, { triggerCharacters: ['(', ','], retriggerCharacters: [')'] }));
}

/**
 * The hint at a position: the innermost call whose list holds it, from the document's index when that read the text as
 * it is now, with the parameter that the argument there gives highlighted, none when the argument gives none.
 *
 * @returns a SignatureHelp; null in no call, and in one whose parameters Cove cannot tell.
 */
function hintAt(document, position) {
    const found = entryOf(document);
    const file = document.uri.fsPath;

    if (!found || !isExact(found.index, file)) {
        return null;
    }

    const { index, entry } = found;
    const call = (index.calls.get(file) ?? []).map(each => ({ ...each, ...index.lists.get(placeKey(each)) }))
        .filter(({ open, close }) => before(open, position) && !before(close, position))
        .sort((a, b) => (before(a.open, b.open) ? 1 : -1))[0];
    const record = call && entry.records.find(r => r.line === call.line && r.start === call.character);

    if (!record) {
        return null;
    }

    const linesOf = path => index.get(path)?.lines ?? readLines(path);
    const signature = call.signature ? typedSignature(index, call, entry, record, linesOf)
        : declaredSignature(index, record.target, linesOf, file);
    const at = call.items.findIndex(({ end }) => !before(end, position));

    return signature && helpFor(signature, call.passes[at < 0 ? call.items.length : at]);
}

/**
 * VS Code's form of a signature, `{ label, ranges, text }`: `ranges` each parameter's place in `label`, and `text`
 * gives a parameter's documentation, which only the highlighted one, `number`, gets; null highlights none.
 */
function helpFor({ label, ranges, text }, number) {
    const information = new vscode.SignatureInformation(label);
    information.parameters = ranges.map((range, n) => new vscode.ParameterInformation(range,
        n === number && text(n) ? new vscode.MarkdownString(text(n)) : undefined));

    // VS Code highlights nothing for a number past the last parameter.
    return Object.assign(new vscode.SignatureHelp(), { signatures: [information], activeSignature: 0,
        activeParameter: number ?? ranges.length });
}

/**
 * The signature of the Cove function whose name is at `target`, as its declaration writes it up to its `)`, a line
 * break as a space, with each parameter's text as hover in `file` shows it; null where the index has no list there.
 */
function declaredSignature(index, target, linesOf, file) {
    const list = target && index.lists.get(placeKey(target));

    if (!list) {
        return null;
    }

    const { open, items, comment } = list;
    const lines = linesOf(target.file);
    // The text between two places, its lines joined; kept apart where a `//` comment would swallow the next one.
    const written = (from, to) => lines.slice(from.line, to.line + 1).map((line, n) => line.slice(
        n === 0 ? from.character : 0, from.line + n === to.line ? to.character : undefined).trim()).filter(Boolean)
        .join(comment ? '\n' : ' ');
    // Where a declaration starts: a parameter's at its type, after a comment that follows the `,` before it.
    const startOf = place => ({ line: spanOf(index, place).first, character: spanOf(index, place).start });
    const spanned = name => name && index.spans.has(placeKey(name)); // not `...args`
    let label = `${written(startOf(target), open)}(`;
    const ranges = items.map(({ start, end, name }, n) => {
        const from = label.length + (n ? 2 : 0); // after the `, `
        label += (n ? ', ' : '') + written(spanned(name) ? startOf(name) : start, end);

        return [from, label.length];
    });
    const text = n => (items[n].name ? docTextOf(index, items[n].name, linesOf, { kind: 'parameter' }, file) : '');

    return { label: `${label})`, ranges, text };
}

/**
 * The signature the `call` line of `call` gives for a callee no Cove function declares, `record` its use in `entry`. A
 * parameter of a C function that a doc statement documents gets the item at its position there, as a header's names
 * differ from the C standard's; none unless there are as many items as parameters.
 */
function typedSignature(index, { signature, ranges }, entry, record, linesOf) {
    const name = entry.lines[record.line].slice(record.start, record.end);
    const doc = record.target && cdocOf(index, record.target, { ...record, name });
    const items = doc ? docItems(commentLines(linesOf(doc.file), doc), 'Parameters:') : [];

    return { label: signature, ranges, text: n => (items.length === ranges.length ? items[n].item : '') };
}

module.exports = { registerParameterHints };
