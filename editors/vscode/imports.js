// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Unused imports (docs/editors.md): the `unused` lines of the index, each an import, an entry of its list or its
// `{ * }` that the file does not use, shown faded as hints, with a quick fix each and "Remove all unused imports" for
// Organize Imports, the edits computed from the places of the index's `importstmt` and `importentry` lines; a status
// bar item while the active file's index judged no import because the program had errors; and the import a C name
// that is not visible needs, from the index's `hidden` lines, as the quick fix of its warning.
'use strict';

const vscode = require('vscode');
const { entryOf, placeKey } = require('./index');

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
        const statements = index?.statements.get(document.uri.fsPath) ?? [];
        const paused = statements.length > 0 && !index.kept && index.paused;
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

/** The findings of a document, from its index's `unused` lines; none while paused or kept. */
function unusedIn(document) {
    const found = entryOf(document);
    const index = found?.index;
    const places = found && !index.paused && !index.kept ? index.unused.get(document.uri.fsPath) ?? [] : [];

    return findingsIn(index?.statements.get(document.uri.fsPath) ?? [], places, found?.mapping);
}

/**
 * The findings at places of unused imports, each in the statement that starts there, and only while every line of that
 * statement maps to the document with one shift (lineMapping), its places moved by it; a place whose statement or
 * entry the index does not hold gives none.
 *
 * @param statements - the file's import statements (parseIndex's `statements`).
 * @param places - `{ line, character, name }`, name '' for the whole import and '*' for its `{ * }`.
 * @param mapping - lineMapping's, from the lines the check read to the document's.
 * @returns `{ statement, name, from, to, message, title }`, the statement with its places moved, `from` and `to` the
 * range as `{ line, character }`.
 */
function findingsIn(statements, places, mapping) {
    return places.flatMap(({ line, character, name }) => {
        const held = statements.find(each => each.start.line === line && each.start.character === character);
        const statement = held && moved(held, mapping);
        const entry = statement?.entries.find(each => each.name === name);

        if (!statement || (name && !entry)) {
            return [];
        }

        const { binding } = statement;
        const [from, to] = entry ? [entry.start, entry.end] : [statement.start, after(statement.end)];

        const [message, title] = !name
            ? [`'${binding}' is imported but never used`, `Remove unused import '${binding}'`]
            : name === '*' ? [`no name that '*' brings from '${binding}' is used`, "Remove '{ * }'"]
                : [`'${name}' is listed but never used`, `Remove '${name}' from the import`];

        return [{ statement, name, from, to, message, title }];
    });
}

/**
 * A statement with its places moved to the document, when every line from its start to its `;` keeps one shift
 * through `mapping`; null when one of them was edited, or lines were added or removed between them.
 */
function moved(statement, mapping) {
    const shift = mapping.toCurrent(statement.start.line) - statement.start.line;
    const lines = [...Array(statement.end.line - statement.start.line + 1).keys()].map(n => statement.start.line + n);

    if (lines.some(line => mapping.toCurrent(line) !== line + shift || mapping.toCurrent(line) < 0)) {
        return null;
    }

    const move = place => place && { line: place.line + shift, character: place.character };

    return { ...statement, ...Object.fromEntries(['start', 'pathStart', 'pathEnd', 'headEnd', 'open', 'close', 'end']
        .map(key => [key, move(statement[key])])), entries: statement.entries.map(entry => ({ ...entry,
        start: move(entry.start), end: move(entry.end) })) };
}

/** The place after a one-character token's, as after a `;` or `}`. */
function after(place) {
    return { line: place.line, character: place.character + 1 };
}

/**
 * The spans that remove entries of a statement, or the whole statement: an entry before the last kept one with what
 * stands up to the next; the entries after the last kept one from the end of that one, so that a trailing comma stays;
 * the list, from the end of what stands before `{`, when none is kept.
 *
 * @param statement - a finding's, with its places in the document.
 * @param names - the names of the entries to remove, `*` for `{ * }`; null for the whole import.
 * @returns `{ from, to }` places as `{ line, character }`, which do not overlap.
 */
function removal(lines, statement, names) {
    if (!names) {
        return wholeRemoval(lines, statement);
    }

    const { entries } = statement;
    const kept = entries.filter(entry => !names.includes(entry.name));

    if (kept.length === 0) {
        return [{ from: statement.headEnd, to: after(statement.close) }];
    }

    const last = entries.indexOf(kept.at(-1));
    const spans = entries.slice(0, last).flatMap((entry, n) => (kept.includes(entry) ? [] :
        [{ from: entry.start, to: entries[n + 1].start }]));

    return last < entries.length - 1 ? [...spans, { from: entries[last].end, to: entries.at(-1).end }] : spans;
}

/**
 * The span of a whole import: its lines, when only blanks come before it on its first line and only blanks or a `//`
 * comment after its `;`; else the statement with the blanks after it.
 */
function wholeRemoval(lines, statement) {
    const end = after(statement.end);
    const rest = lines[end.line].slice(end.character);

    const alone = /^\s*$/.test(lines[statement.start.line].slice(0, statement.start.character));

    if (!alone || !/^\s*(\/\/.*)?$/.test(rest)) {
        return [{ from: statement.start, to: { line: end.line, character: end.character + rest.length -
            rest.trimStart().length } }];
    }

    // On the last line there is no next line to delete up to, so its end is the end.
    const to = end.line + 1 < lines.length ? { line: end.line + 1, character: 0 }
        : { line: end.line, character: lines[end.line].length };

    return [{ from: { line: statement.start.line, character: 0 }, to }];
}

/**
 * A quick fix for each finding the range meets, "Remove all unused imports" over every finding with a fix, and an
 * import of the module that exposes each C name a `cove` diagnostic of the range says is not visible.
 */
function actionsFor(document, range, context) {
    const lines = document.getText().split('\n');
    const findings = unusedIn(document);
    const imports = context.diagnostics.filter(d => d.source === 'cove').flatMap(d => importFor(document, d));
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
 * the line after the `;` of the file's last import statement, else before its first line; none for another diagnostic,
 * or while the line of that `;` was edited since the check.
 */
function importFor(document, diagnostic) {
    const found = entryOf(document);
    const { line, character } = diagnostic.range.start;
    const at = found && { file: document.uri.fsPath, line: found.mapping.toSaved(line), character };
    const module = at && found.index.hidden.get(placeKey(at));

    if (!module) {
        return [];
    }

    const last = (found.index.statements.get(document.uri.fsPath) ?? []).at(-1);
    const end = last ? found.mapping.toCurrent(last.end.line) : -1; // the line of its `;` now

    if (last && end < 0) {
        return [];
    }

    const action = new vscode.CodeAction(`Import '${module}'`, vscode.CodeActionKind.QuickFix);
    action.edit = new vscode.WorkspaceEdit();
    action.edit.insert(document.uri, new vscode.Position(last ? end + 1 : 0, 0), `import ${module};\n`);
    action.diagnostics = [diagnostic];
    action.isPreferred = true;

    return [action];
}

/** The edit removing findings, those of one statement in one `removal`, so that no two deletions overlap. */
function editOf(uri, lines, findings) {
    const edit = new vscode.WorkspaceEdit();
    const groups = new Map(); // a statement's line and start -> its findings

    for (const finding of findings) {
        const key = `${finding.statement.start.line}:${finding.statement.start.character}`;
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

module.exports = { registerUnusedImports, findingsIn, removal };
