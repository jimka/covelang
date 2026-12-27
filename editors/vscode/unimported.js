// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Completion of the names a file does not import, where completion.js offers the names in scope: `cove check --names`
// says what each module that an import could name declares and how the file comes to write a name of it, with the edit
// that adds the import (docs/build/editor-index.md, Names), which choosing an item makes.
'use strict';

const vscode = require('vscode');
const { checkTarget, checkWith } = require('./check');
const { scopeWord, scopeNames, spaceAt, itemsFrom, resolve } = require('./completion');
const { entryOf, parseIndex, ready } = require('./index');
const { bytePlaces, textOf } = require('./refactor');

/**
 * How long the names of a request may take, on top of the check that every completion waits for: more than cove needs
 * once it has kept what the modules declare (0.1 s), less than the first reading after an update of cove (some
 * seconds), which goes on for later requests.
 */
const NAMES_WAIT_MS = 500;

/** From how many letters on the names that hold the typed text anywhere are offered, not only those starting with it. */
const ANYWHERE_FROM = 3;

/** The running command of each file, a promise of `{ index, text }`, or of null when it printed nothing. */
const running = new Map();

/**
 * Register the provider, whose items VS Code sorts together with completion.js's.
 *
 * @param context - the extension's context.
 */
function registerUnimported(context) {
    const provider = { provideCompletionItems: (document, position) => ready(document, false,
        () => unimportedItems(document, position)), resolveCompletionItem: resolve };
    context.subscriptions.push(vscode.languages.registerCompletionItemProvider({ language: 'cove', scheme: 'file' },
        provider));
}

/**
 * The names other modules declare that match the word before the cursor and are not in scope, an item per name and
 * module, none while no check may run (check.js). The list is incomplete, so that VS Code asks again at the next
 * letter, while the word is shorter than ANYWHERE_FROM, and empty when the names take longer than NAMES_WAIT_MS or the
 * document has changed elsewhere since they were asked for, as its imports may have.
 *
 * @returns a promise of the list, or of undefined where no name is offered.
 */
async function unimportedItems(document, position) {
    const found = entryOf(document);
    const word = scopeWord(found, document, position);

    if (!word || !vscode.workspace.isTrusted || !vscode.workspace.getConfiguration('cove').get('checkOnSave')) {
        return undefined;
    }

    const start = document.offsetAt(position) - word.length;
    let timer = null;
    const late = new Promise(done => (timer = setTimeout(done, NAMES_WAIT_MS, null)));
    const names = await Promise.race([namesFor(document), late]);
    clearTimeout(timer);

    if (!names || !sameAround(names.text, document.getText(), start)) {
        return new vscode.CompletionList([], true);
    }

    const inScope = scopeNames(found, document.uri.fsPath, position);
    const typed = word.toLowerCase();
    const matches = name => (word.length < ANYWHERE_FROM ? name.toLowerCase().startsWith(typed)
        : name.toLowerCase().includes(typed));

    // No import lists a name with `__` (spec 3.6).
    const wanted = e => matches(e.name) && !inScope.has(e.name) && !e.name.includes('__');

    return new vscode.CompletionList(itemsOf(names, start, document, wanted, spaceAt(document, position)),
        word.length < ANYWHERE_FROM);
}

/** Whether the texts `then` and `now` differ in nothing but the word that starts at `start` in both. */
function sameAround(then, now, start) {
    const around = text => [text.slice(0, start), text.slice(start).replace(/^\w*/, '')];

    return around(then).join('\0') === around(now).join('\0');
}

/**
 * What `cove check --names` prints for a document, unsaved text included; a request made while the command runs for the
 * document gets that run's answer.
 *
 * @returns a promise of `{ index, text }`, the parsed lines and the document's text they are for, or of null.
 */
function namesFor(document) {
    const file = document.uri.fsPath;

    if (!running.has(file)) {
        const text = document.getText();
        const target = checkTarget(file);
        const args = target.args.flatMap(arg => (arg === '--index' ? ['--names', file] : [arg]));
        const read = run => (run.stdout ? { index: parseIndex(target.cwd, run.stdout, run.texts), text } : null);

        running.set(file, checkWith({ ...target, args }, new Map()).then(read, () => null)
            .finally(() => running.delete(file)));
    }

    return running.get(file);
}

/**
 * The items of the exported names `wanted` takes: what completion.js makes of each, with the module beside the name,
 * what the file writes before the name, and the edit of its import. Equal matches sort after the names in scope, then
 * by the name's length, the name, and the module's number of segments and path. A name whose edit lies past the typed
 * word is left out.
 *
 * @param names - from namesFor.
 * @param start - the typed word's offset, up to which the document is the text the names are for.
 * @param space - what follows a chosen type (spaceAt).
 */
function itemsOf({ index, text }, start, document, wanted, space) {
    const [placed, starts] = [bytePlaces(text), textOf('', text).starts];
    const members = new Map();

    for (const [file, reach] of index.reaches) {
        const module = index.modules.get(file);
        const { line, character } = placed(reach.offset);
        const at = starts[line] + character;

        if (at <= start) {
            for (const e of (index.exports.get(file) ?? []).filter(wanted)) {
                members.set(`${e.name}\0${module}`, { ...e, rank: 0, module, reach, at });
            }
        }
    }

    const items = itemsFrom(index, members, space, document.uri.fsPath);

    return [...members.values()].map((member, n) => withImport(items[n], member, document));
}

/** An item of itemsFrom's for `member`, with its module, its order and what reaches its module (itemsOf). */
function withImport(item, { name, module, reach, at }, document) {
    const inserted = item.insertText ?? name;
    const order = [String(name.length).padStart(3, '0'), name, String(module.split('::').length).padStart(2, '0'), module];

    return Object.assign(item, {
        label: { label: name, description: module },
        filterText: name,
        sortText: `9${order.join(' ')}`, // completion.js's ranks start with 0
        insertText: typeof inserted === 'string' ? reach.qualifier + inserted
            : new vscode.SnippetString(reach.qualifier + inserted.value),
        additionalTextEdits: reach.text ? [vscode.TextEdit.insert(document.positionAt(at),
            reach.text.replace('*', () => name))] : [],
    });
}

module.exports = { registerUnimported, unimportedItems };
