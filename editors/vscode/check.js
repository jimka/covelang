// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Diagnostics as you type and on save: `cove check --index` of the editor's text, unsaved files included, on an edited
// file's project, or on the file alone, with its errors and warnings shown in the editor and the Problems view
// (docs/build.md, Checking), and its index given to index.js.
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
 * How long after a document's last change its check starts: a pause in typing rather than the gap between keys, about
 * 300 ms at 40 words a minute, so that the next key's check rarely stops this one, while a check of a mid-size project
 * (70-80 ms, and 40 ms to read its index) still shows within about half a second of the pause.
 */
const CHECK_DELAY_MS = 300;

/**
 * Check each .cove file, with the text of every unsaved one, CHECK_DELAY_MS after it changes and when it is saved, in
 * a trusted workspace, unless `cove.checkOnSave` is off, and each target of an open file that has no current index,
 * when it opens and after each check. A check makes stale every index holding the file, replaces what the last check
 * of the same build reported, and stops the check its project's slot runs.
 *
 * @param context - the extension's context.
 * @param index - index.js's store, which takes each check's index.
 * @returns `checkNow(target)`, which checks a target at once and gives a promise of the check's end.
 */
function registerCheckOnSave(context, index) {
    const collection = vscode.languages.createDiagnosticCollection('cove');
    const checks = new Map(); // target key -> { child }: the check a project's builds, or a file alone, run in turn
    const reports = new Map(); // keyOf(target) -> { files, failure }: what the build's last check showed
    const enabled = document => vscode.workspace.getConfiguration('cove').get('checkOnSave') &&
        vscode.workspace.isTrusted && document.languageId === 'cove' && document.uri.scheme === 'file';

    const timers = new Map(); // a document's file -> the timer of its check after a change

    // A save, or a pause after a change: check the document's target now, its indexes stale until a check ends.
    const checkDocument = document => {
        const file = document.uri.fsPath;
        clearTimeout(timers.get(file));
        timers.delete(file);

        if (enabled(document)) {
            index.outdate(file);
            runCheck(checkTarget(file), collection, checks, reports, index);
        }
    };

    const onChange = ({ document, contentChanges }) => {
        if (contentChanges.length > 0 && enabled(document)) {
            clearTimeout(timers.get(document.uri.fsPath));
            timers.set(document.uri.fsPath, setTimeout(() => checkDocument(document), CHECK_DELAY_MS));
        }
    };

    // Each target of a file with no current index, with no check running in its slot, is checked when the file opens,
    // so that navigation works, and after each check ends, since that check may have held the slot or replaced it.
    const onOpen = document => {
        for (const target of enabled(document) ? targetsOf(document.uri.fsPath) : []) {
            if (!index.has(target) && !checks.get(target.key)?.child) {
                runCheck(target, collection, checks, reports, index);
            }
        }
    };

    const stopAll = () => {
        for (const check of checks.values()) {
            check.child?.kill();
        }

        timers.forEach(clearTimeout);
    };

    context.subscriptions.push(collection, vscode.workspace.onDidSaveTextDocument(checkDocument), { dispose: stopAll },
        vscode.workspace.onDidChangeTextDocument(onChange), vscode.workspace.onDidOpenTextDocument(onOpen),
        index.onDidChange(() => vscode.workspace.textDocuments.forEach(onOpen)),
        vscode.workspace.onDidGrantWorkspaceTrust(() => vscode.workspace.textDocuments.forEach(onOpen)));
    vscode.workspace.textDocuments.forEach(onOpen);

    return { checkNow: target => runCheck(target, collection, checks, reports, index) };
}

/**
 * What a check of an edited or saved file runs. A file under a project's `source/` checks the project, in the project's
 * directory, and a test file (`*_test.cove`), or any file of a library (a project without `source/main.cove`), checks
 * its test build; any other file is checked alone, in its directory.
 *
 * @param file - the file's absolute path.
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
 * The checks whose index holds a file: its own target, then, for a file under a project's `source/`, the project's
 * other build when it has one: the test build when a `*_test.cove` file is under `source/`, the program when
 * `source/main.cove` exists.
 *
 * @param file - an absolute path.
 * @returns one or two targets, as checkTarget makes them.
 */
function targetsOf(file) {
    const own = checkTarget(file);

    if (own.key === file) {
        return [own]; // a file checked alone
    }

    const source = path.join(own.cwd, 'source');
    const tests = own.args.includes('--tests');
    const other = tests ? fs.existsSync(path.join(source, 'main.cove'))
        : fs.readdirSync(source, { recursive: true }).some(name => name.endsWith('_test.cove'));

    return other ? [own, { ...own, args: tests ? ['check', '--index'] : ['check', '--tests', '--index'] }] : [own];
}

/** One index per check: a project's program and its test build each have one. */
function keyOf(target) {
    return `${target.cwd}\n${target.args.join(' ')}`;
}

