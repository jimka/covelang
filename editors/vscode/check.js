// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Diagnostics on save: `cove check --index` on the saved file's project, or on the file alone, with its errors and
// warnings shown in the editor and the Problems view (docs/build.md, Checking), and its index given to index.js.
'use strict';

const childProcess = require('child_process');
const fs = require('fs');
const path = require('path');
const vscode = require('vscode');

/** A located diagnostic of cove: path, line, column in bytes from 1, severity and message, one per line. */
const DIAGNOSTIC = /^([^\s:][^:]*):(\d+):(\d+): (error|warning|note): (.*)$/gm;

/** cove's severities as VS Code's. */
const SEVERITIES = {
    error: vscode.DiagnosticSeverity.Error,
    warning: vscode.DiagnosticSeverity.Warning,
    note: vscode.DiagnosticSeverity.Information,
};

/**
 * Check each .cove file when it is saved, in a trusted workspace, unless `cove.checkOnSave` is off, and each open file
 * of a target no check has ended for, when it opens and after each check. A save replaces what the last check of the
 * same target reported, and stops that check if it is still running.
 *
 * @param context - the extension's context.
 * @param index - index.js's store, which takes each check's index.
 */
function registerCheckOnSave(context, index) {
    const collection = vscode.languages.createDiagnosticCollection('cove');
    // target key -> { child, files, failure }: its running check, and the files and the failure its last check showed
    const checks = new Map();
    const enabled = document => vscode.workspace.getConfiguration('cove').get('checkOnSave') &&
        vscode.workspace.isTrusted && document.languageId === 'cove' && document.uri.scheme === 'file';

    const onSave = document => {
        if (enabled(document)) {
            runCheck(checkTarget(document.uri.fsPath), collection, checks, index);
        }
    };

    // A file of a target no check has ended for, with none running, is checked when it opens, so that navigation works,
    // and after each check ends, since that check may have held the project's slot or replaced the target's check.
    const onOpen = document => {
        const target = enabled(document) ? checkTarget(document.uri.fsPath) : null;

        if (target && !index.has(target) && !checks.get(target.key)?.child) {
            runCheck(target, collection, checks, index);
        }
    };

    const stopAll = () => {
        for (const check of checks.values()) {
            check.child?.kill();
        }
    };

    context.subscriptions.push(collection, vscode.workspace.onDidSaveTextDocument(onSave), { dispose: stopAll },
        vscode.workspace.onDidOpenTextDocument(onOpen),
        index.onDidChange(() => vscode.workspace.textDocuments.forEach(onOpen)),
        vscode.workspace.onDidGrantWorkspaceTrust(() => vscode.workspace.textDocuments.forEach(onOpen)));
    vscode.workspace.textDocuments.forEach(onOpen);
}

/**
 * What a check of a saved file runs. A file under a project's `source/` checks the project, in the project's
 * directory, and a test file (`*_test.cove`), or any file of a library (a project without `source/main.cove`), checks
 * its test build; any other file is checked alone, in its directory.
 *
 * @param file - the saved file's absolute path.
 * @returns `key`, the same for every file of one target, `cwd` and cove's arguments, `args`.
 */
function checkTarget(file) {
    for (let dir = path.dirname(file); dir !== path.dirname(dir); dir = path.dirname(dir)) {
        if (!fs.existsSync(path.join(dir, 'cove.project'))) {
            continue;
        }

        if (file.startsWith(path.join(dir, 'source') + path.sep)) {
            const tests = file.endsWith('_test.cove') || !fs.existsSync(path.join(dir, 'source', 'main.cove'));

            return { key: dir, cwd: dir, args: tests ? ['check', '--tests', '--index'] : ['check', '--index'] };
        }

        break;
    }

    return { key: file, cwd: path.dirname(file), args: ['check', '--index', path.basename(file)] };
}

