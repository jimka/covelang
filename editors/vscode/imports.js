// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Unused imports (docs/editors.md): the `unused` lines of the index, each an import, an entry of its list or its
// `{ * }` that the file does not use, shown faded as hints, with a quick fix each and "Remove all unused imports" for
// Organize Imports, the edits computed from the document's text; a status bar item while the active file's index
// judged no import because the program had errors; and the import a C name that is not visible needs, from the
// index's `hidden` lines, as the quick fix of its warning.
'use strict';

const vscode = require('vscode');
const { entryOf, placeKey } = require('./index');

/** The start of an import statement: its path, then the alias after `as`, if any. */
const IMPORT = /^(?:export\s+)?import\s+([\w:]+)(?:\s+as\s+(\w+))?/;

/** An entry of an import's list: `*`, or a name with its alias. */
const ENTRY = /\*|\w+(?:\s+as\s+\w+)?/g;

/**
 * Register the hints, their code actions and the status bar item, refreshed when an index changes, when a document
 * opens or changes, and when the active editor changes.
 *
 * @param context - the extension's context.
 * @param index - index.js's store, whose `onDidChange` fires after each check.
 */
function registerUnusedImports(context, index) {
    const collection = vscode.languages.createDiagnosticCollection('cove-unused');
    const item = vscode.window.createStatusBarItem(vscode.StatusBarAlignment.Left);
    item.command = 'workbench.actions.view.problems';
    item.tooltip = 'Cove shows unused imports again once the program checks without errors';

    const refresh = document => {
        if (document.languageId === 'cove' && document.uri.scheme === 'file') {
            collection.set(document.uri, unusedIn(document).map(diagnosticOf));
        }
    };

    // Shown while the active Cove file has an import and its index is paused, with the error count; not while the
    // index is kept, which index.js's item says, with why.
    const showPause = () => {
        const document = vscode.window.activeTextEditor?.document;
        const index = document && entryOf(document)?.index;
        const paused = /^\s*import\b/m.test(document?.getText() ?? '') && !index?.kept && index?.paused;
        item.text = `$(eye-closed) Unused imports paused: ${paused} error${paused === 1 ? '' : 's'}`;

        if (paused) {
            item.show();
        } else {
            item.hide();
        }
    };

    const kinds = [vscode.CodeActionKind.QuickFix, vscode.CodeActionKind.SourceOrganizeImports];

    context.subscriptions.push(collection, item,
        index.onDidChange(() => {
            vscode.workspace.textDocuments.forEach(refresh);
            showPause();
        }),
        vscode.window.onDidChangeActiveTextEditor(showPause),
        vscode.workspace.onDidOpenTextDocument(refresh),
        vscode.workspace.onDidChangeTextDocument(event => refresh(event.document)),
        vscode.workspace.onDidCloseTextDocument(document => collection.delete(document.uri)),
        vscode.languages.registerCodeActionsProvider({ language: 'cove', scheme: 'file' },
            { provideCodeActions: actionsFor }, { providedCodeActionKinds: kinds }));
}

/** The findings of a document, from its index's `unused` lines on lines not edited since; none while paused or kept. */
function unusedIn(document) {
    const found = entryOf(document);
    const places = found && !found.index.paused && !found.index.kept ? found.index.unused.get(document.uri.fsPath) ?? []
        : [];
    const now = places.map(place => ({ ...place, line: found.mapping.toCurrent(place.line) }));

    return findingsIn(document.getText().split('\n'), now.filter(place => place.line >= 0));
}

/** The name an import binds: its alias, else its path's last segment; from IMPORT's match. */
function bindingOf(head) {
    return head[2] ?? head[1].split('::').pop();
}

/**
 * The findings at places of a document's lines: a place whose text no longer starts an import, or whose entry is gone,
 * gives none; a statement with a comment inside gets its diagnostic on its first line, with no statement and no fix.
 *
 * @param places - `{ line, character, name }`, name '' for the whole import and '*' for its `{ * }`.
 * @returns `{ statement, name, from, to, message, title }`, `from` and `to` the range as `{ line, character }`.
 */
