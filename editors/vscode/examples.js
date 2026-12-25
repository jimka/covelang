// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Go to definition on the names in the `cove` fences of comments, such as a doc comment's `Example:`: cove checks an
// example's own text as the entry of a program (`cove check --index --entry`, docs/build/editor-index.md) and says
// what each of its names is.
'use strict';

const path = require('path');
const vscode = require('vscode');
const { checkTarget, checkWith, checksAllowed, readLines, realPath } = require('./check');
const { commentLines, currentLines, parseIndex } = require('./index');

/** The file an example is checked as, in its comment's source root: never on disk, as cove gets its text on stdin. */
const EXAMPLE_FILE = 'cove_doc_example.cove';

/** The names of the examples asked for, by file and text, as promises; none once a document or a setting changes. */
const answers = new Map();

/**
 * Register go to definition in examples.
 *
 * @param context - the extension's context.
 */
function registerExamples(context) {
    const selector = { language: 'cove', scheme: 'file' };
    const forget = () => answers.clear();

    context.subscriptions.push(vscode.languages.registerDefinitionProvider(selector, { provideDefinition }),
        vscode.workspace.onDidChangeTextDocument(forget), vscode.workspace.onDidSaveTextDocument(forget),
        vscode.workspace.onDidCloseTextDocument(forget), vscode.workspace.onDidChangeConfiguration(forget));
}

/** The declaration of the example's name at the position; null outside an example, or for a name without a target. */
async function provideDefinition(document, position) {
    const { line, character } = position;
    const touches = (start, end) => start <= character && character <= end;
    const example = examplesOf(document.uri.fsPath).find(({ first, code }) => {
        const { text, at } = code[line - first] ?? {};

        return text && touches(at, at + text.length);
    });
    const names = example ? await namesOf(example) : [];
    const target = names.find(name => name.line === line && touches(name.start, name.end))?.target;

    return target ? new vscode.Location(vscode.Uri.file(target.file), new vscode.Range(target.line, target.character,
        target.line, target.character)) : null;
}

/**
 * The `cove` fences in a file's comments, as the file is now, each `{ file, first, code }`: `first` its first line
 * inside the fence, and `code` its lines, each its `text` without the comment's marker and the column it starts `at`.
 */
function examplesOf(file) {
    const lines = currentLines(file);
    const whole = { line: 0, character: 0, endLine: lines.length - 1, end: lines.at(-1)?.length };
    const examples = [];
    let open = null;

    commentLines(lines, lines.length ? whole : undefined).forEach(({ text, language }, line) => {
        open = language === 'cove' ? open ?? examples[examples.push({ file, first: line, code: [] }) - 1] : null;
        open?.code.push({ text, at: lines[line].lastIndexOf(text) });
    });

    return examples;
}

/**
 * The two texts an example may be: a file, and imports up to the first empty line and then a function's body, which
 * starts on the fence's line without imports. Each line keeps its place in the comment's file, as every line before
 * the example is empty and spaces replace the markers, so that cove's places are the file's.
 */
function textsOf({ first, code }) {
    const file = [...Array(first).fill(''), ...code.map(({ text, at }) => ' '.repeat(at) + text)];
    const body = [...file, '}'];
    const imports = code[0].text.trim().startsWith('import ');
    body[imports ? first + code.findIndex(({ text }) => !text) : first - 1] = 'void example() {';

    return [file, body].map(lines => `${lines.join('\n')}\n`);
}

/**
 * The names of an example (checkExample), kept by its file and text while the files they point to read as they did;
 * none where checks are off.
 */
async function namesOf(example) {
    if (!checksAllowed()) {
        return [];
    }

    const key = `${example.file}\n${textsOf(example)[0]}`;
    const kept = answers.get(key);
    const reads = ([file, text]) => currentLines(file).join('\n') === text;

    if (kept && [...(await kept).read].every(reads)) {
        return (await kept).names;
    }

    // Unless another request started a check while this one waited.
    if (!answers.has(key) || answers.get(key) === kept) {
        answers.set(key, checkExample(example));
    }

    return (await answers.get(key)).names;
}

/**
 * The names of an example that cove checks, as its comment's file is checked: with its project's modules and flags,
 * else alone in its directory. Only the text whose form fits parses, so the first that gives an index is the example's,
 * the file before the body; if neither does, both again with `_GNU_SOURCE`, which some C names need.
 *
 * @returns a promise of `names`, the records (parseIndex) in the example's text, and `read`, the text that the check
 * read of each file they point to. A target in the example is a place of the comment's file, and one in a file the
 * editor knows by another path, as std's through build/lib, a place of that. None if neither text gives an index.
 */
async function checkExample(example) {
    const { file, first, code } = example;
    const { key, cwd, args } = checkTarget(file);
    const entry = path.join(key === file ? '' : 'source', EXAMPLE_FILE);
    const checked = path.join(cwd, entry);

    for (const flags of [[], ['--cflag', '-D_GNU_SOURCE']]) {
        const target = { cwd, args: [...args.filter(arg => arg !== '--tests'), '--entry', entry, ...flags] };
        const runs = await Promise.all(textsOf(example).map(text => checkWith(target, new Map([[checked, text]]))
            .catch(() => ({ stdout: '' })))); // a cove that cannot start, which runCheck reports
        const run = runs.find(({ stdout }) => stdout);

        if (run) {
            const known = new Map([...run.texts.keys(), file].map(each => [realPath(each), each])).set(checked, file);
            const placed = to => to && { ...to, file: known.get(realPath(to.file)) ?? to.file };
            // Not the names of the function's head, which is in no line's text.
            const written = ({ line, start, end }) => {
                const { text, at } = code[line - first] ?? {};

                return text && start >= at && end <= at + text.length;
            };
            const names = (parseIndex(cwd, run.stdout, run.texts).get(checked)?.records ?? []).filter(written)
                .map(record => ({ ...record, target: placed(record.target) }));
            const files = names.filter(({ target }) => target).map(({ target }) => target.file);

            return { names, read: new Map(files.map(each => [each,
                run.texts.get(each) ?? readLines(each).join('\n')])) };
        }
    }

    return { names: [], read: new Map() };
}

module.exports = { registerExamples };
