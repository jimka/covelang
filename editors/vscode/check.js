// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Diagnostics as you type and on save: `cove check --index` of the editor's text, unsaved files included, on an edited
// file's project, or on the file alone, with its errors and warnings shown in the editor and the Problems view
// (docs/build/commands.md, Checking), and its index given to index.js.
'use strict';

const childProcess = require('child_process');
const fs = require('fs');
const path = require('path');
const vscode = require('vscode');

/**
 * A line of cove's stderr: a fix's fields, tried first, as their text may read as a diagnostic; else a located
 * diagnostic's path, line, column in bytes from 1, severity and message.
 */
const DIAGNOSTIC = /^(?:fix\t(.*)|([^\s:][^:]*):(\d+):(\d+): (error|warning|note): (.*))$/gm;

/** What a fix's field writes for a backslash, a newline and a tab. */
const ESCAPES = { '\\\\': '\\', '\\n': '\n', '\\t': '\t' };

/** The version of the index's format this extension reads (docs/build/editor-index.md), which its first line names. */
const INDEX_VERSION = 4;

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
 * of the same build reported, and stops the check its project's slot runs. A C header's change or save checks each
 * target whose index lists it, and a Cove document closed unsaved checks its targets again, from the saved file.
 *
 * @param context - the extension's context.
 * @param index - index.js's store, which takes each check's index.
 * @returns `checkNow(target)`, which checks a target at once and gives a promise of the check's end, and
 * `settle(document, all)`, which brings the indexes an answer for the document reads up to its text: its own target's,
 * or with `all` every target's of the document and every index a save made stale.
 */