/**
 * Run one check, replacing the one its slot runs, and show its diagnostics when it ends, in place of those its build's
 * last check showed. A check that fails without a located diagnostic is reported in a message instead, once: the same
 * failure again stays quiet until a check of that build succeeds or fails otherwise. Status 2, a command line cove
 * rejects, means a cove older than this extension, such as one without `check`, `--index` or `--unsaved`, and says so.
 * Every unsaved Cove document goes to cove on stdin, which checks its text in place of the saved file's.
 *
 * @param target - what to check, from checkTarget or targetsOf.
 * @param collection - the extension's diagnostics.
 * @param checks - the running check of each slot.
 * @param reports - what each build's last check showed.
 * @param index - index.js's store, which takes the check's index.
 * @returns a promise of the check's end, once its index has reached the store, whatever the outcome.
 */
function runCheck(target, collection, checks, reports, index) {
    const check = checks.get(target.key) ?? { child: null };
    const report = reports.get(keyOf(target)) ?? { files: [], failure: null };
    const cove = vscode.workspace.getConfiguration('cove').get('path');
    const run = checkWith(target, new Map());

    check.child?.kill();
    check.child = run.child;
    checks.set(target.key, check);
    reports.set(keyOf(target), report);

    // The second function reports a cove that cannot start.
    return run.then(({ status, stdout, stderr: text, texts }) => {
        if (check.child !== run.child) {
            return; // a later save replaced this check
        }

        check.child = null;
        index.update(target, stdout, texts);

        const found = parseDiagnostics(target.cwd, text, texts);
        // Status 2 is a command line cove rejects, which only a cove older than this extension does.
        const failure = status === 2
            ? `${cove} rejects this command line, so it is older than this extension; set cove.path to a cove built ` +
              'from the same checkout'
            : status !== 0 && found.size === 0 ? text.split('\n')[0] || `status ${status}` : null;

        if (failure && failure !== report.failure) {
            vscode.window.showWarningMessage(`cove ${target.args.join(' ')}: ${failure}`);
        }

        report.failure = failure;

        if (failure) {
            return;
        }

        for (const file of report.files) {
            collection.delete(vscode.Uri.file(file));
        }

        for (const [file, diagnostics] of found) {
            collection.set(vscode.Uri.file(file), diagnostics);
        }

        report.files = [...found.keys()];
    }, error => {
        if (check.child === run.child) {
            check.child = null;
            vscode.window.showWarningMessage(`cove check: ${error.message} (setting cove.path)`);
        }
    });
}

/**
 * Run `cove <target.args> --unsaved`, with the text of every unsaved Cove document on stdin, and the given texts in
 * place of theirs, so that cove checks those texts instead of the saved files'. It changes no check slot, diagnostic
 * or stored index: runCheck does, with no texts of its own, and a refactoring checks its proposed text through it.
 *
 * @param target - what to check, from checkTarget or targetsOf.
 * @param texts - a Map from an absolute path to the text to check in place of the file's.
 * @returns a promise of `{ status, stdout, stderr, texts }`, `texts` all that cove read in place of the files, which
 * rejects when cove cannot start; its `child` is the process, which the caller may kill.
 */
function checkWith(target, texts) {
    const cove = vscode.workspace.getConfiguration('cove').get('path');
    const child = childProcess.spawn(cove, [...target.args, '--unsaved'], { cwd: target.cwd });
    const dirty = vscode.workspace.textDocuments.filter(d => d.isDirty && d.languageId === 'cove' &&
        d.uri.scheme === 'file');
    const sent = new Map([...dirty.map(d => [d.uri.fsPath, d.getText()]), ...texts]);
    const [stdout, stderr] = [[], []];

    child.stdin.on('error', () => {}); // a cove that exits before reading, as one rejecting --unsaved, closes the pipe
    child.stdin.end([...sent].map(([file, text]) => `${Buffer.byteLength(text)} ${file}\n${text}`).join(''));
    child.stdout.on('data', chunk => stdout.push(chunk));
    child.stderr.on('data', chunk => stderr.push(chunk));

    const done = new Promise((resolve, reject) => {
        child.on('error', reject);
        child.on('close', status => resolve({ status, stdout: Buffer.concat(stdout).toString(),
            stderr: Buffer.concat(stderr).toString(), texts: sent }));
    });

    return Object.assign(done, { child });
}

/**
 * The located diagnostics in cove's output, by absolute file. A range covers the word at the reported column, or one
 * character; cove counts bytes, VS Code UTF-16 units, so the column is converted with the line's text as the check
 * read it.
 *
 * @param cwd - the directory the paths are relative to.
 * @param text - cove's stderr.
 * @param texts - the unsaved text the check read of each file it was given, which the others have as saved.
 * @returns a Map from each file to its diagnostics, in cove's order.
 */
function parseDiagnostics(cwd, text, texts = new Map()) {
    const found = new Map();
    const lines = new Map(); // file -> its lines, read once

    for (const match of text.matchAll(DIAGNOSTIC)) {
        const file = path.resolve(cwd, match[1]);

        if (!lines.has(file)) {
            lines.set(file, texts.get(file)?.split('\n') ?? readLines(file));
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

module.exports = { registerCheckOnSave, checkTarget, targetsOf, keyOf, parseDiagnostics, readLines, checkWith,
    CHECK_DELAY_MS };