function findingsIn(lines, places) {
    return places.flatMap(({ line, character, name }) => {
        const head = IMPORT.exec(lines[line]?.slice(character) ?? '');
        const statement = statementAt(lines, line, character);
        const entry = statement?.entries.find(each => nameOf(each) === name);

        if (!head || (statement && name && !entry)) {
            return [];
        }

        const binding = bindingOf(head);

        const [from, to] = !statement ? [{ line, character }, { line, character: lines[line].length }]
            : entry ? [statement.at(entry.start), statement.at(entry.end)]
                : [statement.at(0), statement.at(statement.body.length)];

        const [message, title] = !name
            ? [`'${binding}' is imported but never used`, `Remove unused import '${binding}'`]
            : name === '*' ? [`no name that '*' brings from '${binding}' is used`, "Remove '{ * }'"]
                : [`'${name}' is listed but never used`, `Remove '${name}' from the import`];

        return [{ statement, name, from, to, message, title }];
    });
}

/** An entry's name: its text up to the first blank, before `as`. */
function nameOf(entry) {
    return entry.text.split(/\s/)[0];
}

/**
 * The import statement that starts at a place, read up to its `;`; null when the text there starts no import, has no
 * `;` or has a comment before it.
 *
 * @returns `{ body, open, close, entries, at, binding, line, start, endLine }`: the text through `;`, the indexes of
 * `{` and `}` in it (-1 without a list), the entries between them as `{ text, start, end }` indexes into `body`, a
 * function turning such an index into the document's `{ line, character }`, the name the import binds, and its first
 * line, start and last line.
 */
function statementAt(lines, line, character) {
    let body = lines[line]?.slice(character) ?? '';
    let endLine = line;

    while (!body.includes(';') && endLine + 1 < lines.length) {
        body += `\n${lines[++endLine]}`;
    }

    const head = IMPORT.exec(body);
    const semicolon = body.indexOf(';');

    if (!head || semicolon < 0 || /\/[*/]/.test(body.slice(0, semicolon))) {
        return null;
    }

    body = body.slice(0, semicolon + 1);
    const open = body.indexOf('{');
    const close = open < 0 ? -1 : body.indexOf('}', open);

    const entries = open < 0 ? [] : [...body.slice(open + 1, close).matchAll(ENTRY)].map(match => ({ text: match[0],
        start: open + 1 + match.index, end: open + 1 + match.index + match[0].length }));

    const at = index => {
        const before = body.slice(0, index).split('\n');
        const column = (before.length === 1 ? character : 0) + before.at(-1).length;

        return { line: line + before.length - 1, character: column };
    };

    return { body, open, close, entries, at, binding: bindingOf(head), line, start: character,
        endLine: at(body.length).line };
}

/**
 * The spans that remove entries of a statement, or the whole statement: an entry before the last kept one with the
 * blanks up to the next; the entries after the last kept one from the end of that one, so that a trailing comma stays;
 * the list, from the end of the text before `{`, when none is kept.
 *
 * @param names - the names of the entries to remove, `*` for `{ * }`; null for the whole import.
 * @returns `{ from, to }` places as `{ line, character }`, which do not overlap.
 */
function removal(lines, statement, names) {
    if (!names) {
        return wholeRemoval(lines, statement);
    }

    const { entries, at } = statement;
    const kept = entries.filter(entry => !names.includes(nameOf(entry)));
    const span = (from, to) => ({ from: at(from), to: at(to) });

    if (kept.length === 0) {
        return [span(statement.body.slice(0, statement.open).trimEnd().length, statement.close + 1)];
    }

    const last = entries.indexOf(kept.at(-1));
    const spans = entries.slice(0, last).flatMap((entry, n) => (kept.includes(entry) ? [] :
        [span(entry.start, entries[n + 1].start)]));

    return last < entries.length - 1 ? [...spans, span(entries[last].end, entries.at(-1).end)] : spans;
}

/**
 * The span of a whole import: its lines, when only blanks come before it on its first line and only blanks or a `//`
 * comment after its `;`; else the statement with the blanks after it.
 */
