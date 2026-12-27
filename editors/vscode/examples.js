// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Go to definition on the names in the `cove` fences of comments, such as a doc comment's `Example:`, and links on them
// in hover: cove checks an example's own text as the entry of a program (`cove check --index --entry`,
// docs/build/editor-index.md) and says what each of its names is.
'use strict';

const path = require('path');
const vscode = require('vscode');
const { checkTarget, checkWith, checksAllowed, readLines, realPath } = require('./check');
const { commentLines, currentLines, lineMapping, parseIndex } = require('./index');

/** The file an example is checked as, in its comment's source root: never on disk, as cove gets its text on stdin. */
const EXAMPLE_FILE = 'cove_doc_example.cove';

/**
 * How long a hover waits for an example's names: longer than most checks, about half a second, and short enough that
 * the hover does not seem to fail. After it the example shows without links, which the next hover has.
 */
const HOVER_WAIT_MS = 1000;

/** The theme's nearest colours, as VS Code tells no extension its token colours. */
const [YELLOW, CYAN, BLUE] = ['charts-yellow', 'terminal-ansiCyan', 'symbolIcon-variableForeground'];

/** The colour of a name's kind (the index's), of `word`, a keyword, and of TOKEN's groups; BLUE for any other name. */
const COLOURS = { function: YELLOW, method: YELLOW, macro: YELLOW, namespace: CYAN, struct: CYAN, enum: CYAN,
    type: CYAN, interface: CYAN, typeParameter: CYAN, word: 'debugTokenExpression-boolean', comment: 'charts-green',
    string: 'debugTokenExpression-string', number: 'debugTokenExpression-number' };

/** A token of a line of Cove, or one other character; it decides colours only, as cove says what each name is. */
const TOKEN = /(?<comment>\/\/.*)|(?<string>"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*')|(?<number>\d[\w.']*)|\w+|[^]/g;

/** The names of the examples asked for, by file and text, as promises; none once a document or a setting changes. */
const answers = new Map();

/** Register go to definition in examples, and their links with `index`, index.js's store, whose hover shows them. */
function registerExamples(context, index) {
    const selector = { language: 'cove', scheme: 'file' };
    const forget = () => answers.clear();
    index.useLinks(linkExamples);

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
 * The `cove` fences that a doc comment of a file's `lines` shows (`doc`, for commentLines), by default of all its
 * comments as the file is now, each `{ file, first, opening, code }`: `first` its first line inside the fence,
 * `opening` the text of the line before it, and `code` its lines, each its `text` without the comment's marker and the
 * column it starts `at`.
 */
function examplesOf(file, lines = currentLines(file), doc = undefined) {
    const whole = { line: 0, character: 0, endLine: lines.length - 1, end: lines.at(-1)?.length };
    const examples = [];
    let open = null;

    commentLines(lines, lines.length ? doc ?? whole : undefined).forEach(({ text, language, line }, n, all) => {
        open = language !== 'cove' ? null
            : open ?? examples[examples.push({ file, first: line, opening: all[n - 1]?.text.trim(), code: [] }) - 1];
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
 * @returns a promise of `names`, the records, then the words (parseIndex), in the example's text, and `read`, the text
 * that the check read of each file they point to; none if no text gives an index. A target in the example is a place of
 * the comment's file, and one in a file the editor knows by another path, as std's through build/lib, a place of that.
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
            const entered = parseIndex(cwd, run.stdout, run.texts).get(checked);
            const names = [...entered?.records ?? [], ...entered?.words ?? []].filter(written)
                .map(record => ({ ...record, target: placed(record.target) }));
            const files = names.filter(({ target }) => target).map(({ target }) => target.file);

            return { names, read: new Map(files.map(each => [each,
                run.texts.get(each) ?? readLines(each).join('\n')])) };
        }
    }

    return { names: [], read: new Map() };
}

/**
 * What a hover shows for `text`, its MarkdownString, with links on the names of its examples (index.js's useLinks):
 * a promise, or undefined, at once, when it holds no example of a Cove file that the file still has. `docs` are the
 * ranges of the doc comments in the text, in order, in the lines `index` read.
 */
function linkExamples(text, index, docs) {
    const examples = docs.filter(({ file }) => index.has(file)).flatMap(doc => {
        const { toCurrent } = lineMapping(index.get(doc.file).lines, currentLines(doc.file));
        // Its first line now, when its lines are still there one after another, else -1.
        const placed = ({ first, code }) =>
            (code.every((_, n) => toCurrent(first + n) === toCurrent(first) + n) ? toCurrent(first) : -1);

        return examplesOf(doc.file, index.get(doc.file).lines, doc).map(each => ({ ...each, first: placed(each) }));
    }).map(example => ({ ...example, fence: [example.opening, ...example.code.map(({ text }) => text), '```']
        .join('\n') }))
        .filter(({ fence }) => text.value.includes(fence));

    return examples.some(({ first }) => first >= 0) ? withLinks(text, examples) : undefined;
}

/** The Markdown around the examples with a target within HOVER_WAIT_MS, and those as linkedCode; the text for none. */
async function withLinks(text, examples) {
    const late = new Promise(resolve => setTimeout(resolve, HOVER_WAIT_MS, []));
    const found = await Promise.all(examples.map(example => (example.first < 0 ? []
        : Promise.race([namesOf(example), late]))));
    const parts = [];
    let [shown, end] = [0, 0]; // the text's length in `parts`, and up to the last example's end, linked or not

    examples.forEach((example, n) => {
        const at = text.value.indexOf(example.fence, end); // -1 for a fence left open
        end = at < 0 ? end : at + example.fence.length;

        if (at >= 0 && found[n].some(({ target }) => target)) {
            parts.push(new vscode.MarkdownString(text.value.slice(shown, at)), linkedCode(example, found[n]));
            shown = end;
        }
    });

    return parts.length ? [...parts, new vscode.MarkdownString(text.value.slice(shown))]
        .filter(({ value }) => value.trim()) : text;
}

/**
 * An example's code as HTML, in the form VS Code's sanitizer lets through: a name with a target is an `a` around the
 * `span` of its colour. The empty Markdown links make VS Code turn those addresses into the remote machine's, as for a
 * window on Windows with the files in WSL, which it does for no address in HTML alone.
 */
function linkedCode({ first, code }, names) {
    const escape = text => text.replace(/[&<>"]/g, c => `&#${c.charCodeAt(0)};`);
    const uris = new Set();
    const shown = ({ 0: token, groups }, line, start) => {
        const name = names.find(each => each.line === line && each.start === start);
        const kind = name ? name.kind ?? 'word' : Object.keys(groups).find(group => groups[group]);
        const written = kind ? `<span style="color:var(--vscode-${COLOURS[kind] ?? BLUE});">${escape(token)}</span>`
            : escape(token);

        if (!name?.target) {
            return written;
        }

        const { file, line: row, character } = name.target;
        const uri = vscode.Uri.file(file).with({ fragment: `${row + 1},${character + 1}` }).toString();
        uris.add(uri);

        return `<a href="${uri}" title="${escape(vscode.workspace.asRelativePath(file))}:${row + 1}">${written}</a>`;
    };
    const lines = code.map(({ text, at }, n) => [...text.matchAll(TOKEN)]
        .map(token => shown(token, first + n, at + token.index)).join(''));
    const links = [...uris].map(uri => `[](${uri})`).join('');
    const html = `<pre>\n${lines.join('\n')}</pre>\n\n${links}`; // HTML drops a line end after <pre>

    return Object.assign(new vscode.MarkdownString(html), { supportHtml: true });
}

module.exports = { registerExamples };