function registerCheckOnSave(context, index) {
    const collection = vscode.languages.createDiagnosticCollection('cove');
    const checks = new Map(); // target key -> { child, done }: the check a project's builds, or a file alone, run
    const reports = new Map(); // keyOf(target) -> { found, failure, sent }: what the build's last check showed and read
    const enabled = document => checksAllowed() && document.languageId === 'cove' && document.uri.scheme === 'file';
    // A header is any file an index lists among those its header reading read, whatever its name.
    const isHeader = document => checksAllowed() && document.uri.scheme === 'file' &&
        index.readersOf(document.uri.fsPath).length > 0;
    const run = target => runCheck(target, collection, checks, reports, index);

    // Targets one after the other, as a project's two builds share its slot, where a check would stop the one before.
    const runEach = async targets => {
        for (const target of targets) {
            await run(target);
        }
    };

    // A document's file -> its check after a change, `done` a promise that `end` resolves once it starts or is dropped.
    const timers = new Map();

    const stopTimer = file => {
        const { timer, end } = timers.get(file) ?? {};
        clearTimeout(timer);
        timers.delete(file);
        end?.();
    };

    // A save, or a pause after a change: check the document's target now, its indexes stale until a check ends; for a
    // header, each target whose index lists it.
    const checkDocument = document => {
        const file = document.uri.fsPath;
        stopTimer(file);

        if (enabled(document)) {
            index.outdate(file);
            run(checkTarget(file));
        } else if (isHeader(document)) {
            runEach(index.readersOf(file));
        }
    };

    const onChange = ({ document, contentChanges }) => {
        if (contentChanges.length > 0 && (enabled(document) || isHeader(document))) {
            const waiting = { timer: setTimeout(() => checkDocument(document), CHECK_DELAY_MS) };
            waiting.done = new Promise(resolve => (waiting.end = resolve));
            stopTimer(document.uri.fsPath);
            timers.set(document.uri.fsPath, waiting);
        }
    };

    // Closed without saving: the checks that read the discarded text read the saved file again.
    const onClose = document => {
        if (enabled(document) && document.isDirty) {
            index.outdate(document.uri.fsPath);
            runEach(targetsOf(document.uri.fsPath));
        }
    };

    // Settled: the build's index is not stale and its last check read the document's text as it is now, also when
    // that check kept an earlier index, so that a body that does not parse starts no check per request. A check that
    // failed without a located diagnostic settles nothing, since its cause, as a killed cove, may be gone.
    const settled = (target, file) => {
        const report = reports.get(keyOf(target));

        return index.has(target) && !report?.failure && readsNow(report?.sent, file);
    };

    // With `later`, a check due after a change starts when it is due, not at once.
    const settle = async (document, all = false, later = false) => {
        const file = document.uri.fsPath;

        while (later && timers.has(file)) {
            await timers.get(file).done;
        }

        stopTimer(file);
        const own = enabled(document) ? targetsOf(file) : [];
        const wanted = all ? [...own, ...index.staleTargets()] : own.slice(0, 1);

        // Each target once, after the checks its slot runs, one of which another request may have started meanwhile.
        for (const target of new Map(wanted.map(each => [keyOf(each), each])).values()) {
            for (let check = checks.get(target.key); check?.child; check = checks.get(target.key)) {
                await check.done;
            }

            if (!settled(target, file)) {
                await run(target);
            }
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

        timers.forEach(({ timer }) => clearTimeout(timer)); // no `end`, as who waits would start a check
    };

    context.subscriptions.push(collection, vscode.workspace.onDidSaveTextDocument(checkDocument), { dispose: stopAll },
        vscode.workspace.onDidChangeTextDocument(onChange), vscode.workspace.onDidOpenTextDocument(onOpen),
        vscode.workspace.onDidCloseTextDocument(onClose),
        vscode.workspace.onDidChangeConfiguration(event => event.affectsConfiguration('cove.warnMissingDocs') &&
            vscode.workspace.textDocuments.filter(enabled).map(d => checkTarget(d.uri.fsPath))
                .filter(target => target.key !== target.cwd).forEach(run)),
        index.onDidChange(() => vscode.workspace.textDocuments.forEach(onOpen)),
        vscode.workspace.onDidGrantWorkspaceTrust(() => vscode.workspace.textDocuments.forEach(onOpen)));
    vscode.workspace.textDocuments.forEach(onOpen);

    return { checkNow: run, settle };
}

/** Whether the extension may run checks: in a trusted workspace, unless `cove.checkOnSave` is off. */
function checksAllowed() {
    return vscode.workspace.getConfiguration('cove').get('checkOnSave') && vscode.workspace.isTrusted;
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
    // A test file under a directory whose name starts with `.` is none, as cove test skips it (spec 7.8).
    const testFile = name => name.endsWith('_test.cove') && !name.split(path.sep).some(part => part.startsWith('.'));
    const other = tests ? fs.existsSync(path.join(source, 'main.cove'))
        : fs.readdirSync(source, { recursive: true }).some(testFile);

    return other ? [own, { ...own, args: tests ? ['check', '--index'] : ['check', '--tests', '--index'] }] : [own];
}

/**
 * Whether a check that sent `sent`, the texts it read in place of files, read `file` as it is now: the text it was
 * sent is the open document's, or it was sent none and the document is not unsaved, so it read the saved file.
 *
 * @returns false for no check (`sent` null).
 */
function readsNow(sent, file) {
    const open = vscode.workspace.textDocuments.find(d => d.uri.fsPath === file);

    return Boolean(sent) && (sent.has(file) ? open?.getText() === sent.get(file) : !open?.isDirty);
}

/** One index per check: a project's program and its test build each have one. */
function keyOf(target) {
    return `${target.cwd}\n${target.args.join(' ')}`;
}

/**
 * Run one check, replacing the one its slot runs, and show its diagnostics when it ends, in place of those its build's
 * last check showed, beside the other builds' (showDiagnostics). A check that fails without a located diagnostic is
 * reported in a message instead, once: the same failure again stays quiet until a check of that build succeeds or
 * fails otherwise. Status 2, a command line cove rejects, means a cove older than this extension, such as one without
 * `check`, `--index` or `--unsaved`, and says so. Every unsaved document checkWith sends goes to cove on stdin, which
 * checks its text in place of the saved file's.
 *
 * @param target - what to check, from checkTarget or targetsOf.
 * @param collection - the extension's diagnostics.
 * @param checks - the running check of each slot, and its promise, `done`.
 * @param reports - what each build's last check showed.
 * @param index - index.js's store, which takes the check's index.
 * @returns a promise of the check's end, once its index has reached the store, whatever the outcome.
 */
function runCheck(target, collection, checks, reports, index) {
    const check = checks.get(target.key) ?? { child: null };
    const report = reports.get(keyOf(target)) ?? { found: new Map(), failure: null, sent: null };
    const cove = vscode.workspace.getConfiguration('cove').get('path');
    // A project says it in cove.project, which a file checked alone has none of.
    const quiet = target.key !== target.cwd && !vscode.workspace.getConfiguration('cove').get('warnMissingDocs');
    const args = quiet ? ['check', '--no-warn-missing-docs', ...target.args.slice(1)] : target.args;
    const run = checkWith({ ...target, args }, new Map());

    check.child?.kill();
    check.child = run.child;
    check.key = keyOf(target);
    checks.set(target.key, check);
    reports.set(keyOf(target), report);

    // The second function reports a cove that cannot start or whose index the extension cannot read, once.
    return (check.done = run.then(({ status, stdout, stderr: text, texts }) => {
        // Replaced: by a later check of the same build, whose end this one's waiters take; by the other build's,
        // after which this build runs again, unless a check of it runs by then, so that neither stays behind.
        if (check.child !== run.child) {
            const again = () => (check.child && check.key === keyOf(target) ? check.done
                : runCheck(target, collection, checks, reports, index));

            return check.key === keyOf(target) ? check.done : check.done.then(again);
        }

        check.child = null;
        report.sent = texts;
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

        const files = new Set([...report.found.keys(), ...found.keys()]);
        report.found = found;
        // Last, so that of a diagnostic both builds report, this one's is shown, with the fixes for the text now.
        reports.delete(keyOf(target));
        reports.set(keyOf(target), report);
        showDiagnostics(collection, reports, files);
    }, error => {
        if (check.child === run.child) {
            check.child = null;
            report.sent = run.sent;

            if (error.message !== report.failure) {
                vscode.window.showWarningMessage(`cove check: ${error.message} (setting cove.path)`);
            }

            report.failure = error.message;
        }
    }));
}

/**
 * Show each of `files` with the diagnostics of every build's last check, each once by range, severity and message, so
 * that a file both builds hold shows both builds' errors; a file no check reported anything in shows none.
 */
function showDiagnostics(collection, reports, files) {
    for (const file of files) {
        const shown = new Map();

        for (const d of [...reports.values()].flatMap(report => report.found.get(file) ?? [])) {
            const { start, end } = d.range;
            shown.set(`${start.line} ${start.character} ${end.line} ${end.character} ${d.severity} ${d.message}`, d);
        }

        if (shown.size > 0) {
            collection.set(vscode.Uri.file(file), [...shown.values()]);
        } else {
            collection.delete(vscode.Uri.file(file));
        }
    }
}

/**
 * Run `cove <target.args> --unsaved`, with the text of every unsaved document of a file, a C header of any name among
 * them, and of every open Cove document whose file is not on disk, on stdin, and the given texts in place of theirs,
 * so that cove checks those texts instead of the saved files'. It changes no check slot, diagnostic or stored index:
 * runCheck does, with no texts of its own, and a refactoring checks its proposed text through it.
 *
 * @param target - what to check, from checkTarget or targetsOf.
 * @param texts - a Map from an absolute path to the text to check in place of the file's.
 * @returns a promise of `{ status, stdout, stderr, texts }`, `texts` all that cove read in place of the files, which
 * rejects when cove cannot start or prints an index of another format (formatError); its `child` is the process, which
 * the caller may kill, and `sent` the texts.
 */
function checkWith(target, texts) {
    const cove = vscode.workspace.getConfiguration('cove').get('path');
    const child = childProcess.spawn(cove, [...target.args, '--unsaved'], { cwd: target.cwd });
    const held = d => d.isDirty || (d.languageId === 'cove' && !fs.existsSync(d.uri.fsPath));
    const dirty = vscode.workspace.textDocuments.filter(d => d.uri.scheme === 'file' && held(d));
    const sent = new Map([...dirty.map(d => [d.uri.fsPath, d.getText()]), ...texts]);
    const [stdout, stderr] = [[], []];

    child.stdin.on('error', () => {}); // a cove that exits before reading, as one rejecting --unsaved, closes the pipe
    child.stdin.end([...sent].map(([file, text]) => `${Buffer.byteLength(text)} ${file}\n${text}`).join(''));
    child.stdout.on('data', chunk => stdout.push(chunk));
    child.stderr.on('data', chunk => stderr.push(chunk));

    const done = new Promise((resolve, reject) => {
        child.on('error', reject);
        child.on('close', status => {
            const [printed, said] = [stdout, stderr].map(chunks => Buffer.concat(chunks).toString());
            const asked = target.args.includes('--index') || target.args.includes('--names');
            const error = asked ? formatError(cove, printed) : null;
            error ? reject(error) : resolve({ status, stdout: printed, stderr: said, texts: sent });
        });
    });

    return Object.assign(done, { child, sent });
}

/** The error that says which of `cove` and the extension is older when the index `text` is not of INDEX_VERSION. */
function formatError(cove, text) {
    const first = text.slice(0, text.indexOf('\n'));

    if (!text || first === `index\t${INDEX_VERSION}`) {
        return null;
    }

    const newer = Number(/^index\t(\d+)$/.exec(first)?.[1]) > INDEX_VERSION;

    return new Error(`${cove} is ${newer ? 'newer' : 'older'} than this extension, which cannot read its index; ` +
        'install both from the same checkout');
}

/**
 * The located diagnostics in cove's output, by absolute file. A range covers the word at the reported column, or one
 * character; cove counts bytes, VS Code UTF-16 units, so the column is converted with the line's text as the check
 * read it. An error or warning with fixes (docs/build/editor-index.md, Fixes) has them as `fixes`, `{ title, edits }`
 * with `edits` of `{ from, to, text }`, offsets in bytes, and as `text` the file's text they are for.
 *
 * @param cwd - the directory the paths are relative to.
 * @param text - cove's stderr.
 * @param texts - the unsaved text the check read of each file it was given, which the others have as saved.
 * @returns a Map from each file to its diagnostics, in cove's order.
 */
function parseDiagnostics(cwd, text, texts = new Map()) {
    const found = new Map();
    const textOf = textsRead(texts);
    let last = null; // the last error or warning, whose fixes follow it and its notes, and its file

    for (const [, fix, name, row, column, severity, message] of text.matchAll(DIAGNOSTIC)) {
        if (fix !== undefined) {
            last.diagnostic.text ??= textOf(last.file).lines.join('\n');
            (last.diagnostic.fixes ??= []).push(parseFix(fix));

            continue;
        }

        const file = path.resolve(cwd, name);

        const line = Number(row) - 1;
        const lineText = textOf(file).lines[line] ?? '';
        const start = Buffer.from(lineText).subarray(0, Number(column) - 1).toString().length;
        const word = /^\w+/.exec(lineText.slice(start));
        const range = new vscode.Range(line, start, line, start + (word ? word[0].length : 1));
        const diagnostic = new vscode.Diagnostic(range, message, SEVERITIES[severity]);
        diagnostic.source = 'cove';
        last = severity === 'note' ? last : { diagnostic, file };

        if (!found.has(file)) {
            found.set(file, []);
        }

        found.get(file).push(diagnostic);
    }

    return found;
}

/** A field cove writes with escapes (ESCAPES), as the text it stands for. */
function unescaped(field) {
    return field.replace(/\\[\\nt]/g, escape => ESCAPES[escape]);
}

/** A fix, `{ title, edits }`, from its line's fields after `fix`: the title, then each edit's offsets and text. */
function parseFix(line) {
    const [title, ...rest] = line.split('\t').map(unescaped);
    const edits = [];

    for (let i = 0; i < rest.length; i += 3) { // three fields per edit
        edits.push({ from: Number(rest[i]), to: Number(rest[i + 1]), text: rest[i + 2] });
    }

    return { title, edits };
}

/** A file's bytes as saved, none when it cannot be read. */
function readBytes(file) {
    try {
        return fs.readFileSync(file);
    } catch {
        return Buffer.alloc(0);
    }
}

/** The lines of a file's bytes: a `\r` alone ends one too, as for libclang and VS Code, and one before `\n` stays. */
function linesOf(bytes) {
    return bytes.toString().split(/\n|\r(?!\n)/);
}

/** The lines of the file at an absolute path as saved; an empty one when it cannot be read. */
function readLines(file) {
    return linesOf(readBytes(file));
}

/** A file's path without symbolic links; as it is when the file is not on disk. */
function realPath(file) {
    try {
        return fs.realpathSync(file);
    } catch {
        return file;
    }
}

/**
 * How a check that was sent `texts` read files: a function giving a file's `bytes`, read once, and `lines`. Cove finds a
 * text by its file's real path, whatever path the editor sent and whatever path cove names the file by, as std's
 * through build/lib.
 */
function textsRead(texts) {
    const sent = new Map([...texts].map(([file, text]) => [realPath(file), Buffer.from(text)]));
    const read = new Map();

    return file => {
        if (!read.has(file)) {
            const bytes = sent.get(realPath(file)) ?? readBytes(file);
            read.set(file, { bytes, lines: linesOf(bytes) });
        }

        return read.get(file);
    };
}

/** The hash a `section` line gives of its file's text: FNV-1a in 32 bits, as text_hash of src/sema/index.cpp. */
function textHash(bytes) {
    let hash = 0x811c9dc5;

    for (let n = 0; n < bytes.length; n++) {
        hash = Math.imul(hash ^ bytes[n], 0x01000193);
    }

    return String(hash >>> 0);
}

module.exports = { registerCheckOnSave, checkTarget, targetsOf, keyOf, parseDiagnostics, readLines, checkWith,
    checksAllowed, realPath, textsRead, textHash, CHECK_DELAY_MS, unescaped, parseFix };