function wholeRemoval(lines, statement) {
    const end = statement.at(statement.body.length);
    const rest = lines[end.line].slice(end.character);

    if (!/^\s*$/.test(lines[statement.line].slice(0, statement.start)) || !/^\s*(\/\/.*)?$/.test(rest)) {
        return [{ from: statement.at(0), to: { line: end.line, character: end.character + rest.length -
            rest.trimStart().length } }];
    }

    // On the last line there is no next line to delete up to, so its end is the end.
    const to = end.line + 1 < lines.length ? { line: end.line + 1, character: 0 }
        : { line: end.line, character: lines[end.line].length };

    return [{ from: { line: statement.line, character: 0 }, to }];
}

/**
 * A quick fix for each finding the range meets, "Remove all unused imports" over every finding with a fix, and an
 * import of the module that exposes each C name a `cove` diagnostic of the range says is not visible.
 */
function actionsFor(document, range, context) {
    const lines = document.getText().split('\n');
    const findings = unusedIn(document).filter(finding => finding.statement);
    const imports = context.diagnostics.filter(d => d.source === 'cove').flatMap(d => importFor(document, lines, d));
    const actions = findings.filter(finding => rangeOf(finding).intersection(range)).map(finding => {
        const action = new vscode.CodeAction(finding.title, vscode.CodeActionKind.QuickFix);
        action.edit = editOf(document.uri, lines, [finding]);
        action.diagnostics = context.diagnostics.filter(d => d.message === finding.message &&
            d.range.start.line === finding.from.line && d.range.start.character === finding.from.character);
        action.isPreferred = true;

        return action;
    });

    if (findings.length > 0) {
        const all = new vscode.CodeAction('Remove all unused imports', vscode.CodeActionKind.SourceOrganizeImports);
        all.edit = editOf(document.uri, lines, findings);
        actions.push(all);
    }

    return [...imports, ...actions];
}

/**
 * The quick fix `Import '<module>'` for a diagnostic at a `hidden` place of the document's index: `import <module>;` on
 * a line after the file's last import statement, else before its first line; none for another diagnostic.
 */
function importFor(document, lines, diagnostic) {
    const found = entryOf(document);
    const { line, character } = diagnostic.range.start;
    const at = found && { file: document.uri.fsPath, line: found.mapping.toSaved(line), character };
    const module = at && found.index.hidden.get(placeKey(at));

    if (!module) {
        return [];
    }

    const last = lines.map((text, n) => [IMPORT.test(text.trimStart()), n]).filter(([starts]) => starts).at(-1)?.[1];
    const statement = last === undefined ? null : statementAt(lines, last, lines[last].search(/\S/));
    const after = statement ? statement.endLine + 1 : last === undefined ? 0 : last + 1;
    const action = new vscode.CodeAction(`Import '${module}'`, vscode.CodeActionKind.QuickFix);
    action.edit = new vscode.WorkspaceEdit();
    action.edit.insert(document.uri, new vscode.Position(after, 0), `import ${module};\n`);
    action.diagnostics = [diagnostic];
    action.isPreferred = true;

    return [action];
}

/** The edit removing findings, those of one statement in one `removal`, so that no two deletions overlap. */
function editOf(uri, lines, findings) {
    const edit = new vscode.WorkspaceEdit();
    const groups = new Map(); // a statement's line and start -> its findings

    for (const finding of findings) {
        const key = `${finding.statement.line}:${finding.statement.start}`;
        groups.set(key, [...(groups.get(key) ?? []), finding]);
    }

    for (const group of groups.values()) {
        const names = group.some(finding => !finding.name) ? null : group.map(finding => finding.name);

        for (const { from, to } of removal(lines, group[0].statement, names)) {
            edit.delete(uri, new vscode.Range(from.line, from.character, to.line, to.character));
        }
    }

    return edit;
}

/** A finding's range in the document. */
function rangeOf(finding) {
    return new vscode.Range(finding.from.line, finding.from.character, finding.to.line, finding.to.character);
}

/** A finding as a hint tagged unnecessary, which VS Code shows faded and the Problems view leaves out. */
function diagnosticOf(finding) {
    const diagnostic = new vscode.Diagnostic(rangeOf(finding), finding.message, vscode.DiagnosticSeverity.Hint);
    diagnostic.tags = [vscode.DiagnosticTag.Unnecessary];
    diagnostic.source = 'cove';

    return diagnostic;
}

module.exports = { registerUnusedImports, findingsIn, statementAt, removal };