/**
 * Run one check, replacing the target's running one, and show its diagnostics when it ends. A check that fails without
 * a located diagnostic is reported in a message instead, once: the same failure again stays quiet until a check
 * succeeds or fails otherwise. Status 2, a command line cove rejects, means a cove older than this extension, such as
 * one without `check` or `--index`, and says so.
 *
 * @param target - what to check, from checkTarget.
 * @param collection - the extension's diagnostics.
 * @param checks - the state of each target.
 * @param index - index.js's store, which takes the check's index.
 */
function runCheck(target, collection, checks, index) {
    const check = checks.get(target.key) ?? { child: null, files: [], failure: null };
    const cove = vscode.workspace.getConfiguration('cove').get('path');
    const child = childProcess.spawn(cove, target.args, { cwd: target.cwd });
    const stderr = [];
    const stdout = [];

    check.child?.kill();
    check.child = child;
    checks.set(target.key, check);
    child.stderr.on('data', chunk => stderr.push(chunk));
    child.stdout.on('data', chunk => stdout.push(chunk));

    // A cove that cannot start reports here, and its close event then finds the check no longer current.
    child.on('error', error => {
        if (check.child === child) {
            check.child = null;
            vscode.window.showWarningMessage(`cove check: ${error.message} (setting cove.path)`);
        }
    });

    child.on('close', status => {
        if (check.child !== child) {
            return; // a later save replaced this check
        }

        check.child = null;
        index.update(target, Buffer.concat(stdout).toString());

        const text = Buffer.concat(stderr).toString();
        const found = parseDiagnostics(target.cwd, text);
        // Status 2 is a command line cove rejects, which only a cove older than this extension does.
        const failure = status === 2
            ? `${cove} rejects this command line, so it is older than this extension; set cove.path to a cove built ` +
              'from the same checkout'
            : status !== 0 && found.size === 0 ? text.split('\n')[0] || `status ${status}` : null;

        if (failure && failure !== check.failure) {
            vscode.window.showWarningMessage(`cove ${target.args.join(' ')}: ${failure}`);
        }

        check.failure = failure;

        if (failure) {
            return;
        }

        for (const file of check.files) {
            collection.delete(vscode.Uri.file(file));
        }

        for (const [file, diagnostics] of found) {
            collection.set(vscode.Uri.file(file), diagnostics);
        }

        check.files = [...found.keys()];
    });
}

/**
 * The located diagnostics in cove's output, by absolute file. A range covers the word at the reported column, or one
 * character; cove counts bytes, VS Code UTF-16 units, so the column is converted with the line's text.
 *
 * @param cwd - the directory the paths are relative to.
 * @param text - cove's stderr.
 * @returns a Map from each file to its diagnostics, in cove's order.
 */
function parseDiagnostics(cwd, text) {
    const found = new Map();
    const lines = new Map(); // file -> its lines, read once

    for (const match of text.matchAll(DIAGNOSTIC)) {
        const file = path.resolve(cwd, match[1]);

        if (!lines.has(file)) {
            lines.set(file, readLines(file));
        }

        const line = Number(match[2]) - 1;
        const lineText = lines.get(file)[line] ?? '';
        const start = Buffer.from(lineText).subarray(0, Number(match[3]) - 1).toString().length;
        const word = /^\w+/.exec(lineText.slice(start));
        const range = new vscode.Range(line, start, line, start + (word ? word[0].length : 1));
        const diagnostic = new vscode.Diagnostic(range, match[5], SEVERITIES[match[4]]);
        diagnostic.source = 'cove';

        if (!found.has(file)) {
            found.set(file, []);
        }

        found.get(file).push(diagnostic);
    }

    return found;
}

/**
 * The lines of a file as saved, or none when it cannot be read.
 *
 * @param file - an absolute path.
 * @returns the file's lines, without their line ends.
 */
function readLines(file) {
    try {
        return fs.readFileSync(file, 'utf8').split('\n');
    } catch {
        return [];
    }
}

module.exports = { registerCheckOnSave, checkTarget, parseDiagnostics, readLines };
