# Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
# See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
# SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

source "$(dirname "$0")/lib.sh"

repo=$(realpath "$(dirname "$0")/../..")
ext=$repo/editors/vscode

# The committed grammar is what the generator makes from the lexer's keywords.
python3 "$repo/tools/vscode/gen_grammar.py" "$repo/src/lex/lexer.cpp" | cmp - "$ext/syntaxes/cove.tmLanguage.json"

# Every JSON file parses, and the package holds the manifest, the license and each of the extension's files.
python3 -c 'import json, sys; [json.load(open(f)) for f in sys.argv[1:]]' $(find "$ext" -name '*.json')
python3 "$repo/tools/vscode/package_vsix.py" "$ext" "$repo/LICENSE" cove.vsix
listed=$(python3 -m zipfile -l cove.vsix)

for entry in extension.vsixmanifest '[Content_Types].xml' extension/LICENSE.txt $(cd "$ext" && find . -type f ! -path '*/__pycache__/*' | sed 's|^\./|extension/|'); do
    [[ $listed == *"$entry "* ]]
done

# check.js, with a stub for VS Code: which command a save runs, where a diagnostic lands, its byte column read as
# UTF-16, and how a failure with no located diagnostic, such as `cove check --tests` with no test file, is shown; then
# what completion.js offers after `.` and `m::`, from hand-written indexes.
if command -v node >/dev/null; then
    for file in "$ext"/*.js; do
        node --check "$file"
    done

    mkdir -p proj/source lib/source
    touch proj/cove.project
    printf 'int main() {\n    int \xc3\xa9 = x;\n}\n' >proj/source/main.cove
    printf '[project]\nname = "lib"\n' >lib/cove.project
    printf 'int twice(int x) {\n    return 2 * x;\n}\n' >lib/source/twice.cove
    for both in both1 both2; do
        mkdir -p $both/source
        printf '[project]\nname = "%s"\n' $both >$both/cove.project
        printf 'int main() {\n    return 0;\n}\n' >$both/source/main.cove
        printf 'import std::test;\n\n[[test]] void passes() {\n    test::check(true);\n}\n' >$both/source/main_test.cove
    done
    mkdir -p broken/source
    printf '[project]\nname = "broken"\n' >broken/cove.project
    printf 'int bad = ;\n' >broken/source/main.cove
    EXT=$ext COVE=$COVE node - <<'END'
const assert = require('assert');
const childProcess = require('child_process');
const fs = require('fs');
const os = require('os');
const path = require('path');
const Module = require('module');
// Room for an index read with execFileSync, whose default of 1 MB the index of a project importing std::test nears and
// that of every std module with the C headers they expose passes by a few MB.
const indexBytes = 64 << 20;
const load = Module._load;
const warnings = [];
let covePath = process.env.COVE; // the setting cove.path
let checkOnSave = true; // the setting cove.checkOnSave
let warnMissingDocs = true; // the setting cove.warnMissingDocs
const configurers = []; // every settings' change handler
let participantsTimeout = 60000; // the setting files.participants.timeout
let saved = null; // the save handler check.js registers
let changes = null; // the change handler check.js registers
let checked = null; // a promise of the end of the last check started
let completer = null; // the completion provider completion.js registers
let hinter = null; // the signature help provider hints.js registers
let hinterMeta = null; // the characters it is asked at
let hoverer = null; // the hover provider index.js registers
let definer = null; // the definition provider index.js registers
let referencer = null; // the reference provider index.js registers
const navigators = {}; // the providers navigation.js registers, by what they provide
let fixer = null; // the code action provider imports.js registers
let statusItem = null; // the status bar item imports.js creates
let renamer = null; // the rename provider rename.js registers
let willRename = null; // the file-rename handler module.js registers
let refactorer = null; // the refactoring code action provider signature.js registers
let extractor = null; // the extracting code action provider extract.js registers
let inliner = null; // the inlining code action provider extract.js registers
let formatter = null; // the formatting provider format.js registers
const executed = []; // each command executed, with its arguments
const commands = {}; // the commands registered, by name
const boxes = []; // the options of each input box shown
let boxAnswer; // what the next input box returns, or a function giving it
const dialogs = []; // each modal warning's question and detail
let dialogAnswer; // what the next modal warning returns
const errors = []; // each error message shown
const infos = []; // each information message shown
let configured = null; // the settings' change handler examples.js registers
let closed = null; // the close handler check.js registers
let didRename = null; // the after-rename handler module.js registers
let projectFiles = []; // what findFiles answers, as the workspace's cove.project files
const appliedEdits = []; // each WorkspaceEdit applied
const shown = new Map(); // the diagnostics shown, by file
const spawned = []; // the arguments of each check started
const written = []; // what each check started was given on stdin
let rewriter;
let qualifier = null; // the code action provider qualify.js registers
const vscode = {
    DiagnosticSeverity: { Error: 0, Warning: 1, Information: 2, Hint: 3 },
    DiagnosticTag: { Unnecessary: 1 },
    Range: class {
        constructor(...at) {
            // from two positions, or from their lines and characters
            at = typeof at[0] === 'object' ? [at[0].line, at[0].character, at[1].line, at[1].character] : at;
            this.at = at;
            this.start = { line: at[0], character: at[1] };
            this.end = { line: at[2] ?? at[0], character: at[3] ?? at[1] };
        }
        get isEmpty() { return this.start.line === this.end.line && this.start.character === this.end.character; }
        intersection(other) {
            const key = p => p.line * 1e6 + p.character;
            return key(this.start) <= key(other.end) && key(other.start) <= key(this.end) ? this : undefined;
        }
    },
    CodeAction: class { constructor(title, kind) { Object.assign(this, { title, kind }); } },
    CodeActionKind: { QuickFix: 'quickfix', SourceOrganizeImports: 'source.organizeImports',
        Source: { append: part => ({ value: `source.${part}` }) },
        RefactorRewrite: 'refactor.rewrite',
        RefactorInline: 'refactor.inline',
        RefactorExtract: { value: 'refactor.extract', append: part => `refactor.extract.${part}` } },
    Selection: class { constructor(anchor, active) { Object.assign(this, { anchor, active }); } },
    Position: class { constructor(line, character) { Object.assign(this, { line, character }); } },
    TextEdit: { replace: (range, newText) => ({ range, newText }), insert: (at, newText) => ({ at, newText }) },
    CompletionList: class { constructor(items, isIncomplete) { Object.assign(this, { items, isIncomplete }); } },
    WorkspaceEdit: class {
        constructor() { this.deleted = []; this.replaced = []; this.renamed = []; this.inserted = []; }
        delete(uri, range) { this.deleted.push(range); }
        insert(uri, position, text) { this.inserted.push({ file: uri.fsPath, at: position, text }); }
        renameFile(from, to) { this.renamed.push([from.fsPath, to.fsPath]); }
        set(uri, edits) { this.set = edits; }
        replace(uri, range, text, meta) { this.replaced.push({ file: uri.fsPath, at: range.at, text, meta }); }
    },
    StatusBarAlignment: { Left: 1 },
    Diagnostic: class { constructor(range, message, severity) { Object.assign(this, { range, message, severity }); } },
    SemanticTokensLegend: class {},
    EventEmitter: class {
        constructor() { this.listeners = []; this.event = listener => this.listeners.push(listener); }
        fire() { this.listeners.forEach(listener => listener()); }
    },
    Uri: { file: fsPath => ({ fsPath, with: ({ fragment }) => ({
        toString: () => `file://${encodeURI(fsPath)}#${encodeURIComponent(fragment)}` }) }) },
    CompletionItem: class { constructor(label, kind) { Object.assign(this, { label, kind }); } },
    SnippetString: class { constructor(value) { this.value = value; } },
    MarkdownString: class {
        constructor(value = '') { this.value = value; }
        appendCodeblock(code, lang) { this.value += `\n\`\`\`${lang}\n${code}\n\`\`\`\n`; return this; }
        appendMarkdown(text) { this.value += text; return this; }
        // VS Code escapes plain text so that it shows as written; the stub keeps each piece, to tell it apart.
        appendText(text) { this.value += text; this.plain = [...this.plain ?? [], text]; return this; }
    },
    Hover: class { constructor(contents, range) { Object.assign(this, { contents, range }); } },
    Location: class { constructor(uri, range) { Object.assign(this, { uri, range }); } },
    DocumentHighlight: class { constructor(range, kind) { Object.assign(this, { range, kind }); } },
    DocumentHighlightKind: { Text: 0, Read: 1, Write: 2 },
    SymbolInformation: class {
        constructor(name, kind, containerName, location) { Object.assign(this, { name, kind, containerName, location }); }
    },
    CallHierarchyItem: class {
        constructor(kind, name, detail, uri, range, selectionRange) {
            Object.assign(this, { kind, name, detail, uri, range, selectionRange });
        }
    },
    CallHierarchyIncomingCall: class { constructor(from, fromRanges) { Object.assign(this, { from, fromRanges }); } },
    CallHierarchyOutgoingCall: class { constructor(to, fromRanges) { Object.assign(this, { to, fromRanges }); } },
    SignatureHelpTriggerKind: { Invoke: 1, TriggerCharacter: 2, ContentChange: 3 },
    SignatureHelp: class {},
    SignatureInformation: class { constructor(label) { this.label = label; } },
    ParameterInformation: class { constructor(label, documentation) { Object.assign(this, { label, documentation }); } },
    CompletionItemKind: new Proxy({}, { get: (_, kind) => kind }),
    SymbolKind: new Proxy({}, { get: (_, kind) => kind }),
    languages: {
        registerCompletionItemProvider: (selector, provider) => { completer = provider; },
        registerSignatureHelpProvider: (selector, provider, meta) => { [hinter, hinterMeta] = [provider, meta]; },
        createDiagnosticCollection: () => ({ set: (uri, list) => shown.set(uri.fsPath, list),
            delete: uri => shown.delete(uri.fsPath), dispose() {} }),
        registerDefinitionProvider: (selector, provider) => { definer = provider; },
        registerHoverProvider: (selector, provider) => { hoverer = provider; },
        registerReferenceProvider: (selector, provider) => { referencer = provider; },
        registerDocumentSymbolProvider() {},
        registerDocumentSemanticTokensProvider() {},
        registerDocumentHighlightProvider: (selector, provider) => { navigators.highlights = provider; },
        registerImplementationProvider: (selector, provider) => { navigators.implementation = provider; },
        registerTypeDefinitionProvider: (selector, provider) => { navigators.typeDefinition = provider; },
        registerCallHierarchyProvider: (selector, provider) => { navigators.calls = provider; },
        registerWorkspaceSymbolProvider: provider => { navigators.symbols = provider; },
        registerCodeActionsProvider: (selector, provider, meta) => {
            if (provider.provideCodeActions.name === 'rewritesFor') {
                rewriter = provider;
            } else if (provider.provideCodeActions.name === 'qualifyActions') {
                qualifier = provider;
            } else if (meta.providedCodeActionKinds.includes('refactor.rewrite')) {
                refactorer = provider;
            } else if (meta.providedCodeActionKinds[0].value === 'refactor.extract') {
                extractor = provider;
            } else if (meta.providedCodeActionKinds[0] === 'refactor.inline') {
                inliner = provider;
            } else {
                fixer = provider;
            }
        },
        registerRenameProvider: (selector, provider) => { renamer = provider; },
        registerDocumentFormattingEditProvider: (selector, provider) => { formatter = provider; },
        getDiagnostics: uri => shown.get(uri.fsPath) ?? [],
    },
    commands: { registerCommand: (name, handler) => { commands[name] = handler; },
        executeCommand: (...args) => (executed.push(args), Promise.resolve()) },
    window: {
        showWarningMessage: (message, options) => (options?.modal
            ? (dialogs.push({ message, detail: options.detail }), Promise.resolve(dialogAnswer)) : warnings.push(message)),
        showErrorMessage: message => errors.push(message),
        showInformationMessage: message => infos.push(message),
        showInputBox: options => (boxes.push(options),
            Promise.resolve(typeof boxAnswer === 'function' ? boxAnswer() : boxAnswer)),
        createStatusBarItem: () => (statusItem = { shown: false, show() { this.shown = true; },
            hide() { this.shown = false; }, dispose() {} }),
        onDidChangeActiveTextEditor() {},
        activeTextEditor: undefined,
    },
    workspace: {
        isTrusted: true,
        getConfiguration: () => ({ get: key => ({ checkOnSave, warnMissingDocs, path: covePath,
            'participants.timeout': participantsTimeout })[key] }),
        onDidSaveTextDocument: handler => { saved = handler; },
        onDidChangeTextDocument: handler => { changes = handler; },
        onDidOpenTextDocument() {},
        onDidChangeConfiguration: handler => { configured = handler; configurers.push(handler); },
        onDidCloseTextDocument: handler => { closed = handler; },
        onDidGrantWorkspaceTrust() {},
        onWillRenameFiles: handler => { willRename = handler; },
        onDidRenameFiles: handler => { didRename = handler; },
        asRelativePath: file => file.replace(`${process.cwd()}/`, ''),
        findFiles: () => Promise.resolve(projectFiles.map(fsPath => ({ fsPath }))),
        applyEdit: edit => (appliedEdits.push(edit), Promise.resolve(true)),
        textDocuments: [],
    },
};
const spawn = (...args) => {
    const child = childProcess.spawn(...args);
    spawned.push(args[1].join(' '));
    const end = child.stdin.end.bind(child.stdin);
    child.stdin.end = (data, ...rest) => {
        written.push(String(data ?? ''));
        return end(data, ...rest);
    };
    checked = new Promise(resolve => child.on('close', () => setImmediate(resolve)));
    return child;
};
Module._load = (request, ...rest) =>
    request === 'vscode' ? vscode : request === 'child_process' ? { ...childProcess, spawn } : load(request, ...rest);
const { registerCheckOnSave, checkTarget, targetsOf, parseDiagnostics, CHECK_DELAY_MS } =
    require(`${process.env.EXT}/check.js`);
const proj = `${process.cwd()}/proj`;
const lib = `${process.cwd()}/lib`;
const loose = fs.mkdtempSync(`${os.tmpdir()}/cove-loose-`);
assert.deepStrictEqual(checkTarget(`${proj}/source/main.cove`), { key: proj, cwd: proj, args: ['check', '--index'] });
assert.deepStrictEqual(checkTarget(`${proj}/source/a/b_test.cove`), { key: proj, cwd: proj, args: ['check', '--tests', '--index'] });
assert.deepStrictEqual(checkTarget(`${proj}/other/c.cove`), { key: `${proj}/other/c.cove`, cwd: `${proj}/other`, args: ['check', '--index', 'c.cove'] });
assert.deepStrictEqual(checkTarget(`${loose}/z.cove`), { key: `${loose}/z.cove`, cwd: loose, args: ['check', '--index', 'z.cove'] });
fs.rmSync(loose, { recursive: true });
// a library, with no source/main.cove, checks its test build
assert.deepStrictEqual(checkTarget(`${lib}/source/twice.cove`), { key: lib, cwd: lib, args: ['check', '--tests', '--index'] });
const found = parseDiagnostics(proj, 'source/main.cove:2:14: error: no x\n    2 |     int é = x;\nsource/main.cove:1:5: note: here\n');
const [error, note] = found.get(`${proj}/source/main.cove`);
assert.deepStrictEqual([error.range.at, error.message, error.severity], [[1, 12, 1, 13], 'no x', 0]);
assert.deepStrictEqual([note.range.at, note.severity], [[0, 4, 0, 8], 2]);
assert.strictEqual(parseDiagnostics(proj, 'cove: error: no *_test.cove files in source/\n').size, 0);
// With the text the check read, a column is read from that text, not from the file on disk.
const fromBuffer = parseDiagnostics(proj, 'source/main.cove:2:14: error: no x\n',
    new Map([[`${proj}/source/main.cove`, 'int main() {\n    int \u00e9\u00e9 = x;\n}\n']]));
assert.deepStrictEqual(fromBuffer.get(`${proj}/source/main.cove`)[0].range.at, [1, 11, 1, 12]);
// The `fix` lines after a diagnostic and its notes are its fixes, not the note's, each escape read back, one written
// after an escaped backslash too; one whose text reads as a diagnostic makes none.
const { fixesFor } = require(`${process.env.EXT}/fixes.js`);
const fixedText = '// \u00e9\nint main() {\n    return x;\n}\n';
const fixedFile = `${proj}/source/main.cove`;
const [unfixed, noted, once] = parseDiagnostics(proj, 'source/main.cove:3:12: error: no x\nsource/main.cove:2:5: note: here\n' +
    'fix\tWrite \'\\\\n\\n\\t\'\t0\t0\timport a;\\n\t0\t0\timport b;\\n\t30\t31\ty\nfix\ta:1:2: error: x\t0\t0\ta:1:2: error: x\n' +
    'source/main.cove:3:5: warning: w\nfix\tOne\t0\t0\tz\n', new Map([[fixedFile, fixedText]])).get(fixedFile);
assert.deepStrictEqual(unfixed.fixes, [{ title: "Write '\\n\n\t'", edits: [{ from: 0, to: 0, text: 'import a;\n' },
    { from: 0, to: 0, text: 'import b;\n' }, { from: 30, to: 31, text: 'y' }] },
    { title: 'a:1:2: error: x', edits: [{ from: 0, to: 0, text: 'a:1:2: error: x' }] }]);
assert.deepStrictEqual([noted.fixes, once.fixes.length], [undefined, 1]);
// fixesFor offers them as quick fixes at UTF-16 places, a diagnostic's only one preferred, and none once the document
// differs from the text the check read. In VS Code itself, by hand: Ctrl+. on `io::printf` in a file without imports
// offers `Import 'std::io'` and `Import 'std::libc::io'`, choosing the first clears the error, and the Problems view
// offers the same.
const fixedDocument = text => ({ uri: { fsPath: fixedFile }, getText: () => text, positionAt: offset => {
    const before = text.slice(0, offset).split('\n');
    return new vscode.Position(before.length - 1, before.at(-1).length);
} });
const fixActions = fixesFor(fixedDocument(fixedText), null, { diagnostics: [unfixed, noted, once] });
assert.deepStrictEqual(fixActions.map(a => [a.title, a.kind, a.isPreferred, a.diagnostics[0]]), [
    ["Write '\\n\n\t'", 'quickfix', false, unfixed], ['a:1:2: error: x', 'quickfix', false, unfixed],
    ['One', 'quickfix', true, once]]);
assert.deepStrictEqual(fixActions[0].edit.replaced.map(({ at, text }) => [at, text]), [[[0, 0, 0, 0], 'import a;\n'],
    [[0, 0, 0, 0], 'import b;\n'], [[2, 11, 2, 12], 'y']]);
assert.deepStrictEqual(fixesFor(fixedDocument(`${fixedText} `), null, { diagnostics: [unfixed, once] }), []);

// The kinds of rows about no file, whose lines stand in the program's section.
const programKinds = new Set(['importable', 'paused']);
// indexFrom ROWS: the index of handwritten rows, a line each: a kind, its section's file unless the kind is one of
// programKinds, then the line's fields, a file's number as `@<path>`. No section has a digest, so each is read anew.
const indexFrom = rows => {
    const sections = new Map();

    for (const [kind, ...fields] of rows.split('\n').filter(Boolean).map(row => row.split('\t'))) {
        const file = programKinds.has(kind) ? '' : fields.shift();
        const { files, lines } = sections.get(file) ?? sections.set(file, { files: ['', file], lines: [] }).get(file);
        lines.push([kind, ...fields.map(field => {
            const other = field.startsWith('@') && field.slice(1);
            return !other ? field : files.includes(other) ? files.indexOf(other) : files.push(other) - 1;
        })].join('\t'));
    }

    return `index\t4\n${[...sections].map(([file, { files, lines }]) => [`section\t${file}`,
        ...files.slice(2).map(each => `path\t${each}`), ...lines, ''].join('\n')).join('')}`;
};
// rowsOf INDEX: the rows of an index cove printed (tools/docs/cove_index.py), each with its files as paths.
const rowsOf = index => childProcess.execFileSync('python3', [`${process.env.EXT}/../../tools/docs/cove_index.py`],
    { input: index, maxBuffer: 1 << 28 }).toString().split('\n');

// An index's `rewrite` lines are offered where the cursor touches their bytes, and none once the document has changed.
{
    const { rewritesFor } = require(`${process.env.EXT}/fixes.js`);
    const { indexes, parseIndex } = require(`${process.env.EXT}/index.js`);
    const { checkTarget, keyOf } = require(`${process.env.EXT}/check.js`);
    const document = text => ({ ...fixedDocument(text), offsetAt: at => text.split('\n').slice(0, at.line)
        .reduce((sum, line) => sum + line.length + 1, at.character) });
    const key = keyOf(checkTarget(fixedFile));
    const held = indexes.get(key);
    indexes.set(key, parseIndex(proj, indexFrom('use\tsource/main.cove\t3\t12\t1\tvariable\n' +
        'rewrite\tsource/main.cove\t23\t29\tAdd\\t30\\t30\\ta\\\\n\\\\tb\n'), new Map([[fixedFile, fixedText]])));
    const at = (line, character) => new vscode.Range(line, character, line, character);
    const titles = (text, range) => rewritesFor(document(text), range).map(a => [a.title, a.kind, a.edit.replaced
        .map(({ at, text }) => [at, text])]);
    assert.deepStrictEqual(titles(fixedText, at(2, 4)), [['Add', 'refactor.rewrite', [[[2, 11, 2, 11], 'a\n\tb']]]]);
    assert.deepStrictEqual(titles(fixedText, at(2, 11)), []);
    assert.deepStrictEqual(titles(`${fixedText} `, at(2, 4)), []);
    held ? indexes.set(key, held) : indexes.delete(key);
}

// A failure with no located diagnostic warns once, not at every save, until its text changes or a check succeeds: in
// a library with neither source/main.cove nor a test file, cove has nothing to check. Each check hands its stdout, the
// index, to index.js's store.
const indexed = [];
const early = (async () => {
    const store = { has: () => false, outdate() {}, update: (target, text) => indexed.push(text), onDidChange() {} };
    registerCheckOnSave({ subscriptions: [] }, store);
    // An open document, unsaved when it has a text of its own.
    const document = (file, text) => ({ languageId: 'cove', uri: { scheme: 'file', fsPath: file },
        ...(text !== undefined && { isDirty: true, getText: () => text }) });
    const save = async file => {
        saved(document(file));
        await checked;
    };
    await save(`${lib}/source/twice.cove`);
    await save(`${lib}/source/twice.cove`);
    assert.deepStrictEqual(warnings, ['cove check --tests --index: cove: error: no *_test.cove files in source/']);
    assert.deepStrictEqual(indexed, ['', '']);
    fs.writeFileSync(`${lib}/source/twice_test.cove`, 'import std::test;\n\n[[test]] void doubles() {\n    test::check(true);\n}\n');
    await save(`${lib}/source/twice.cove`);
    assert.strictEqual(warnings.length, 1);
    assert.match(rowsOf(indexed[2]).join('\n'), /^top\tsource\/twice_test\.cove\t3\t15\t7\tfunction\t/m);
    fs.rmSync(`${lib}/source/twice_test.cove`);
    await save(`${lib}/source/twice.cove`);
    assert.strictEqual(warnings.length, 2);

    // A cove older than the extension rejects its command line, status 2 with its usage: the warning says so. It
    // exits without reading the unsaved buffer, a MB, written on its stdin, which must not end the extension.
    covePath = `${process.cwd()}/old-cove`;
    fs.writeFileSync(covePath, '#!/bin/sh\necho "usage: cove [<command>]" >&2\nexit 2\n', { mode: 0o755 });
    vscode.workspace.textDocuments = [document(`${lib}/source/twice.cove`, 'x'.repeat(1 << 20))];
    await save(`${lib}/source/twice.cove`);
    vscode.workspace.textDocuments = [];
    assert.deepStrictEqual(warnings.slice(2), [`cove check --tests --index: ${covePath} rejects this command line, so ` +
        'it is older than this extension; set cove.path to a cove built from the same checkout']);

    // An index of another format answers nothing: a warning says which of the two is older, once for one after another.
    covePath = `${process.cwd()}/other-cove`;
    const answered = indexed.length;
    warnings.length = 0;

    for (const first of ['use\tsource/twice.cove', 'index\t1', 'index\t999', 'index\t999']) {
        fs.writeFileSync(covePath, `#!/bin/sh\nprintf '${first}\\nsection\\t\\t1\\n'\n`, { mode: 0o755 });
        await save(`${lib}/source/twice.cove`);
    }

    assert.deepStrictEqual(warnings, ['older', 'newer'].map(age => `cove check: ${covePath} is ${age} than this ` +
        'extension, which cannot read its index; install both from the same checkout (setting cove.path)'));
    assert.strictEqual(indexed.length, answered);
    covePath = process.env.COVE;

    // A project's program and its test build share the project's slot, so a check of one may hold it when a file of
    // the other opens, or a save of the other may replace it: each still gets its index without a save of its own.
    const { registerIndex, parseIndex, indexes } = require(`${process.env.EXT}/index.js`);
    const both = [1, 2].map(n => `${process.cwd()}/both${n}`);
    vscode.workspace.textDocuments = [document(`${both[0]}/source/main.cove`), document(`${both[0]}/source/main_test.cove`)];
    let index = registerIndex({ subscriptions: [] });
    registerCheckOnSave({ subscriptions: [] }, index);
    await checked;
    await checked;
    assert.deepStrictEqual(spawned.slice(-2), ['check --index --unsaved', 'check --tests --index --unsaved']);
    assert.ok(index.has(checkTarget(`${both[0]}/source/main.cove`)) && index.has(checkTarget(`${both[0]}/source/main_test.cove`)));
    vscode.workspace.textDocuments = [document(`${both[1]}/source/main.cove`)];
    index = registerIndex({ subscriptions: [] });
    registerCheckOnSave({ subscriptions: [] }, index);
    saved(document(`${both[1]}/source/main_test.cove`));
    await checked;
    await checked;
    assert.deepStrictEqual(spawned.slice(-3), ['check --index --unsaved', 'check --tests --index --unsaved',
        'check --index --unsaved']);
    assert.ok(index.has(checkTarget(`${both[1]}/source/main.cove`)));

    // Another check's index of the same directory keeps the parsed sections of the files whose digest is the same, all
    // but the edited one's, and answers as one read anew.
    const kept = index.indexOf(checkTarget(`${both[1]}/source/main.cove`));
    const main = `${both[1]}/source/main.cove`;
    fs.appendFileSync(main, '\nstruct Late {\n    int late;\n};\n\nint late(struct Late l) {\n    return l.late;\n}\n');
    index.update(checkTarget(main), childProcess.execFileSync(process.env.COVE, ['check', '--index'],
        { cwd: both[1], encoding: 'utf8', maxBuffer: indexBytes, stdio: ['ignore', 'pipe', 'ignore'] }));
    const next = index.indexOf(checkTarget(main));
    const anew = [...next.sections].filter(([file, section]) => section !== kept.sections.get(file)).map(([file]) => file);
    assert.ok(next !== kept && next.sections.size > 1);
    assert.deepStrictEqual(anew, [main]);
    assert.ok(next.get(main).records.some(record => record.line === next.get(main).lines.indexOf('    return l.late;')));

    // A header that two others include by different paths has a section of each spelling, both of which its file holds.
    const spelled = `${process.cwd()}/spelled`;
    fs.mkdirSync(`${spelled}/sub`, { recursive: true });
    fs.writeFileSync(`${spelled}/shape.h`, '#pragma once\n/** Two. */\nstruct pair { int a; };\n/** An area. */\nint area(int a);\n');
    fs.writeFileSync(`${spelled}/sub/wrap.h`, '#include "../shape.h"\nint wrapped(struct pair *p);\n');
    fs.writeFileSync(`${spelled}/x.cove`, 'import c "sub/wrap.h";\n\nint x(struct pair *p) {\n    return wrapped(p) + (*p).a;\n}\n');
    fs.writeFileSync(`${spelled}/y.cove`, 'import c "shape.h";\n\nint y() {\n    struct pair p = {1};\n\n    return area(p.a);\n}\n');
    fs.writeFileSync(`${spelled}/main.cove`, 'import x;\nimport y;\n\nint main() {\n    return x::x(nullptr) + y::y();\n}\n');
    const twice = parseIndex(spelled, childProcess.execFileSync(process.env.COVE, ['check', '--index', 'main.cove'],
        { cwd: spelled, encoding: 'utf8', maxBuffer: indexBytes, stdio: ['ignore', 'pipe', 'ignore'] }));
    // `struct pair` at 3:8 and `area` at 5:5, as placeKey counts them.
    assert.deepStrictEqual([['2\n7', 'struct pair'], ['4\n4', 'area']].map(([at, key]) => [twice.cdecls.has(
        `${spelled}/shape.h\n${at}`), twice.docs.has(`${spelled}/shape.h\n${at}\t${key}`)]), [[true, true], [true, true]]);
    // Each parse's `struct pair` is a type of its own, whose member stands once, so that no call is ambiguous.
    assert.deepStrictEqual([['x', 3, 28], ['y', 5, 17]].map(([name, line, character]) => {
        const dot = twice.dots.get(`${spelled}/${name}.cove`).find(d => d.line === line && d.character === character);
        return twice.members.get(dot.type).map(m => m.name);
    }), [['a'], ['a']]);
    // An edit can change how cove names a header whose lines stay the same: its held section is not taken then.
    const named = ['', 'import c "sub/wrap.h";\n'].map(line => {
        fs.writeFileSync(`${spelled}/one.cove`, `${line}import c "shape.h";\n\nint main() {\n    struct pair p = {1};\n\n` +
            '    return p.a;\n}\n');
        const read = parseIndex(spelled, childProcess.execFileSync(process.env.COVE, ['check', '--index', 'one.cove'],
            { cwd: spelled, encoding: 'utf8', maxBuffer: indexBytes, stdio: ['ignore', 'pipe', 'ignore'] }));
        indexes.set('one', read);
        return read.members.get(read.dots.get(`${spelled}/one.cove`)[0].type)?.map(m => m.name);
    });
    indexes.delete('one');
    assert.deepStrictEqual(named, [['a'], ['a']]);

    // A check that prints no index, as after a syntax error at file scope, still ends its target's checks on open.
    const broken = `${process.cwd()}/broken/source/main.cove`;
    vscode.workspace.textDocuments = [document(broken)];
    index = registerIndex({ subscriptions: [] });
    const before = spawned.length;
    registerCheckOnSave({ subscriptions: [] }, index);
    await checked;
    await new Promise(setImmediate);
    assert.strictEqual(spawned.length, before + 1);
    assert.ok(index.has(checkTarget(broken)));

    // Diagnostics are kept per build: the program's error in main.cove stays after the test build, which does not
    // hold main.cove, is checked with none.
    const diag = `${process.cwd()}/diag`;
    fs.mkdirSync(`${diag}/source`, { recursive: true });
    fs.writeFileSync(`${diag}/cove.project`, '[project]\nname = "diag"\n');
    fs.writeFileSync(`${diag}/source/main.cove`, 'struct S {\n    int a;\n}\n\nint main() {\n    S s = {};\n\n' +
        '    return s.nosuch;\n}\n');
    fs.writeFileSync(`${diag}/source/diag_test.cove`, 'import std::test;\n\n[[test]] void passes() {\n' +
        '    test::check(true);\n}\n');
    vscode.workspace.textDocuments = [document(`${diag}/source/main.cove`)];
    index = registerIndex({ subscriptions: [] });
    registerCheckOnSave({ subscriptions: [] }, index);
    await checked;
    await checked;
    assert.deepStrictEqual(spawned.slice(-2), ['check --index --unsaved', 'check --tests --index --unsaved']);
    assert.match(shown.get(`${diag}/source/main.cove`)?.[0]?.message ?? '', /nosuch/);

    // An edit checks the buffers' text CHECK_DELAY_MS after the last change, not at once: the dirty buffer goes on
    // stdin, and its error, on a line the file on disk does not have, is shown where the buffer has it. A change
    // event with no content, as VS Code sends when only the dirty flag changes, checks nothing; a save checks at once
    // and cancels the pending check.
    const pause = ms => new Promise(resolve => setTimeout(resolve, ms));
    const margin = 200; // past the timer, which Node fires a few ms late at most, without slowing the test much
    const typing = `${process.cwd()}/typing`;
    fs.mkdirSync(`${typing}/source`, { recursive: true });
    fs.writeFileSync(`${typing}/cove.project`, '[project]\nname = "typing"\n\n[build]\nwarn_missing_docs = false\n');
    fs.writeFileSync(`${typing}/source/main.cove`, 'int main() {\n    return 0;\n}\n');
    const typed = `${typing}/source/main.cove`;
    const buffer = 'int main() {\n    int n = 0;\n\n    return "\u00e9\u00e9"[n] +;\n}\n';
    const dirty = document(typed, buffer);
    const edit = { document: dirty, contentChanges: [{ text: '+' }] };
    vscode.workspace.textDocuments = [dirty];
    index = registerIndex({ subscriptions: [] });
    const { checkNow } = registerCheckOnSave({ subscriptions: [] }, index);
    await checked;
    let count = spawned.length;
    changes(edit);
    assert.strictEqual(spawned.length, count);
    await pause(CHECK_DELAY_MS + margin);
    await checked;
    assert.strictEqual(spawned.length, count + 1);
    assert.strictEqual(spawned.at(-1), 'check --index --unsaved');
    assert.strictEqual(written.at(-1), `${Buffer.byteLength(buffer)} ${typed}\n${buffer}`);
    assert.deepStrictEqual(shown.get(typed).map(d => d.range.at), [[3, 20, 3, 21]]);
    count = spawned.length;
    changes(edit);
    await pause(100);
    changes(edit);
    await pause(CHECK_DELAY_MS + margin);
    await checked;
    assert.strictEqual(spawned.length, count + 1);
    changes({ document: dirty, contentChanges: [] });
    await pause(CHECK_DELAY_MS + margin);
    assert.strictEqual(spawned.length, count + 1);
    changes(edit);
    await pause(100);
    saved(dirty);
    assert.strictEqual(spawned.length, count + 2);
    await checked;
    await pause(CHECK_DELAY_MS);
    assert.strictEqual(spawned.length, count + 2);

    // A file checked alone warns at a function without a doc comment, with the fix, unless cove.warnMissingDocs is off,
    // whose change checks the open ones again; a project's check never gets the option.
    const single = `${typing}/single.cove`;
    fs.writeFileSync(single, 'int two() {\n    return 2;\n}\n\nint main() {\n    return two() - 2;\n}\n');
    const [alone, reconfigure] = [document(single, fs.readFileSync(single, 'utf8')), configurers.at(-1)];
    vscode.workspace.textDocuments = [dirty, alone];
    await checkNow(checkTarget(single));
    assert.strictEqual(spawned.at(-1), 'check --index single.cove --unsaved');
    assert.deepStrictEqual(shown.get(single).map(d => [d.message, d.severity, d.fixes.map(fix => fix.title)]),
        [["'two' has no doc comment (warn_missing_docs)", 1, ['Add a doc comment']]]);
    warnMissingDocs = false;
    count = spawned.length;
    reconfigure({ affectsConfiguration: name => name === 'cove.path' });
    assert.strictEqual(spawned.length, count);
    reconfigure({ affectsConfiguration: name => name === 'cove.warnMissingDocs' });
    await checked;
    assert.deepStrictEqual(spawned.slice(count), ['check --no-warn-missing-docs --index single.cove --unsaved']);
    assert.ok(!shown.has(single));
    await checkNow(checkTarget(typed));
    assert.strictEqual(spawned.at(-1), 'check --index --unsaved');
    warnMissingDocs = true;
    vscode.workspace.textDocuments = [dirty];

    // checkNow's promise resolves once the check's index has reached the store.
    index.outdate(typed);
    const now = checkNow(checkTarget(typed));
    assert.ok(now instanceof Promise && !index.has(checkTarget(typed)));
    await now;
    assert.ok(index.has(checkTarget(typed)));
    vscode.workspace.textDocuments = [];

    // Answers wait for an index of the text as it is: a hover on a line typed since the last check runs one check
    // first and answers from its index; a definition asked while the slot's check runs awaits that check and starts
    // none of its own.
    const settling = `${process.cwd()}/settling`;
    fs.mkdirSync(`${settling}/source`, { recursive: true });
    fs.writeFileSync(`${settling}/cove.project`, '[project]\nname = "settling"\n');
    const settledText = 'int twice(int x) {\n    return 2 * x;\n}\n\nint main() {\n    return twice(0);\n}\n';
    const settledFile = `${settling}/source/main.cove`;
    fs.writeFileSync(settledFile, settledText);
    index = registerIndex({ subscriptions: [] });
    const settler = registerCheckOnSave({ subscriptions: [] }, index);
    index.useSettle(settler.settle);
    await settler.checkNow(checkTarget(settledFile));
    const typedDoc = document(settledFile, settledText.replace('    return twice(0);',
        '    int y = twice(1);\n\n    return twice(y) - 2;'));
    vscode.workspace.textDocuments = [typedDoc];
    count = spawned.length;
    const typedHover = await hoverer.provideHover(typedDoc, { line: 5, character: 13 });
    assert.deepStrictEqual([spawned.length, /int twice\(int x\)/.test(typedHover.contents.value)], [count + 1, true]);
    const running = settler.checkNow(checkTarget(settledFile));
    const defined = await definer.provideDefinition(typedDoc, { line: 7, character: 12 });
    await running;
    assert.deepStrictEqual([spawned.length, defined.range.start], [count + 2, { line: 0, character: 4 }]);
    // Two requests at once share one check, and both answer from its index.
    const twiceTyped = document(settledFile, settledText.replace('twice(0)', 'twice(0) + twice(2)'));
    vscode.workspace.textDocuments = [twiceTyped];
    const [first, second] = await Promise.all([hoverer.provideHover(twiceTyped, { line: 5, character: 24 }),
        definer.provideDefinition(twiceTyped, { line: 5, character: 24 })]);
    assert.deepStrictEqual([spawned.length, Boolean(first), second?.range.start], [count + 3, true,
        { line: 0, character: 4 }]);
    // A body that does not parse keeps the earlier index: the check that read the text settles it, so further
    // requests on the same text start none.
    const brokenDoc = document(settledFile, settledText.replace('    return twice(0);', '    int x = 1 y = 2;'));
    vscode.workspace.textDocuments = [brokenDoc];
    await hoverer.provideHover(brokenDoc, { line: 0, character: 5 });
    await hoverer.provideHover(brokenDoc, { line: 0, character: 5 });
    await definer.provideDefinition(brokenDoc, { line: 0, character: 5 });
    assert.deepStrictEqual([spawned.length, index.indexOf(checkTarget(settledFile)).kept?.bodies.length], [count + 4, 1]);
    // A save while a request waits replaces the request's check; the request answers once the save's check ends,
    // from its index.
    const savedText = settledText.replace('    return twice(0);', '    int z = twice(3);\n\n    return z - 6;');
    vscode.workspace.textDocuments = [document(settledFile, savedText)];
    const waiting = hoverer.provideHover(document(settledFile, savedText), { line: 5, character: 13 });
    fs.writeFileSync(settledFile, savedText);
    const savedDoc = { ...document(settledFile), isDirty: false, getText: () => savedText };
    vscode.workspace.textDocuments = [savedDoc];
    saved(savedDoc);
    assert.match((await waiting)?.contents.value ?? '', /int twice\(int x\)/);
    // A check that fails without a located diagnostic, as when cove is killed, settles nothing: the next request
    // checks the unchanged file again, and once a check succeeds, further requests start none.
    const failing = `${process.cwd()}/failing`;
    fs.cpSync(settling, failing, { recursive: true });
    const failingDoc = { ...savedDoc, uri: { scheme: 'file', fsPath: `${failing}/source/main.cove` } };
    vscode.workspace.textDocuments = [failingDoc];
    covePath = `${process.cwd()}/failing-cove`;
    fs.writeFileSync(covePath, '#!/bin/sh\ncat >/dev/null\necho "cove: error: killed" >&2\nexit 1\n', { mode: 0o755 });
    index = registerIndex({ subscriptions: [] });
    index.useSettle(registerCheckOnSave({ subscriptions: [] }, index).settle);
    count = spawned.length;
    const failedHover = await hoverer.provideHover(failingDoc, { line: 5, character: 13 });
    covePath = process.env.COVE;
    const retriedHover = await hoverer.provideHover(failingDoc, { line: 5, character: 13 });
    const retried = spawned.length;
    await hoverer.provideHover(failingDoc, { line: 5, character: 13 });
    assert.strictEqual(failedHover, null);
    assert.match(retriedHover?.contents.value ?? '', /int twice\(int x\)/);
    assert.strictEqual(retried, count + 2); // one for each hover, after the one on open, which `count` has
    assert.strictEqual(spawned.length, retried);
    assert.strictEqual(warnings.pop(), 'cove check --index: cove: error: killed');
    index.useSettle(null);

    // A check sends, besides the unsaved Cove documents, each unsaved document of a file, a C header whose name does
    // not end in `.h` among them, and each open Cove document that is not on disk; a header's change, after the pause,
    // and its save check each target whose index lists it; a Cove document closed unsaved checks its targets again.
    const held = `${process.cwd()}/held`;
    fs.mkdirSync(`${held}/source`, { recursive: true });
    fs.writeFileSync(`${held}/cove.project`, '[project]\nname = "held"\n');
    fs.writeFileSync(`${held}/source/cfg.inc`, 'int twice(int);\n');
    fs.writeFileSync(`${held}/source/main.cove`, 'import c "cfg.inc";\n\nint main() {\n    return twice(0);\n}\n');
    const header = { languageId: 'c', uri: { scheme: 'file', fsPath: `${held}/source/cfg.inc` }, isDirty: true,
        getText: () => 'int twice(int);\nint thrice(int);\n' };
    const fresh = { languageId: 'cove', uri: { scheme: 'file', fsPath: `${held}/source/fresh.cove` }, isDirty: false,
        getText: () => 'int zero(void) {\n    return 0;\n}\n' };
    vscode.workspace.textDocuments = [header, fresh, document(`${held}/source/main.cove`)];
    index = registerIndex({ subscriptions: [] });
    const heldChecks = registerCheckOnSave({ subscriptions: [] }, index);
    await checked;
    const heldTarget = checkTarget(`${held}/source/main.cove`);
    const sentText = written.at(-1);
    assert.ok(sentText.includes(`${held}/source/cfg.inc\nint twice(int);\nint thrice(int);\n`), sentText);
    assert.ok(sentText.includes(`${held}/source/fresh.cove\nint zero(void)`) && !sentText.includes('import c'), sentText);
    assert.deepStrictEqual(index.readersOf(`${held}/source/cfg.inc`), [heldTarget]);
    count = spawned.length;
    changes({ document: header, contentChanges: [{ text: 'x' }] });
    assert.strictEqual(spawned.length, count);
    await pause(CHECK_DELAY_MS + margin);
    await checked;
    assert.strictEqual(spawned.length, count + 1);
    saved(header);
    await checked;
    assert.strictEqual(spawned.length, count + 2);
    const closing = document(`${held}/source/main.cove`, 'int main() {\n    return 1;\n}\n');
    closed(closing);
    assert.ok(!index.has(heldTarget));
    await checked;
    assert.deepStrictEqual([spawned.length, index.has(heldTarget)], [count + 3, true]);
    closed(document(`${held}/source/main.cove`));
    assert.strictEqual(spawned.length, count + 3);
    await heldChecks.checkNow(heldTarget);
    // In a project with both builds, which share one slot, a header's save checks each build that read it, one after
    // the other, so that neither stops the other's check.
    fs.writeFileSync(`${held}/source/held_test.cove`, 'import c "cfg.inc";\n\n[[test]] void zero() {\n' +
        '    (void)twice(0);\n}\n');
    const heldTests = checkTarget(`${held}/source/held_test.cove`);
    await heldChecks.checkNow(heldTests);
    assert.deepStrictEqual(index.readersOf(`${held}/source/cfg.inc`), [heldTarget, heldTests]);
    count = spawned.length;
    const updated = [];
    const update = index.update;
    index.update = (target, ...rest) => (updated.push(target.args.join(' ')), update(target, ...rest));
    saved(header);
    await checked;
    await checked;
    await new Promise(setImmediate);
    index.update = update;
    assert.deepStrictEqual([spawned.length, updated], [count + 2, ['check --index', 'check --tests --index']]);
    // A header's save and a test file's save at once: the test build's check stops the program's, which then runs
    // again, so that both builds read the header.
    updated.length = 0;
    index.update = (target, ...rest) => (updated.push(target.args.join(' ')), update(target, ...rest));
    saved(header);
    saved(document(`${held}/source/held_test.cove`));
    for (let waited = 0; waited < 100 && !(updated.includes('check --index') && updated.includes('check --tests --index'));
        waited++) {
        await pause(100);
    }
    await pause(margin);
    index.update = update;
    assert.ok(updated.includes('check --index') && updated.includes('check --tests --index'), updated.join(', '));

    // A header replaced while a check runs, after cove read it, by a link to an older file, whose times tell nothing:
    // the text there is not the one the check read, so definition gives the header's first line, not the line of
    // another declaration, until the next check.
    vscode.workspace.textDocuments = [];
    covePath = `${process.cwd()}/changing-cove`;
    fs.writeFileSync(`${held}/older.inc`, 'int above(void);\nint twice(int);\n');
    fs.writeFileSync(covePath, `#!/bin/sh\n"${process.env.COVE}" "$@"\n` +
        `ln -sf ../older.inc "${held}/source/cfg.inc"\n`, { mode: 0o755 });
    index = registerIndex({ subscriptions: [] });
    const changingChecks = registerCheckOnSave({ subscriptions: [] }, index);
    const heldText = fs.readFileSync(`${held}/source/main.cove`, 'utf8');
    const twiceAt = () => definer.provideDefinition(document(`${held}/source/main.cove`, heldText),
        { line: 3, character: 11 }).range.at;
    await changingChecks.checkNow(heldTarget);
    assert.deepStrictEqual(twiceAt(), [0, 0, 0, 0]);
    covePath = process.env.COVE;
    await changingChecks.checkNow(heldTarget);
    assert.deepStrictEqual(twiceAt(), [1, 4, 1, 4]);

    // Each file shows the diagnostics of every build's last check, each once: the test build's error in a file both
    // builds hold stays after the program's check, which does not report it, and the error both report shows once.
    const merged = `${process.cwd()}/merged`;
    fs.mkdirSync(`${merged}/source`, { recursive: true });
    fs.writeFileSync(`${merged}/cove.project`, '[project]\nname = "merged"\n');
    fs.writeFileSync(`${merged}/source/main.cove`, 'int main() {\n    return 0;\n}\n');
    fs.writeFileSync(`${merged}/source/geo_test.cove`, 'int x;\nint y;\n');
    covePath = `${process.cwd()}/two-builds-cove`;
    fs.writeFileSync(covePath, '#!/bin/sh\ncat >/dev/null\ncase "$*" in *--tests*) echo "source/geo_test.cove:1:5: ' +
        'error: tests only" >&2;; esac\necho "source/geo_test.cove:2:5: error: both" >&2\n' +
        'printf "fix\\t%s\\t0\\t0\\tx\\n" "$*" >&2\nexit 1\n', { mode: 0o755 });
    vscode.workspace.textDocuments = [];
    index = registerIndex({ subscriptions: [] });
    const mergedChecks = registerCheckOnSave({ subscriptions: [] }, index);
    const [mergedProgram, mergedTests] = targetsOf(`${merged}/source/main.cove`);
    const mergedShown = () => shown.get(`${merged}/source/geo_test.cove`)?.map(d => d.message);
    await mergedChecks.checkNow(mergedTests);
    await mergedChecks.checkNow(mergedProgram);
    assert.deepStrictEqual(mergedShown(), ['tests only', 'both']);
    await mergedChecks.checkNow(mergedProgram);
    assert.deepStrictEqual(mergedShown(), ['tests only', 'both']);
    // The one both report is the last check's, whose fixes are for the text now.
    for (const target of [mergedTests, mergedProgram, mergedTests]) {
        await mergedChecks.checkNow(target);
        const [shared] = shown.get(`${merged}/source/geo_test.cove`).filter(d => d.message === 'both');
        assert.strictEqual(shared.fixes[0].title, `${target.args.join(' ')} --unsaved`);
    }
    covePath = process.env.COVE;
    vscode.workspace.textDocuments = [];

    // Go to Symbol in Workspace checks first each project of the workspace with no index, so that one none of whose
    // files was opened is listed; a second query checks nothing.
    const unopened = `${process.cwd()}/unopened`;
    fs.mkdirSync(`${unopened}/source`, { recursive: true });
    fs.writeFileSync(`${unopened}/cove.project`, '[project]\nname = "unopened"\n');
    fs.writeFileSync(`${unopened}/source/main.cove`, 'int unopened_fn(void) {\n    return 0;\n}\n\nint main() {\n' +
        '    return unopened_fn();\n}\n');
    projectFiles = [`${unopened}/cove.project`];
    index = registerIndex({ subscriptions: [] });
    const unopenedChecks = registerCheckOnSave({ subscriptions: [] }, index);
    require(`${process.env.EXT}/navigation.js`).registerNavigation({ subscriptions: [] }, index, unopenedChecks.checkNow);
    count = spawned.length;
    const listed = await navigators.symbols.provideWorkspaceSymbols('unopened');
    assert.deepStrictEqual([listed.map(symbol => symbol.name), spawned.length], [['unopened_fn'], count + 1]);
    await navigators.symbols.provideWorkspaceSymbols('unopened');
    assert.strictEqual(spawned.length, count + 1);
    projectFiles = [];
})().catch(error => {
    console.error(error);
    process.exit(1);
});

const { parseIndex, lineMapping, declarationOf, docOf, entryOf, placeKey } = require(`${process.env.EXT}/index.js`);
const index = parseIndex(proj, indexFrom('decl\tsource/main.cove\t2\t9\t1\tvariable\t@source/main.cove\t2\t9\t\t\t\n' +
    'use\tsource/main.cove\t2\t14/13\t1\tvariable\t\t\t\t\tread\nunknown\tsource/main.cove\n'));
const records = index.get(`${proj}/source/main.cove`).records;
assert.deepStrictEqual(records.map(r => [r.role, r.line, r.start, r.end, r.kind]), [['decl', 1, 8, 9, 'variable'], ['use', 1, 12, 13, 'variable']]);
assert.deepStrictEqual(records[0].target, { file: `${proj}/source/main.cove`, line: 1, character: 8 });
assert.strictEqual(records[1].target, null);
// A function's `top` line has its type as its detail, and an impl function's its impl as its container, the twelfth
// field; a use of a value its access, the eleventh.
const top = 'top\tsource/main.cove\t1\t5\t3\tmethod\t@source/main.cove\t1\t5\tint (const struct P *)\t';
const call = 'use\tsource/main.cove\t1\t5\t3\tfunction\t@source/main.cove\t1\t5\tint (int)\tcall\t';
const [plain, held, called] = [`${top}\t`, `${top}\tP`, call].map(line => parseIndex(proj, indexFrom(line))
    .get(`${proj}/source/main.cove`).records[0]);
assert.deepStrictEqual([held.detail, held.container, plain.container, called.access], ['int (const struct P *)', 'P',
    '', 'call']);
// A column in UTF-16 units stands after the one in bytes; the entry's lines are those of the text the check read; a partial line names
// a function whose body did not parse, by the place of its name; a header line a file the headers' reading read.
const checkedText = 'int main() {\n    int \u00e9\u00e9 = x;\n}\n';
const fromText = parseIndex(proj, indexFrom('use\tsource/main.cove\t2\t14/12\t1\tvariable\npartial\tsource/main.cove\t1\t5\n' +
    'header\tsource/calc.h\n'), new Map([[`${proj}/source/main.cove`, checkedText]]));
const textEntry = fromText.get(`${proj}/source/main.cove`);
assert.deepStrictEqual([textEntry.records[0].start, textEntry.lines], [11, checkedText.split('\n')]);
assert.deepStrictEqual([...fromText.partial], [[`${proj}/source/main.cove`,
    [{ file: `${proj}/source/main.cove`, line: 0, character: 4, name: 'main', container: '' }]]]);
assert.deepStrictEqual([...fromText.headers], [`${proj}/source/calc.h`]);
assert.deepStrictEqual([...index.partial], []);
// A skip line gives its file a run of lines the build skips, counted from 0, and rename offers each whole word on such
// a line as an edit to confirm, as on a preprocessor line.
const skipIndex = parseIndex(proj, indexFrom('skip\tsource/main.cove\t3\t4\n'));
assert.deepStrictEqual(skipIndex.skips.get(`${proj}/source/main.cove`), [{ first: 2, last: 3 }]);
const skipLines = ['int old = 1;', '#ifdef NEVER', 'old(1);', '#endif', 'old(2);'];
const { preprocessorWords } = require(`${process.env.EXT}/rename.js`);
const skipWords = preprocessorWords('f', skipLines, 'old', 'new', [{ first: 2, last: 2 }]);
assert.deepStrictEqual(skipWords.map(w => [w.from.line, w.from.character, w.text]), [[2, 0, 'new']]);
// An index with a partial line replaces none: a target without an index takes it, one with an index keeps that one,
// marked kept with the broken bodies' places, which the status item and the hover name; a check that printed no index
// keeps it too, marked stopped; either way the target's check has ended. A replaced index starts unmarked.
const keptFile = `${proj}/other/kept.cove`;
const keptStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
const keptItem = statusItem;
fs.mkdirSync(path.dirname(keptFile), { recursive: true });
fs.writeFileSync(keptFile, 'S');
const keptDocument = { languageId: 'cove', uri: { fsPath: keptFile }, getText: () => 'S' };
const keptEntry = () => entryOf(keptDocument);
const keptKind = () => keptEntry().entry.records[0].kind;
const keptLine = (kind, more = '') => indexFrom(`top\tkept.cove\t1\t1\t1\t${kind}\t@kept.cove\t1\t1\n${more}`);
keptStore.update(checkTarget(keptFile), keptLine('struct', 'partial\tkept.cove\t1\t1\n'));
assert.ok(keptKind() === 'struct' && keptStore.has(checkTarget(keptFile)) && keptEntry().index.kept.earlier === false);
keptStore.update(checkTarget(keptFile), keptLine('function'));
keptStore.outdate(keptFile);
assert.deepStrictEqual(keptStore.staleTargets(), [checkTarget(keptFile)]);
vscode.window.activeTextEditor = { document: keptDocument };
keptStore.update(checkTarget(keptFile), keptLine('variable', 'partial\tkept.cove\t1\t1\n'));
assert.ok(keptKind() === 'function' && keptStore.has(checkTarget(keptFile)));
assert.deepStrictEqual([keptEntry().index.kept, keptStore.staleTargets()],
    [{ bodies: [{ file: keptFile, line: 0, character: 0, name: 'S', container: '' }], stopped: false, earlier: true },
    []]);
assert.deepStrictEqual([keptItem.shown, keptItem.text, keptItem.tooltip], [true, '$(history) Cove: earlier index',
    "kept.cove:1: the body of 'S' does not parse, so the editor answers from an earlier check"]);
const keptHover = hoverer.provideHover(keptDocument, { line: 0, character: 0 });
assert.ok(keptHover.contents.value.endsWith('\n\n*From an earlier check: kept.cove:1 does not parse.*'));
keptStore.update(checkTarget(keptFile), '');
assert.deepStrictEqual([keptEntry().index.kept.stopped, keptItem.tooltip.startsWith('The last check stopped before ' +
    'name resolution')], [true, true]);
assert.match(hoverer.provideHover(keptDocument, { line: 0, character: 0 }).contents.value,
    /\*From an earlier check: the last check stopped before name resolution\.\*$/);
keptStore.update(checkTarget(keptFile), keptLine('struct', 'header\t/usr/include/x.h\n'));
assert.deepStrictEqual([keptEntry().index.kept, keptItem.shown], [undefined, false]);
// A build's first check that stops has no earlier index: the item says the index is incomplete, not earlier.
const firstFile = `${proj}/other/first.cove`;
vscode.window.activeTextEditor = { document: { ...keptDocument, uri: { fsPath: firstFile } } };
keptStore.update(checkTarget(firstFile), '');
assert.deepStrictEqual([keptItem.shown, keptItem.text, keptItem.tooltip.endsWith('so the editor has no index')], [true,
    '$(warning) Cove: incomplete index', true]);
// A second check that stops keeps no index whose own check stopped: it stores its own, no earlier check's either.
keptStore.update(checkTarget(firstFile), '');
assert.deepStrictEqual([keptItem.text, keptStore.indexOf(checkTarget(firstFile)).kept.earlier],
    ['$(warning) Cove: incomplete index', false]);
// An index is kept only if it has every body the new check left out, and the texts name the bodies each left out.
const pairFile = `${proj}/other/pair.cove`;
fs.writeFileSync(pairFile, 'A\nB');
const pairDocument = { languageId: 'cove', uri: { fsPath: pairFile }, getText: () => 'A\nB' };
const pairLines = (...left) => indexFrom('top\tpair.cove\t1\t1\t1\tfunction\t@pair.cove\t1\t1\t\t\t\n' +
    left.map(line => `partial\tpair.cove\t${line}\t1\n`).join(''));
const pairHover = () => hoverer.provideHover(pairDocument, { line: 0, character: 0 }).contents.value;
const pairState = () => [keptItem.text, keptItem.tooltip, /\*From an earlier check.*\*$|$/.exec(pairHover())[0]];
vscode.window.activeTextEditor = { document: pairDocument };
keptStore.update(checkTarget(pairFile), pairLines(1));
keptStore.update(checkTarget(pairFile), '');
assert.deepStrictEqual(pairState(), ['$(history) Cove: earlier index', 'The last check stopped before name ' +
    'resolution, as after a syntax error outside a function body, so the editor answers from an earlier check, ' +
    "which left out the body of 'A' in pair.cove", "*From an earlier check, which left out the body of 'A' in " +
    'pair.cove: the last check stopped before name resolution.*']);
keptStore.update(checkTarget(pairFile), pairLines(2));
assert.deepStrictEqual(pairState().slice(0, 2), ['$(history) Cove: earlier index', "pair.cove:2: the body of 'B' " +
    "does not parse, so the editor answers from an earlier check, which left out the body of 'A' in pair.cove"]);
keptStore.update(checkTarget(pairFile), pairLines(1));
assert.deepStrictEqual(pairState(), ['$(warning) Cove: incomplete index', "pair.cove:1: the body of 'A' does not " +
    'parse, so the editor knows none of its names yet', '']);
// Two impls' functions of one name in one file are two bodies, told apart by their impls, the container of the `top`
// record at their place.
const implsFile = `${proj}/other/impls.cove`;
fs.writeFileSync(implsFile, 'make\nmake');
const implLines = (...left) => indexFrom([1, 2].map(line => `top\timpls.cove\t${line}\t1\t4\tfunction\t@impls.cove\t${line}\t1\t` +
    `\t\t${line === 1 ? 'A' : 'B'}\n`).join('') + left.map(line => `partial\timpls.cove\t${line}\t1\n`).join(''));
keptStore.update(checkTarget(implsFile), implLines(1));
keptStore.update(checkTarget(implsFile), implLines(2));
assert.deepStrictEqual([keptStore.indexOf(checkTarget(implsFile)).kept.earlier,
    keptStore.indexOf(checkTarget(implsFile)).own.bodies.map(b => b.container)], [true, ['A']]);
fs.rmSync(implsFile);
fs.rmSync(pairFile);
vscode.window.activeTextEditor = { document: keptDocument };
fs.rmSync(keptFile);
assert.deepStrictEqual([keptStore.readersOf('/usr/include/x.h'), keptStore.readersOf('/usr/include/y.h')],
    [[checkTarget(keptFile)], []]);
// Current: an index that is not stale, and has read the file as it is now or does not hold it.
assert.deepStrictEqual([keptStore.isCurrent(checkTarget(keptFile), keptFile),
    keptStore.isCurrent(checkTarget(keptFile), `${proj}/other/none.cove`)], [false, true]);
vscode.window.activeTextEditor = undefined;
const moved = lineMapping(['a', 'b', 'c', 'd'], ['a', 'x', 'y', 'c', 'd']);
assert.deepStrictEqual([0, 1, 2, 3].map(moved.toCurrent), [0, -1, 3, 4]);
assert.deepStrictEqual([0, 1, 2, 3, 4].map(moved.toSaved), [0, -1, -1, 2, 3]);
// Edits in several places: the lines between them stay related, a repeated line only by a related line next to it.
for (const [before, now, lines] of [
    ['a b c d e', 'a B c D e', '0 - 2 - 4'],                     // two edited lines
    ['a b c d e', 'x a b y y c d', '1 2 5 6 -'],                 // insertions above and between, a deletion below
    ['f } g } h }', 'F } g } H }', '- 1 2 3 - 5'],               // each `}` follows its neighbour
    ['a } b } c', 'A } B } C', '- - - - -'],                     // `}` between edited lines: cannot tell which
    ['a b c d', 'c d a b', '- - 0 1'],                           // of two parts that changed places, one
    ['a x b c y d', 'a X c b Y d', '0 - - 2 - 5'],               // of two lines that did between edits, one
    ['a\r } b\r }\r c', 'a } b } c', '0 1 2 3 4'],                 // mixed line ends, which VS Code makes one kind
    ['a b', '', '- -'], ['', 'a b', ''],
]) {
    const [saved, current] = [before, now].map(text => text.split(' ').filter(Boolean));
    const { toCurrent } = lineMapping(saved, current);
    assert.strictEqual(saved.map((_, n) => (toCurrent(n) < 0 ? '-' : toCurrent(n))).join(' '), lines, `${before} | ${now}`);
}
// For any two texts, related lines are equal, related both ways and in one order. Every run draws the same texts.
let drawn = 1;
const draw = below => (drawn = (drawn * 48271) % 2147483647) % below; // the minimal standard generator
for (let round = 0; round < 20000; round++) {
    const [saved, current] = [0, 1].map(() => Array.from({ length: draw(12) }, () => 'abcdefgh}'[draw(9)]));
    const { toCurrent, toSaved } = lineMapping(saved, current);
    const related = saved.map((_, n) => [n, toCurrent(n)]).filter(([, at]) => at >= 0);
    assert.ok(related.every(([n, at], i) => saved[n] === current[at] && toSaved(at) === n &&
        (i === 0 || related[i - 1][1] < at)), `${saved.join(' ')} | ${current.join(' ')}`);
    assert.strictEqual(current.filter((_, at) => toSaved(at) >= 0).length, related.length);
}
// While an earlier index is kept, definition gives the line a declaration between two edits is on now, and for one
// edited itself where the edited lines start: at its column while that line has the same text up to and with its name,
// else at the line's start, as where it is another declaration's, and at the file's first line when no line above it is
// left.
{
    const file = `${proj}/other/between.cove`;
    const text = ['int first() {', '}', 'int add(int a) {', '    return a;', '}', 'int last() {', '    return add(1);', '}']
        .join('\n');
    const store = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
    fs.writeFileSync(file, text);
    store.update(checkTarget(file), indexFrom('use\tbetween.cove\t4\t12\t1\tparameter\t@between.cove\t3\t13\n' +
        'use\tbetween.cove\t7\t12\t3\tfunction\t@between.cove\t3\t5\n'));
    store.update(checkTarget(file), '');
    const at = (now, line, character) => {
        const document = { languageId: 'cove', uri: { fsPath: file }, getText: () => now };
        vscode.workspace.textDocuments = [document];
        return definer.provideDefinition(document, { line, character })?.range.at;
    };
    const edited = text.replace('first() {', 'first() {\n    int x;\n    int y;').replace('last() {', 'last() {\n    int = ;');
    assert.deepStrictEqual(at(edited, 9, 12), [4, 4, 4, 4]);
    assert.deepStrictEqual(at(edited, 5, 12), [4, 12, 4, 12]);
    assert.deepStrictEqual(at(edited.replace('add(int a)', 'add(int b, int a)'), 9, 12), [4, 4, 4, 4]);
    assert.deepStrictEqual(at(edited.replace('int add(int a)', 'static int add(int a)'), 9, 12), [4, 0, 4, 0]);
    assert.deepStrictEqual(at(text.replace('int first() {\n}\nint add(int a)', '\nint add(int b, int a)'), 5, 12),
        [0, 0, 0, 0]);
    // The line there declares another name: one written above `add`, one that starts with its name, the one below it.
    assert.deepStrictEqual(at(edited.replace('int add(int a)', 'int sub();\nint add(int b)'), 10, 12), [4, 0, 4, 0]);
    assert.deepStrictEqual(at(edited.replace('int add(int a)', 'int adder(int a)'), 9, 12), [4, 0, 4, 0]);
    assert.deepStrictEqual(at(text.replace('int add(int a) {\n    return a;\n}\n', ''), 3, 12), [2, 0, 2, 0]);
    vscode.workspace.textDocuments = [];
    fs.rmSync(file);
}
// A place in a C header follows the edits made since the check read the header, as one in a Cove file does. A row per
// edit: the definition of `two`, which its implementation is too, the type definition of `p`, the item of `half`, the
// hover on `two` and the callers of `two` and of `half`, whom `via`, which only calls `two` through `M`, never calls.
// A declaration on an edited line is shown as the check read it.
{
    const dir = `${process.cwd()}/edited`;
    const file = `${dir}/main.cove`;
    const header = `${dir}/m.h`;
    const written = '/* A point. */\ntypedef struct { int x; } point_t;\n\n/* Doubles. */\nint two(int x);\n' +
        'int half(int x);\n#define M two\n';
    const text = 'import c "m.h";\n\nint use(point_t p) {\n    return two(p.x) + half(0);\n}\n\nint via() {\n' +
        '    return M(1);\n}\n\nint main() {\n    return use((point_t){ 0 }) - via();\n}\n';
    const store = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
    const { registerNavigation } = require(`${process.env.EXT}/navigation.js`);
    const { registerCompletion } = require(`${process.env.EXT}/completion.js`);
    const { registerParameterHints } = require(`${process.env.EXT}/hints.js`);
    [registerNavigation, registerCompletion, registerParameterHints].forEach(add => add({ subscriptions: [] }));
    const document = { languageId: 'cove', uri: { scheme: 'file', fsPath: file }, getText: () => text,
        lineAt: n => ({ text: text.split('\n')[n] }) };
    vscode.workspace.textDocuments = [document];
    fs.mkdirSync(dir);
    fs.writeFileSync(header, written);
    fs.writeFileSync(file, text);
    const check = () => childProcess.execFileSync(process.env.COVE, ['check', '--index', 'main.cove'],
        { maxBuffer: indexBytes, cwd: dir }).toString();
    const [two, half, point] = [[3, 12], [3, 23], [2, 16]].map(([line, character]) => ({ line, character }));
    const start = ({ range }) => range.at.slice(0, 2).join(':');
    const defined = () => start(definer.provideDefinition(document, two));
    const callers = at => {
        const item = navigators.calls.prepareCallHierarchy(document, at);
        const calls = navigators.calls.provideCallHierarchyIncomingCalls(item);
        return [item.name, start(item), calls.map(({ from, fromRanges }) => `${from.name}@${fromRanges.map(({ at }) =>
            at.slice(0, 2).join(':'))}`).sort().join(' ')].join(' ');
    };
    const hovered = () => {
        const { value, plain } = hoverer.provideHover(document, two).contents;
        return [value.split('```')[1].slice(2, -1), ...plain ?? []].join(' | ');
    };
    const shown = () => [defined(), start(navigators.typeDefinition.provideTypeDefinition(document, point)), hovered(),
        callers(two), callers(half)];
    const doubles = 'int two(int x); | Doubles.';
    const kept = check();
    store.update(checkTarget(file), kept);

    for (const [edit, now, ...expected] of [
        ['none', written, '4:4', '1:26', '4:4', '5:4'],
        ['lines above', `#include <stddef.h>\n\n${written}`, '6:4', '3:26', '6:4', '7:4'],
        ['its line edited', written.replace('int two(int x)', 'long two(long x)'), '4:0', '1:26', '4:0', '5:4'],
        ['its line deleted', written.replace('int two(int x);\n', ''), '4:0', '1:26', '4:0', '4:4'],
        ['the file emptied', '', '0:0', '0:0', '0:0', '0:0'],
        ['the file deleted', null, '0:0', '0:0', '0:0', '0:0'],
    ]) {
        now === null ? fs.rmSync(header) : fs.writeFileSync(header, now);
        const [definition, type, item, other] = expected;
        assert.deepStrictEqual(shown(), [definition, type, doubles, `two ${item} use@3:11 via@7:11`,
            `half ${other} use@3:22`], edit);
        assert.deepStrictEqual(navigators.implementation.provideImplementation(document, two).map(start), [definition],
            edit);
        assert.strictEqual(referencer.provideReferences(document, two, { includeDeclaration: true }).length, 1, edit);
    }

    // The section of a file whose text is not the one the check read, by the hash cove gives of that, as a file gone or
    // written since, has no digest, so the next index's is read again. A header's has no lines either: definition
    // gives the file's first line, hover and completion's details say that they cannot tell, and a hint keeps the
    // signature.
    const unknown = "/* cannot tell: the text the check read may not be the one in the declaration's file */";
    const completed = () => completer.provideCompletionItems(document, { line: 3, character: 13 })
        .find(i => i.label === 'two').detail;
    const hinted = () => hinter.provideSignatureHelp(document, { line: 3, character: 15 }, {},
        { triggerKind: vscode.SignatureHelpTriggerKind.TriggerCharacter }).signatures[0].label;
    const update = (...texts) => store.update(checkTarget(file), kept, ...texts);
    const forget = () => store.update(checkTarget(file), indexFrom(''));
    forget();
    update();
    assert.deepStrictEqual([defined(), hovered()], ['0:0', unknown]); // the header is still gone
    fs.writeFileSync(header, written);
    update();
    assert.deepStrictEqual([defined(), hovered()], ['4:4', doubles]);
    forget();
    fs.writeFileSync(header, '#pragma once\n' + written);
    fs.writeFileSync(file, `\n${text}`);
    update();
    fs.writeFileSync(file, text);
    update();
    assert.deepStrictEqual([defined(), hovered(), callers(two), completed(), hinted()],
        ['0:0', unknown, 'two 0:0 use@3:11 via@7:11', unknown, 'int two(int)']);
    fs.writeFileSync(header, written);
    update();
    assert.deepStrictEqual([defined(), hovered(), completed()], ['4:4', doubles, 'int two(int x);']);
    fs.writeFileSync(header, '#pragma once\n' + written);
    update(); // the section kept by its digest keeps its lines
    assert.deepStrictEqual([defined(), hovered()], ['5:4', doubles]);

    // A comment reworded, no line moved: the section's digest covers the header's text, so the next check's is read.
    fs.writeFileSync(header, written.replace('Doubles', 'Twice x'));
    store.update(checkTarget(file), check());
    assert.strictEqual(hovered(), 'int two(int x); | Twice x.');

    // A `\r` alone ends a line for libclang and for VS Code, which gives an open document one kind of line end.
    fs.writeFileSync(header, `/* A.\r */\r\n${written}`);
    store.update(checkTarget(file), check());
    vscode.workspace.textDocuments = [document, { languageId: 'c', uri: { scheme: 'file', fsPath: header },
        getText: () => `/* A.\r\n */\r\n${written.replace(/\n/g, '\r\n')}` }];
    assert.deepStrictEqual([defined(), hovered()], ['6:4', doubles]);
    vscode.workspace.textDocuments = [document];

    // A header with unsaved edits has the lines of the text cove was sent, whatever the file on disk holds.
    fs.writeFileSync(header, `\n\n\n${written}`);
    forget();
    update(new Map([[header, written]]));
    assert.deepStrictEqual([defined(), hovered()], ['7:4', doubles]);
    vscode.workspace.textDocuments = [];
    forget();
    fs.rmSync(dir, { recursive: true });
}
// A header that cove names by a `..` after a symbolic link is another file than the path without the link's name, here
// the project's own header of that name: hover says that it cannot tell for both, never with the other's lines.
{
    const dir = `${process.cwd()}/links`;
    const store = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
    const text = 'import c "m.h";\nimport c "inc/n.h";\n\nint main() {\n    return two(1) + four(1);\n}\n';
    const file = `${dir}/p/main.cove`;
    const document = { languageId: 'cove', uri: { scheme: 'file', fsPath: file }, getText: () => text,
        lineAt: n => ({ text: text.split('\n')[n] }) };
    ['p', 'ext/inc'].forEach(name => fs.mkdirSync(`${dir}/${name}`, { recursive: true }));
    fs.symlinkSync('../ext/inc', `${dir}/p/inc`);
    fs.writeFileSync(file, text);
    fs.writeFileSync(`${dir}/p/m.h`, '#pragma once\nint two(int x);\n');
    fs.writeFileSync(`${dir}/ext/m.h`, '\n\nint four(int x);\n');
    fs.writeFileSync(`${dir}/ext/inc/n.h`, '#include "../m.h"\n');
    store.update(checkTarget(file), childProcess.execFileSync(process.env.COVE, ['check', '--index', 'main.cove'],
        { maxBuffer: indexBytes, cwd: `${dir}/p`, stdio: ['ignore', 'pipe', 'ignore'] }).toString());
    vscode.workspace.textDocuments = [document];
    const unknown = "\n```c\n/* cannot tell: the text the check read may not be the one in the declaration's file */\n```\n";
    assert.deepStrictEqual([11, 20].map(character => [
        hoverer.provideHover(document, { line: 4, character }).contents.value,
        definer.provideDefinition(document, { line: 4, character }).range.at.slice(0, 2)]),
    [[unknown, [0, 0]], [unknown, [0, 0]]]);
    vscode.workspace.textDocuments = [];
    store.update(checkTarget(file), indexFrom(''));
    fs.rmSync(dir, { recursive: true });
}
// Go to Implementation gives the impls on a C type, by its tag and by a typedef, also after an edit of the line that
// declares either; and none of another typedef that a later check of another program found where this one was.
{
    const dir = `${process.cwd()}/impls`;
    const store = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
    require(`${process.env.EXT}/navigation.js`).registerNavigation({ subscriptions: [] });
    const program = tag => `import c "p.h";\n\nimpl struct ${tag} {\n    int get() const {\n        return self.x;\n    }\n}\n\n` +
        `int main() {\n    struct ${tag} p = { 0 };\n    ${tag}_t *q = &p;\n\n    return q.get();\n}\n`;
    const written = 'struct point { int x; };\nstruct other { int x; };\ntypedef struct point point_t;\n';
    const check = name => store.update(checkTarget(`${dir}/${name}.cove`), childProcess.execFileSync(process.env.COVE,
        ['check', '--index', `${name}.cove`], { maxBuffer: indexBytes, cwd: dir }).toString());
    const document = { uri: { fsPath: `${dir}/point.cove` }, getText: () => program('point') };
    const found = (line, character) => navigators.implementation.provideImplementation(document, { line, character })
        .map(({ uri, range }) => `${path.basename(uri.fsPath)}:${range.at.slice(0, 2).join(':')}`);
    fs.mkdirSync(dir);
    fs.writeFileSync(`${dir}/p.h`, written);
    ['point', 'other'].forEach(tag => fs.writeFileSync(`${dir}/${tag}.cove`, program(tag)));
    check('point');

    for (const edited of [written, written.replace('point { int x;', 'point { int x; int y;'),
        written.replace('typedef struct point', 'typedef const struct point'),
        written.replace('typedef', 'typedef struct other other_t;\ntypedef')]) {
        fs.writeFileSync(`${dir}/p.h`, edited);
        assert.deepStrictEqual([found(9, 11), found(10, 4)], [['point.cove:2:12'], ['point.cove:2:12']], edited);
    }

    check('other');
    assert.deepStrictEqual(found(10, 4), ['point.cove:2:12']);
    ['point', 'other'].forEach(tag => store.update(checkTarget(`${dir}/${tag}.cove`), indexFrom('')));
    fs.rmSync(dir, { recursive: true });
}
assert.strictEqual(declarationOf(['    struct Point {'], 0), 'struct Point');
// A doc comment at the range a `doc` line gives (cove's rule, which test_index.sh pins), its lines without markers and
// indentation; a declaration's last line is cut where its doc comment starts, and comments inside it stay as written.
for (const [lines, range, doc] of [
    [['/** The elements in use. */', 'size_t len() const;'], [0, 0, 0, 28], 'The elements in use.'],
    [['/**', ' * A.', ' * B.', ' */', 'int f();'], [0, 0, 3, 3], 'A.\nB.'],
    [['    T *_data;    // the elements'], [0, 17, 0, 32], 'the elements'],
    [['// a', '// b', 'int f();'], [0, 0, 1, 4], 'a\nb'],
    [['/* Write formatted output to STREAM.', '', '   This function is a possible cancellation point.  */',
        'extern int fprintf (FILE *s);'], [0, 0, 2, 56], 'Write formatted output to STREAM.\n\nThis function is a possible ' +
        'cancellation point.'],
    [['int n = 1\'000; // thousand'], [0, 15, 0, 26], 'thousand'],
    // A fence's lines lose only their marker and the space after it, so code keeps its indentation; others are trimmed.
    [['/**', ' * Appends a value.', ' *     return false;', ' * ```cove', ' * if (x) {', ' *     return false;', ' * }',
        ' * ```', ' */'], [0, 0, 8, 3], 'Appends a value.\nreturn false;\n```cove\nif (x) {\n    return false;\n}\n```'],
    // A `Cost:` label outside a fence ends in a hard line break, so hover shows it on its own line; inside one it is code.
    [['/**', ' * Pops.', ' *', ' * Cost:', ' * O(1).', ' * ```cove', ' * Cost:', ' * ```', ' */'], [0, 0, 8, 3],
        'Pops.\n\nCost:  \nO(1).\n```cove\nCost:\n```'],
]) {
    const [line, character, endLine, end] = range;
    assert.strictEqual(docOf(lines, { line, character, endLine, end }), doc, lines.join(' | '));
}
assert.strictEqual(docOf(['int y;'], undefined), '');
assert.strictEqual(declarationOf(['    T *_data;    // the elements'], 0, 0, { line: 0, character: 17 }), 'T *_data;');
assert.strictEqual(declarationOf(['int f(/* x */ int a); /* doc */'], 0, 0, { line: 0, character: 22 }),
    'int f(/* x */ int a);');
assert.strictEqual(declarationOf(['int n = 1\'000; // thousand'], 0, 0, { line: 0, character: 15 }), "int n = 1'000;");
// A declaration over the lines its span gives, up to eight, each without the first line's indentation: a type on the
// line above the name, a parameter list over two lines; a bracket in a string extends nothing.
assert.strictEqual(declarationOf(['static int', 'twice(int x)', '{'], 0, 1), 'static int\ntwice(int x)');
assert.strictEqual(declarationOf(['int add(int a,', '        int b) {'], 0, 1), 'int add(int a,\n        int b)');
assert.strictEqual(declarationOf(['    int f(int a,', '          int b) const {'], 0, 1),
    'int f(int a,\n      int b) const');
assert.strictEqual(declarationOf(['int g(', ...Array(8).fill('    int x,')], 0, 8).split('\n').length, 8);
assert.strictEqual(declarationOf(['const char *open = "(";', 'int next;'], 0), 'const char *open = "(";');
// The targets of a file: its own, then the project's other build when there is one; a test build only when a test
// file exists, a program only with source/main.cove.
const geo = `${process.cwd()}/geo`;
fs.mkdirSync(`${geo}/source`, { recursive: true });
fs.writeFileSync(`${geo}/cove.project`, '[project]\nname = "geo"\n');
fs.writeFileSync(`${geo}/source/geo.cove`, ['struct Point {\n    int x;\n    int y;\n}\n',
    'trait Area {\n    int area() const;\n}\n', 'impl Point {\n    int sum() const {\n        return self.x + self.y;\n    }\n}\n',
    'impl Area for Point {\n    int area() const {\n        return self.x * self.y;\n    }\n}\n'].join('\n'));
fs.writeFileSync(`${geo}/source/main.cove`, 'import geo { Point };\n\nint main() {\n    Point p = { .x = 2, .y = 3 };\n\n' +
    '    return p.sum() + geo::Area::area(&p) - 11;\n}\n');
fs.writeFileSync(`${geo}/source/geo_test.cove`, 'import std::test;\nimport geo { Point };\n\n[[test]] void sums() {\n' +
    '    Point p = { 1, 2 };\n    test::check(p.sum() == 3);\n}\n');
const program = cwd => ({ key: cwd, cwd, args: ['check', '--index'] });
const tests = cwd => ({ key: cwd, cwd, args: ['check', '--tests', '--index'] });
assert.deepStrictEqual(targetsOf(`${geo}/source/geo.cove`), [program(geo), tests(geo)]);
assert.deepStrictEqual(targetsOf(`${geo}/source/geo_test.cove`), [tests(geo), program(geo)]);
assert.deepStrictEqual(targetsOf(`${lib}/source/twice.cove`), [tests(lib)]);
assert.deepStrictEqual(targetsOf(`${proj}/source/main.cove`), [program(proj)]);
assert.deepStrictEqual(targetsOf(`${proj}/other/c.cove`), [checkTarget(`${proj}/other/c.cove`)]);
// A test file under a directory whose name starts with `.` is none, as cove test skips it.
const dotted = `${process.cwd()}/dotted`;
fs.mkdirSync(`${dotted}/source/.old`, { recursive: true });
fs.writeFileSync(`${dotted}/cove.project`, '[project]\nname = "dotted"\n');
fs.writeFileSync(`${dotted}/source/main.cove`, 'int main() {\n    return 0;\n}\n');
fs.writeFileSync(`${dotted}/source/.old/main_test.cove`, '');
assert.deepStrictEqual(targetsOf(`${dotted}/source/main.cove`), [program(dotted)]);
// A file under source/ that no build loads, with every index of its targets current: the status item says so.
fs.writeFileSync(`${dotted}/source/old.cove`, 'int old(void) {\n    return 0;\n}\n');
const dottedStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
const dottedItem = statusItem;
const oldDocument = { languageId: 'cove', uri: { fsPath: `${dotted}/source/old.cove` }, getText: () => '' };
vscode.window.activeTextEditor = { document: oldDocument };
dottedStore.update(program(dotted), childProcess.execFileSync(process.env.COVE, ['check', '--index'],
    { maxBuffer: indexBytes, cwd: dotted })
    .toString());
assert.deepStrictEqual([dottedItem.shown, dottedItem.text, dottedItem.tooltip], [true,
    '$(circle-slash) Cove: not in any build', 'No build of this project loads this file, so no check reads it']);
// An index a check kept, as one that stopped, may be of a check before the file was loaded, so it does not tell: the
// item says that the last check stopped instead.
dottedStore.update(program(dotted), '');
assert.deepStrictEqual([dottedItem.shown, dottedItem.text], [true, '$(history) Cove: earlier index']);
assert.match(dottedItem.tooltip, /^The last check stopped before name resolution/);
vscode.window.activeTextEditor = { document: { ...oldDocument, uri: { fsPath: `${dotted}/source/main.cove` } } };
dottedStore.update(program(dotted), childProcess.execFileSync(process.env.COVE, ['check', '--index'],
    { maxBuffer: indexBytes, cwd: dotted })
    .toString());
assert.ok(!dottedItem.shown);
vscode.window.activeTextEditor = undefined;
// An index is current after its update, stale once a file it holds is saved, until the next update; a file it does not
// hold leaves it current.
const geoStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
const geoIndex = args => childProcess.execFileSync(process.env.COVE, args,
    { maxBuffer: indexBytes, cwd: geo }).toString();
geoStore.update(program(geo), geoIndex(['check', '--index']));
assert.ok(geoStore.has(program(geo)));
geoStore.outdate(`${geo}/source/geo.cove`);
assert.ok(!geoStore.has(program(geo)));
geoStore.update(program(geo), geoIndex(['check', '--index']));
geoStore.outdate(`${geo}/source/geo_test.cove`);
assert.ok(geoStore.has(program(geo)));
// References over both builds' indexes, each place once: `sum`'s uses in main.cove and in the test file; a trait's
// function and the impl's that defines it as one group, from either; `self` only within its method.
geoStore.update(tests(geo), geoIndex(['check', '--tests', '--index']));
const geoLines = fs.readFileSync(`${geo}/source/geo.cove`, 'utf8').split('\n');
const referred = (line, character, includeDeclaration = false) => referencer.provideReferences(
    { uri: { fsPath: `${geo}/source/geo.cove` }, getText: () => geoLines.join('\n') }, { line, character },
    { includeDeclaration }).map(l => `${path.basename(l.uri.fsPath)}:${l.range.start.line}:${l.range.start.character}`)
    .sort();
assert.deepStrictEqual(referred(10, 8), ['geo_test.cove:5:18', 'main.cove:5:13']);
assert.deepStrictEqual(referred(6, 8), ['main.cove:5:32']);
assert.deepStrictEqual(referred(16, 8), ['main.cove:5:32']);
assert.deepStrictEqual(referred(6, 8, true), ['geo.cove:16:8', 'geo.cove:6:8', 'main.cove:5:32']);
assert.deepStrictEqual(referred(16, 8, true), ['geo.cove:16:8', 'geo.cove:6:8', 'main.cove:5:32']);
assert.deepStrictEqual(referred(11, 15, true), ['geo.cove:11:15', 'geo.cove:11:24']);
// After a save that moves geo.cove's lines, the test build's index, read before it and not checked again, still matches
// by the lines the save left alone: `sum`, a line lower now, keeps its use in the test file, its declaration once.
fs.writeFileSync(`${geo}/source/geo.cove`, `// moved\n${geoLines.join('\n')}`);
geoStore.update(program(geo), geoIndex(['check', '--index']));
geoLines.unshift('// moved');
assert.deepStrictEqual(referred(11, 8), ['geo_test.cove:5:18', 'main.cove:5:13']);
assert.deepStrictEqual(referred(11, 8, true), ['geo.cove:11:8', 'geo_test.cove:5:18', 'main.cove:5:13']);
// A save that edits lines in place: the stale index's places on them match nothing, so `x` keeps only the current
// uses, the trait's `area` gains no `self` of the edited impl line, and the impl's `area` still reaches the trait.
geoStore.update(tests(geo), geoIndex(['check', '--tests', '--index']));
geoLines[12] = '        return self.y + self.x;';
geoLines[17] = '    int area() const {    // edited';
fs.writeFileSync(`${geo}/source/geo.cove`, geoLines.join('\n'));
geoStore.update(program(geo), geoIndex(['check', '--index']));
assert.deepStrictEqual(referred(2, 8), ['geo.cove:12:29', 'geo.cove:18:20', 'main.cove:3:17']);
assert.deepStrictEqual(referred(7, 8), ['main.cove:5:32']);
assert.deepStrictEqual(referred(17, 8, true), ['geo.cove:17:8', 'geo.cove:7:8', 'main.cove:5:32']);
// With an unsaved edit on the line of `x`'s declaration, references from main.cove still list its uses, within the
// index main.cove's target has, each where it is in the buffer now.
const mainLines = fs.readFileSync(`${geo}/source/main.cove`, 'utf8').split('\n');
const unsaved = geoLines.map((text, n) => (n === 2 ? '    int x;    // horizontal' : text));
vscode.workspace.textDocuments = [{ uri: { fsPath: `${geo}/source/geo.cove` }, getText: () => unsaved.join('\n') }];
const fromMain = referencer.provideReferences({ uri: { fsPath: `${geo}/source/main.cove` },
    getText: () => mainLines.join('\n') }, { line: 3, character: 17 }, { includeDeclaration: false });
assert.deepStrictEqual(fromMain.map(l => `${path.basename(l.uri.fsPath)}:${l.range.start.line}:${l.range.start.character}`)
    .sort(), ['geo.cove:12:29', 'geo.cove:18:20', 'main.cove:3:17']);
vscode.workspace.textDocuments = [];
const { membersAt, moduleNames, scopeNames } = require(`${process.env.EXT}/completion.js`);
fs.writeFileSync(`${proj}/source/shapes.cove`, 'struct Base {\n    int id;\n}\n\nstatic int hidden;\n');
fs.writeFileSync(`${proj}/source/use.cove`, 'import shapes;\n\nvoid f(const Circle *c) {\n    c.\n}\n');
// After `.`, the members of the type the dot line at the operator gives, in rank order: a method only of an impl in the
// file's scope, unless no scope decides it, as for a bound's; a `_` member only in its own file; none where no dot line
// is.
const shapes = parseIndex(proj, indexFrom([
    'use\tsource/use.cove\t1\t8\t6\tnamespace\t@source/shapes.cove\t1\t1\t\t\t',
    'decl\tsource/use.cove\t3\t22\t1\tparameter\t@source/use.cove\t3\t22\tconst struct Circle *\t\t',
    'top\tsource/shapes.cove\t1\t8\t4\tstruct\t@source/shapes.cove\t1\t8\t\t\t',
    'top\tsource/shapes.cove\t5\t12\t6\tvariable\t@source/shapes.cove\t5\t12\t\t\t',
    'dot\tsource/use.cove\t4\t6\t@source/shapes.cove\tconst struct Circle *',
    'member\tsource/shapes.cove\tconst struct Circle *\tbase\tcomposed\t@source/shapes.cove\t12\t18\tstruct Base\t1\t0\t\t1\t',
    'member\tsource/shapes.cove\tconst struct Circle *\tr\tproperty\t@source/shapes.cove\t13\t9\tint\t1\t0\t\t1\t',
    'member\tsource/shapes.cove\tconst struct Circle *\t_secret\tproperty\t@source/shapes.cove\t14\t9\tint\t1\t0\t\t1\t',
    'member\tsource/shapes.cove\tconst struct Circle *\tarea\tmethod\t@source/hidden.cove\t8\t9\tint (const T *)\t2\t0\t\t1\t',
    'member\tsource/shapes.cove\tconst struct Circle *\thidden\tmethod\t@source/hidden.cove\t4\t9\tint (const struct Base *)\t2\t1\t\t1\t',
    'member\tsource/shapes.cove\tconst struct Circle *\tid\tproperty\t@source/shapes.cove\t2\t9\tint\t2\t0\t\t1\t',
    'member\tsource/shapes.cove\tconst struct Circle *\tident\tmethod\t@source/shapes.cove\t9\t9\tint (const struct Base *)\t2\t1\t\t1\t',
    'member\tsource/shapes.cove\tconst struct Circle *\tpassed\tmethod\t@source/passed.cove\t4\t9\tint (const struct Base *)\t2\t1\t\t1\t',
    'member\tsource/shapes.cove\tconst struct Circle *\tr\tproperty\t@source/shapes.cove\t20\t9\tlong\t2\t0\t\t1\t',
    'scope\tsource/use.cove\t@source/use.cove',
    'scope\tsource/use.cove\t@source/shapes.cove',
    'scope\tsource/use.cove\t@source/passed.cove',
].join('\n')));
const file = `${proj}/source/use.cove`;
const use = shapes.get(file);
const typed = (text, character = text.length) => {
    const found = { index: shapes, entry: use, mapping: lineMapping(use.lines, use.lines) };
    const members = membersAt(found, file, { line: 3, character }, text.slice(0, character));
    return members && [...members.keys()];
};
assert.deepStrictEqual(typed('    c.'), ['base', 'r', 'area', 'id', 'ident', 'passed']);
assert.deepStrictEqual(typed('    c.id', 6), ['base', 'r', 'area', 'id', 'ident', 'passed']);
assert.strictEqual(typed('    c.r.'), null);
const shapesMembers = membersAt({ index: shapes, entry: use, mapping: lineMapping(use.lines, use.lines) }, file,
    { line: 3, character: 6 }, '    c.');
assert.deepStrictEqual([shapesMembers.get('r').type, shapesMembers.get('r').rank], ['int', 1]);
fs.writeFileSync(`${proj}/source/app.cove`, 'import lib;\n');
const libs = parseIndex(proj, indexFrom([
    'use\tsource/app.cove\t1\t8\t3\tnamespace\t@source/lib.cove\t1\t1\t\t\t',
    'binding\tsource/app.cove\tlib\t@source/lib.cove',
    'binding\tsource/app.cove\taliased\t@source/lib.cove',
    'passes\tsource/lib.cove\t@source/whole.cove',
    'passes\tsource/whole.cove\t@source/deeper.cove',
    'export\tsource/deeper.cove\tdeep_c\tfunction\t@source/deep.h\t1\t5\t0',
    'export\tsource/deeper.cove\tdeeper_fn\tfunction\t@source/deeper.cove\t3\t5\t0',
    'export\tsource/lib.cove\tLIB_LIMIT\tmacro\t@source/lib.h\t4\t9\t0',
    'export\tsource/lib.cove\t__listed\tfunction\t@source/lib.h\t3\t5\t0',
    'export\tsource/lib.cove\thelper\tfunction\t@source/lib.cove\t10\t12\t1',
    'export\tsource/lib.cove\tkept\tfunction\t@source/part.cove\t1\t5\t0',
    'export\tsource/lib.cove\town\tfunction\t@source/lib.cove\t6\t5\t0',
    'export\tsource/lib.cove\t_helper\tfunction\t@source/lib.cove\t14\t5\t0',
    'export\tsource/lib.cove\twhole_helper\tnone\t\t0\t0\t0',
    'export\tsource/part.cove\tdropped\tfunction\t@source/part.cove\t5\t5\t0',
    'export\tsource/whole.cove\twhole_fn\tfunction\t@source/whole.cove\t3\t5\t0',
    'export\tsource/whole.cove\twhole_helper\tfunction\t@source/whole.cove\t7\t12\t1',
    // C declarations, which cove marks so
    'place\tsource/deep.h\t1\t5\tc', 'place\tsource/lib.h\t4\t9\tc', 'place\tsource/lib.h\t3\t5\tc',
].join('\n')));
const app = `${proj}/source/app.cove`;
const inApp = { index: libs, entry: libs.get(app), mapping: lineMapping(libs.get(app).lines, libs.get(app).lines) };
const reached = ['LIB_LIMIT', '__listed', 'deep_c', 'deeper_fn', 'kept', 'own', 'whole_fn'];
assert.deepStrictEqual([...moduleNames(inApp, app, 'lib').keys()].sort(), reached);
assert.deepStrictEqual([...moduleNames(inApp, app, 'aliased').keys()].sort(), reached); // a binding line, no record
// m's own names first, then each module it passes on whole by its distance through `passes` lines, then a name
// re-exported by a list, whose module is not among them, then the C names.
const ranks = new Map([...moduleNames(inApp, app, 'lib').values()].map(e => [e.name, e.rank]));
assert.deepStrictEqual(Object.fromEntries(ranks), { own: 0, whole_fn: 1, deeper_fn: 2, kept: 3, LIB_LIMIT: 4,
    __listed: 4, deep_c: 4 });
libs.sections.get(app).tests = new Set(['']);
assert.deepStrictEqual([...moduleNames(inApp, app, 'lib').keys()].sort(), [...reached, 'helper'].sort());
assert.strictEqual(moduleNames(inApp, app, 'other').size, 0);
// A C name a module exposes stays in its importers' scope when its export line names a Cove declaration instead.
const shadowed = parseIndex(proj, indexFrom(['use\tsource/app.cove\t1\t8\t3\tnamespace\t@source/lib.cove\t1\t1\t\t\t',
    'binding\tsource/app.cove\tlib\t@source/lib.cove', 'export\tsource/lib.cove\tcount\tfunction\t@source/lib.cove\t3\t5\t0',
    'cname\tsource/lib.cove\tcount\tfunction\t@source/lib.h\t1\t5', 'place\tsource/lib.h\t1\t5\tc'].join('\n')));
const inShadowed = { index: shadowed, entry: shadowed.get(app), mapping: lineMapping(['import lib;'], ['import lib;']) };
assert.strictEqual(scopeNames(inShadowed, app, { line: 1, character: 0 }).get('count')?.file, `${proj}/source/lib.h`);
// Against a real index of the text as typed, the receiver as the check gives it: a call's struct result, `?.`, an
// array's element, `->` on a pointer and on a cast, promotion one depth at a time (Outer's depth-1 `deep` is a long,
// not Base's depth-2 int), a `_` field of another file hidden, an impl on `int` offered for an `int` only, not for an
// array, and two structs spelled alike, each with its own members.
const chain = `${process.cwd()}/chain`;
fs.mkdirSync(`${chain}/source`, { recursive: true });
fs.writeFileSync(`${chain}/cove.project`, '[project]\nname = "chain"\n');
fs.writeFileSync(`${chain}/source/kit.cove`, ['struct View {\n    int len;\n}\n', 'struct Text {\n    int n;\n}\n',
    'impl Text {\n    View view() const {\n        return (View){ self.n };\n    }\n}\n',
    'struct Item {\n    int weight;\n    int _hidden;\n}\n', 'struct Base {\n    int deep;\n}\n',
    'struct Mid {\n    compose Base b;\n}\n', 'struct D {\n    long deep;\n}\n',
    'struct Outer {\n    compose Mid c;\n    compose D d;\n}\n',
    'impl int {\n    int doubled() const {\n        return 2 * *self;\n    }\n}\n'].join('\n'));
fs.writeFileSync(`${chain}/source/other.cove`, 'struct Text {\n    int other;\n}\n');
const chainMain = 'import kit { Text, Item, Outer };\nimport other;\n\nint main() {\n    Text t = {};\n' +
    '    Item arr[4] = {};\n    Outer o = {};\n    Text *pt = &t;\n    other::Text u = {};\n\n    return 0;\n}\n';
const mainFile = `${chain}/source/main.cove`;
const at = text => {
    const lines = chainMain.split('\n');
    fs.writeFileSync(mainFile, [...lines.slice(0, 9), text, ...lines.slice(9)].join('\n'));
    const real = parseIndex(chain, childProcess.spawnSync(process.env.COVE, ['check', '--index'],
        { maxBuffer: indexBytes, cwd: chain }).stdout.toString());
    const entry = real.get(mainFile);
    return membersAt({ index: real, entry, mapping: lineMapping(entry.lines, entry.lines) }, mainFile,
        { line: 9, character: text.length }, text);
};
const names = text => at(text) && [...at(text).keys()].sort();
assert.deepStrictEqual(names('    t.view().'), ['len']);
assert.deepStrictEqual(names('    pt?.view().'), ['len']);
assert.deepStrictEqual(names('    arr[t.n].'), ['weight']);
assert.deepStrictEqual(names('    pt->'), ['n', 'view']);
assert.deepStrictEqual(names('    ((Text *)&u)->'), ['n', 'view']);
assert.deepStrictEqual(names('    u.'), ['other']);
assert.deepStrictEqual(names('    o.'), ['b', 'c', 'd', 'deep']);
assert.strictEqual(at('    o.').get('deep').type, 'long');
assert.deepStrictEqual(['c', 'd', 'b', 'deep'].map(n => at('    o.').get(n).rank), [0, 0, 1, 1]); // own, then promoted
assert.deepStrictEqual(names('    t.n.'), ['doubled']);
assert.strictEqual(at('    arr.'), null);
fs.writeFileSync(mainFile, chainMain);
// After `.` at an argument's start, the parameters a named argument may name there, in their order, against a real
// index of the line as typed, `|` the cursor: those after the arguments before it, up to the first without a default
// and before the next name's, also after a name that is an error; none through a pointer, which takes no names (spec
// 7.16).
const frames = `${process.cwd()}/frames`;
fs.mkdirSync(`${frames}/source`, { recursive: true });
fs.writeFileSync(`${frames}/cove.project`, '[project]\nname = "frames"\n');
const framesMain = 'int frame(int left, int width = 8, int fill = 32, bool tabs = false) {\n' +
    '    return left + width + fill + tabs;\n}\n\nint main() {\n    int (*fp)(int, int, int, bool) = frame;\n\n' +
    '    return 0;\n}\n';
const framesFile = `${frames}/source/main.cove`;
const argumentsAt = text => {
    const lines = framesMain.split('\n');
    fs.writeFileSync(framesFile, [...lines.slice(0, 6), text.replace('|', ''), ...lines.slice(7)].join('\n'));
    const real = parseIndex(frames, childProcess.spawnSync(process.env.COVE, ['check', '--index'],
        { maxBuffer: indexBytes, cwd: frames }).stdout.toString());
    const entry = real.get(framesFile);
    return membersAt({ index: real, entry, mapping: lineMapping(entry.lines, entry.lines) }, framesFile,
        { line: 6, character: text.indexOf('|') }, text.slice(0, text.indexOf('|')));
};
const parameterNames = text => argumentsAt(text) && [...argumentsAt(text).keys()];
assert.deepStrictEqual(parameterNames('    frame(1, .|);'), ['width', 'fill', 'tabs']);
assert.deepStrictEqual(parameterNames('    frame(1, .wi|);'), ['width', 'fill', 'tabs']);
assert.deepStrictEqual(parameterNames('    frame(1, .width = 2, .|);'), ['fill', 'tabs']);
assert.deepStrictEqual(parameterNames('    frame(1, .|, .tabs = true);'), ['width', 'fill']);
assert.deepStrictEqual(parameterNames('    frame(.|);'), ['left']);
assert.deepStrictEqual(parameterNames('    frame(1, .wdth = 2, .|);'), ['width', 'fill', 'tabs']);
assert.strictEqual(argumentsAt('    fp(.|);'), null);
assert.deepStrictEqual(['type', 'rank'].map(k => argumentsAt('    frame(1, .|);').get('tabs')[k]), ['bool', 2]);
// The names in scope, against a real index, at a line typed where a saved line was: the locals of the blocks that
// hold the cursor, declared before it, the innermost first (the loop's `long total`), a parameter of the function but
// not of a local function pointer, `self` and `Self` only in a method; the file's own names, its static included, the
// names its imports bind but not `_kit_private` or the ambiguous `dup`, the C names of its header and of kit's, its
// module names and the keywords.
const scope = `${process.cwd()}/scope`;
fs.mkdirSync(`${scope}/source`, { recursive: true });
fs.writeFileSync(`${scope}/cove.project`, '[project]\nname = "scope"\n');
fs.writeFileSync(`${scope}/source/kit.h`, 'int kit_c(int x);\n');
fs.writeFileSync(`${scope}/source/kit.cove`, 'import c "kit.h";\nexport c "kit.h";\n\nstruct Item {\n    int weight;\n}\n\n' +
    'int other_fn(void) {\n    return 2;\n}\n\nint _kit_private(void) {\n    return 3;\n}\n');
fs.writeFileSync(`${scope}/source/wa.cove`, 'int dup(void) {\n    return 1;\n}\n\nint wa_only(void) {\n    return 2;\n}\n');
fs.writeFileSync(`${scope}/source/wb.cove`, 'int dup(void) {\n    return 3;\n}\n');
fs.writeFileSync(`${scope}/source/main.h`, '#define MAIN_LIMIT 4\n');
fs.writeFileSync(`${scope}/source/main.cove`, [
    'import kit { Item, other_fn as renamed, _kit_private };\nimport wa { * };\nimport wb { * };\nimport c "main.h";\n',
    'static int counter;\n', 'struct Box {\n    int v;\n}\n',
    'impl Box {\n    int get() const {\n        int got = self.v;\n\n        return got;\n    }\n}\n',
    'int sum(int n) {\n    int total = 0;\n    void (*handler)(int unused) = nullptr;\n\n' +
    '    for (int i = 0; i < n; i++) {\n        long total = i;\n\n        total += 1;\n    }\n\n' +
    '    {\n        int sibling = 0;\n    }\n\n    int later = 1;\n\n    return total + later;\n}\n',
    'int main() {\n    return sum(1) + renamed() + wa_only() + MAIN_LIMIT + kit_c(counter) - 10;\n}\n',
    'impl Box {\n    static Box make() {\n        Box made = {};\n\n        return made;\n    }\n}\n',
    'int pick<T>(T a) {\n    typedef int Count;\n    enum Mode { ON }\n    struct Local {\n        int field;\n    }\n' +
    '    int proto(int pp);\n    T copy = a;\n    Count c = ON;\n\n' +
    '    return c;\n}\n', 'struct Pair<K, V> {\n    K k;\n    V v;\n}\n',
    'void touch(int n) {\n    int unused = n;\n\n    return;\n}\n',
    'int apply(int (*cb)(int inner), int v) {\n    return cb(v);\n}\n'].join('\n'));
const inScope = parseIndex(scope, childProcess.execFileSync(process.env.COVE, ['check', '--index'],
    { maxBuffer: indexBytes, cwd: scope })
    .toString());
const scopeFile = `${scope}/source/main.cove`;
const typedAt = (after, text) => {
    const entry = inScope.get(scopeFile);
    const current = [...entry.lines.slice(0, after), text, ...entry.lines.slice(after)];
    const found = { index: inScope, entry, mapping: lineMapping(entry.lines, current) };
    return scopeNames(found, scopeFile, { line: after, character: text.length });
};
const named = m => [...m.keys()].filter(k => m.get(k).kind !== 'keyword').sort();
const fileNames = ['Box', 'Item', 'MAIN_LIMIT', 'Pair', 'apply', 'counter', 'kit', 'kit_c', 'main', 'pick', 'renamed',
    'sum', 'touch', 'wa', 'wa_only', 'wb'];
assert.deepStrictEqual(named(typedAt(25, '        t')), [...fileNames, 'handler', 'i', 'n', 'total'].sort());
assert.strictEqual(typedAt(25, '        t').get('total').type, 'long');
assert.deepStrictEqual(named(typedAt(32, '    t')), [...fileNames, 'handler', 'n', 'total'].sort());
assert.strictEqual(typedAt(32, '    t').get('total').type, 'int');
assert.deepStrictEqual(named(typedAt(14, '        g')), [...fileNames, 'Self', 'got', 'self'].sort());
assert.deepStrictEqual(named(typedAt(7, '')), fileNames);
assert.ok(typedAt(25, '        t').has('return') && !typedAt(7, '').has('self'));
// A static function of an impl has `Self` but no `self`; a generic function's type parameter and a body's typedef,
// enum, enumerator, struct and prototype are locals too, but not the struct's field or the prototype's parameter.
const lineOf = text => inScope.get(scopeFile).lines.indexOf(text);
assert.deepStrictEqual(named(typedAt(lineOf('        return made;'), '        m')), [...fileNames, 'Self', 'made'].sort());
assert.deepStrictEqual(named(typedAt(lineOf('    return c;'), '    c')),
    [...fileNames, 'Count', 'Local', 'Mode', 'ON', 'T', 'a', 'c', 'copy', 'proto'].sort());
// A generic struct's type parameters inside it, which its generic block holds; a function's parameters but not those
// of a function pointer among them, which have prototype scope; `export`, a keyword, at both places.
assert.deepStrictEqual(named(typedAt(lineOf('    V v;'), '    ')), [...fileNames, 'K', 'V'].sort());
assert.deepStrictEqual(named(typedAt(lineOf('    return cb(v);'), '    ')), [...fileNames, 'cb', 'v'].sort());
assert.ok(typedAt(7, '').has('export') && typedAt(25, '        t').has('export'));
// With only the function's first line edited, its own block and its body no longer map, but the loop's blocks still
// do: Ctrl+Space on the unchanged blank line in the loop's body offers the loop's locals.
const edited = (() => {
    const entry = inScope.get(scopeFile);
    const current = [...entry.lines];
    const blank = lineOf('        long total = i;') + 1;
    current[lineOf('int sum(int n) {')] = 'int sum(int n, int m) {';
    assert.strictEqual(current[blank], '');
    return scopeNames({ index: inScope, entry, mapping: lineMapping(entry.lines, current) }, scopeFile,
        { line: blank, character: 0 });
})();
assert.deepStrictEqual(named(edited), [...fileNames, 'i', 'total'].sort());
assert.strictEqual(edited.get('total').type, 'long');
// The provider picks its source by the text before the cursor: after a lone `:` (a label, `case`, `default`), `->`,
// `::` after anything but a name, or in a number, nothing; after `.` the members, of which a `long` has none;
// after `m::` the module's names; elsewhere the names in scope.
require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] }).update(checkTarget(scopeFile),
    childProcess.execFileSync(process.env.COVE, ['check', '--index'],
        { maxBuffer: indexBytes, cwd: scope }).toString());
require(`${process.env.EXT}/completion.js`).registerCompletion({ subscriptions: [] });
const offered = text => {
    const lines = inScope.get(scopeFile).lines;
    const current = [...lines.slice(0, 25), text, ...lines.slice(25)];
    const document = { uri: { fsPath: scopeFile }, getText: () => current.join('\n'), lineAt: n => ({ text: current[n] }) };
    return completer.provideCompletionItems(document, { line: 25, character: text.length })?.map(i => i.label);
};
for (const text of ['        default:', '        case 1:', '        out:', '        total->', '        x = 12',
    '        total.']) {
    assert.strictEqual(offered(text), undefined, text);
}
assert.ok(offered('        kit::').includes('Item') && !offered('        kit::').includes('total'));
assert.ok(offered('        t').includes('total') && offered('        case 1: t').includes('total'));
// Sorted as VS Code sorts on sortText: the closest context first, the loop's body, the `for`, the function, then the
// file, its imports, the C names, its modules and the keywords, each with its functions first, alphabetical.
const ordered = text => {
    const lines = inScope.get(scopeFile).lines;
    const current = [...lines.slice(0, 25), text, ...lines.slice(25)];
    const document = { uri: { fsPath: scopeFile }, getText: () => current.join('\n'), lineAt: n => ({ text: current[n] }) };
    const items = completer.provideCompletionItems(document, { line: 25, character: text.length });
    return items.sort((a, b) => a.sortText.toLowerCase().localeCompare(b.sortText.toLowerCase())).map(i => i.label);
};
const expected = ['total', 'i', 'handler', 'n', 'main', 'pick', 'sum', 'Box', 'counter', 'renamed', 'wa_only', 'Item',
    'kit_c', 'MAIN_LIMIT', 'kit', 'wa', 'wb', 'return'];
assert.deepStrictEqual(ordered('        t').filter(label => expected.includes(label)), expected);
assert.deepStrictEqual(ordered('        kit::'), ['other_fn', 'Item', 'kit_c']);
// What choosing an item inserts: a module name with `::`, completion opened again; a function or method with its
// brackets, the cursor inside when it takes arguments (a method's `self` not counted) and after them when not; a type,
// a typedef or a type keyword with a space, a generic one with `<>` and a stop per type parameter, named after it, then
// one past `> `; a generic function with both, its type parameters' stops first, then one in its brackets; `return`
// with a space unless its function returns `void`; another keyword that always takes more with a space; anything else
// bare.
const itemsAt = (before, text, after = '') => {
    const lines = inScope.get(scopeFile).lines;
    const at = lineOf(before);
    const current = [...lines.slice(0, at), text + after, ...lines.slice(at)];
    const document = { uri: { fsPath: scopeFile }, getText: () => current.join('\n'), lineAt: n => ({ text: current[n] }) };
    const items = completer.provideCompletionItems(document, { line: at, character: text.length });
    return new Map(items.map(i => [i.label, i]));
};
const inserted = i => (i.insertText?.value ?? i.insertText);
const inLoop = itemsAt('        total += 1;', '        ');
assert.deepStrictEqual(['kit', 'sum', 'main', 'kit_c', 'pick', 'struct', 'if', 'return', 'int', 'total', 'Box', 'Item',
    'Pair', 'break'].map(label => inserted(inLoop.get(label))), ['kit::', 'sum($0)', 'main()', 'kit_c($0)', 'pick<${1:T}>($2)',
    'struct ', 'if ', 'return ', 'int ', undefined, 'Box ', 'Item ', 'Pair<${1:K}, ${2:V}> $0', undefined]);
assert.strictEqual(inserted(itemsAt('    return;', '    ').get('return')), undefined); // in `void touch`
// A function with several results and none or one parameter, and methods whose `self` or parameter has a type with
// commas: the brackets hold the cursor only for a parameter beside `self`. An import's `as` name inserts as its
// function's own does, no bracket in a default or a comment counts, and an exported function is not generic.
const counts = `${process.cwd()}/counts`;
const countsFile = `${counts}/main.cove`;
fs.mkdirSync(counts);
fs.writeFileSync(`${counts}/m.cove`, 'int plain(int a) {\n    return a;\n}\n\nint pick<T>(\n    T a) {\n    (void)a;\n' +
    '    return 0;\n}\n\nint none(void) {    // (one)\n    return 0;\n}\n\nint inner(/* none */) {\n    return 0;\n}\n\n' +
    'int shift(int a = 1 << 3) {\n    return a;\n}\n\nint split(char open = \'(\') {\n    return open;\n}\n\n' +
    'int less<T>(int n, // smaller: <\n    T b) {\n    (void)b;\n    return n;\n}\n\nint gen<T>(void) {\n' +
    '    return 0;\n}\n');
fs.writeFileSync(countsFile, ['import m { plain as pl, pick as pk, none as no, shift, split, less as le, gen, inner };\n\nstruct Two<K, V> {\n    K k;\n    V v;\n}\n',
    'impl<K, V> Two<K, V> {\n    int size() const {\n        return 2;\n    }\n',
    '    (int, bool) both() const {\n        return 1, true;\n    }\n',
    '    int with(Two<K, V> other) const {\n        return other.size();\n    }\n}\n',
    '(int, bool) pair(void) {\n    return 1, true;\n}\n', '(int, bool) paired(int n) {\n    return n, true;\n}\n',
    '[[export("counts_sent")]] int sent(int n) {\n    return n;\n}\n',
    'int main() {\n    Two<int, int> t = {};\n\n    t.\n\n    return 0;\n}\n'].join('\n'));
const countsPrinted = childProcess.spawnSync(process.env.COVE, ['check', '--index', countsFile],
    { maxBuffer: indexBytes, cwd: counts }).stdout.toString();
require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] }).update(checkTarget(countsFile), countsPrinted);
const countsLines = fs.readFileSync(countsFile, 'utf8').split('\n');
const insertedIn = (text, labels) => {
    const line = countsLines.indexOf('    t.');
    const lines = countsLines.map((each, n) => (n === line ? text : each));
    const document = { uri: { fsPath: countsFile }, getText: () => lines.join('\n'), lineAt: n => ({ text: lines[n] }) };
    const items = completer.provideCompletionItems(document, { line, character: text.length });
    return labels.map(label => inserted(items.find(i => i.label === label)));
};
assert.deepStrictEqual(insertedIn('    t.', ['size', 'both', 'with']), ['size()', 'both()', 'with($0)']);
assert.deepStrictEqual(insertedIn('    p', ['pair', 'paired', 'sent', 'pl', 'pk', 'no', 'shift', 'split', 'le', 'gen', 'inner']),
    ['pair()', 'paired($0)', 'sent($0)', 'pl($0)', 'pk<${1:T}>($2)', 'no()', 'shift($0)', 'split($0)',
        'le<${1:T}>($2)', 'gen<${1:T}>()', 'inner()']);
// The trailing space only where nothing follows on the line: not before the `>` of type arguments being typed, the
// `)` of a cast or a space already there, and the rest of the name being completed does not count.
for (const after of ['>', ')', ' x', ', V>']) {
    const at = itemsAt('        total += 1;', '        Pair<in', after);
    assert.deepStrictEqual(['int', 'Box', 'Pair', 'struct'].map(label => inserted(at.get(label))),
        ['int', 'Box', 'Pair<${1:K}, ${2:V}>$0', 'struct'], after);
}
assert.strictEqual(inserted(itemsAt('        total += 1;', '        in', 'tx').get('int')), 'int ');
assert.deepStrictEqual(['T', 'Count'].map(label => inserted(itemsAt('    return c;', '    ').get(label))), ['T ', 'Count ']);
assert.strictEqual(inLoop.get('kit').command.command, 'editor.action.triggerSuggest');
// A function that takes arguments opens the parameter hints, as VS Code does not see an inserted `(` as typed; one that
// takes none does not, nor a generic one, whose type parameters' stops come first.
assert.deepStrictEqual(['sum', 'main', 'pick'].map(label => inLoop.get(label).command?.command),
    ['editor.action.triggerParameterHints', undefined, undefined]);
assert.ok(!inLoop.get('sum').commitCharacters);
// After `.`, from a check of the text with the member being typed, as completion waits for: a method with its
// brackets, a field bare.
const madeLines = [...inScope.get(scopeFile).lines];
madeLines.splice(lineOf('        return made;'), 0, '        made.');
const madeText = madeLines.join('\n');
const madeRun = childProcess.spawnSync(process.env.COVE, ['check', '--index', '--unsaved'], { cwd: scope,
    maxBuffer: indexBytes, input: `${Buffer.byteLength(madeText)} source/main.cove\n${madeText}` });
const scopeStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
scopeStore.update(checkTarget(scopeFile), madeRun.stdout.toString(), new Map([[scopeFile, madeText]]));
const madeDocument = { uri: { fsPath: scopeFile }, getText: () => madeText, lineAt: n => ({ text: madeLines[n] }) };
const madeItems = new Map(completer.provideCompletionItems(madeDocument, { line: lineOf('        return made;'),
    character: '        made.'.length }).map(i => [i.label, i]));
assert.deepStrictEqual(['get', 'v'].map(label => inserted(madeItems.get(label))), ['get()', undefined]);
scopeStore.update(checkTarget(scopeFile), childProcess.execFileSync(process.env.COVE, ['check', '--index'],
    { maxBuffer: indexBytes, cwd: scope }).toString());
// Completion by the index at the cursor (hand-written): after `struct ` or `union `, the file's tags of that keyword;
// after `T::`, where `T` binds no module, the static functions at the place of the record at `T`, which the index gives
// only for impls the file can call; nothing in a line the build skips.
const hand = `${process.cwd()}/hand`;
fs.mkdirSync(hand, { recursive: true });
fs.writeFileSync(`${hand}/box.cove`, 'struct Box {\n    int v;\n}\n\nunion Word {\n    int w;\n}\n');
const handFile = `${hand}/hand.cove`;
const handLines = ['void g() {', '    Box::', '    struct ', '    union ', '#if 0', '    x', '#endif', '}', ''];
fs.writeFileSync(handFile, handLines.join('\n'));
require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] }).update(checkTarget(handFile), indexFrom([
    'top\thand.cove\t1\t6\t1\tfunction\t@hand.cove\t1\t6\tvoid (void)\t\t',
    'use\thand.cove\t2\t5\t3\tstruct\t@box.cove\t1\t8\t\t\t',
    'tag\thand.cove\tstruct\tBox\t@box.cove\t1\t8', 'tag\thand.cove\tstruct\ttm\t@/usr/include/time.h\t7\t8',
    'tag\thand.cove\tunion\tWord\t@box.cove\t5\t7',
    'static\thand.cove\t2\t5\tmake\t@box.cove\t9\t16\tstruct Box (void)\t1',
    'scope\thand.cove\t@hand.cove', 'scope\thand.cove\t@box.cove', 'skip\thand.cove\t6\t6'].join('\n')));
const handDocument = { uri: { fsPath: handFile }, getText: () => handLines.join('\n'), lineAt: n => ({ text: handLines[n] }) };
const handLabels = (line, character) => completer.provideCompletionItems(handDocument, { line, character })
    ?.map(i => i.label);
assert.deepStrictEqual([handLabels(1, 9), handLabels(2, 11), handLabels(3, 10), handLabels(5, 5)],
    [['make'], ['Box', 'tm'], ['Word'], undefined]);
// After `T::`, the static functions under the place where `T` is written, which differ between uses whose records
// target one declaration: `Box<long>::` the generic's `make`, `Box<char>::` its own `make` and the generic's `with`, also
// after a declaration whose type is written with arguments too.
const ppFile = `${hand}/pp.cove`;
const ppLines = ['void h() {', '    Box<long>::', '    Box<char>::', '    Box<char> b = Box<char>::', '}', ''];
fs.writeFileSync(ppFile, ppLines.join('\n'));
require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] }).update(checkTarget(ppFile), indexFrom([
    'top\tpp.cove\t1\t6\t1\tfunction\t@pp.cove\t1\t6\tvoid (void)\t\t',
    'use\tpp.cove\t2\t5\t3\tstruct\t@box.cove\t1\t8\t\t\t',
    'use\tpp.cove\t3\t5\t3\tstruct\t@box.cove\t1\t8\t\t\t',
    'use\tpp.cove\t4\t5\t3\tstruct\t@box.cove\t1\t8\t\t\t',
    'use\tpp.cove\t4\t19\t3\tstruct\t@box.cove\t1\t8\t\t\t',
    'static\tpp.cove\t2\t5\tmake\t@box.cove\t9\t16\tstruct Box<T> (T)\t1',
    'static\tpp.cove\t3\t5\tmake\t@box.cove\t20\t16\tstruct Box<char> (char)\t1',
    'static\tpp.cove\t3\t5\twith\t@box.cove\t12\t16\tstruct Box<T> (T)\t1',
    'static\tpp.cove\t4\t19\tmake\t@box.cove\t20\t16\tstruct Box<char> (char)\t1',
    'static\tpp.cove\t4\t19\twith\t@box.cove\t12\t16\tstruct Box<T> (T)\t1',
    'scope\tpp.cove\t@pp.cove', 'scope\tpp.cove\t@box.cove'].join('\n')));
const ppDocument = { uri: { fsPath: ppFile }, getText: () => ppLines.join('\n'), lineAt: n => ({ text: ppLines[n] }) };
const ppLabels = line => completer.provideCompletionItems(ppDocument, { line, character: ppLines[line].length })
    ?.map(i => i.label).sort();
assert.deepStrictEqual([ppLabels(1), ppLabels(2), ppLabels(3)], [['make'], ['make', 'with'], ['make', 'with']]);
// Of the functions of one name a type's impls give it, completion offers what the call of the name reaches in the
// file, by the index's lines at the first rank that has the name: an inherent function in scope before a trait's (spec
// 3.4), nothing where that one's impl does not apply, as the call then reports its bounds (spec 8.7), a struct's own
// method over a composed struct's, and one item saying the call is ambiguous, naming the impls, where two traits in
// the file's scope give the name; the same after `T::`, from a real index of the project.
const same = `${process.cwd()}/samename`;
fs.mkdirSync(`${same}/source`, { recursive: true });
fs.writeFileSync(`${same}/cove.project`, '[project]\nname = "samename"\n');
fs.writeFileSync(`${same}/source/shapes.cove`, `import std::ops;

trait Area {
    int measure() const;
    int label() const;
    static int make();
}

struct Point {
    int x;
}

struct Box<T> {
    T value;
}

struct P {
    int q;
}

impl Area for Point {
    int measure() const {
        return 1;
    }

    int label() const {
        return 2;
    }

    static int make() {
        return 3;
    }
}

impl<T> Area for Box<T> {
    int measure() const {
        return 4;
    }

    int label() const {
        return 5;
    }

    static int make() {
        return 6;
    }
}

impl<T: ops::Ord> Box<T> {
    int measure() const {
        return 7;
    }

    static int make() {
        return 8;
    }
}
`);
fs.writeFileSync(`${same}/source/size.cove`, `import shapes { Point };

trait Size {
    int measure() const;
    static int make();
}

impl Size for Point {
    int measure() const {
        return 9;
    }

    static int make() {
        return 10;
    }
}

impl Point {
    int label() const {
        return 11;
    }
}
`);
fs.writeFileSync(`${same}/source/one.cove`, `import shapes { Point };

int one(Point p) {
    return p.x + Point::make();
}
`);
fs.writeFileSync(`${same}/source/outer.cove`, `import std::ops;

struct Inner {
    int n;
}

impl Inner {
    int size() const {
        return 1;
    }
}

struct Outer<T> {
    compose Inner in;
    T extra;
}

impl<T: ops::Ord> Outer<T> {
    int size() const {
        return 2;
    }
}
`);
fs.writeFileSync(`${same}/source/main.cove`, `import shapes { Point, Box, P, Area };
import size;
import one;
import outer { Outer };

int main() {
    Point p = {};
    Box<int> i = {};
    Box<P> b = {};
    Outer<P> o = {};

    return p.x + i.value + b.value.q + o.n + Point::Area::make() + Box<int>::make() + Box<P>::Area::make() +
           one::one(p);
}
`);
const sameText = childProcess.spawnSync(process.env.COVE, ['check', '--index'], { maxBuffer: indexBytes, cwd: same })
    .stdout.toString();
const sameIndex = parseIndex(same, sameText);
const sameMain = `${same}/source/main.cove`;
const sameOne = `${same}/source/one.cove`;
// sameDotted FILE LINE CHARACTER: the members after the `.` ending at CHARACTER of line LINE (from 0) of FILE, by name;
// sameShown: each as `name file:line`, or `name detail` for an ambiguous one.
const sameDotted = (file, line, character) => {
    const entry = sameIndex.get(file);
    const before = entry.lines[line].slice(0, character);
    return membersAt({ index: sameIndex, entry, mapping: lineMapping(entry.lines, entry.lines) }, file,
        { line, character }, before);
};
const sameShown = members => [...members.values()]
    .map(m => `${m.name} ${m.file ? `${path.basename(m.file)}:${m.line + 1}` : m.type}`).sort();
assert.deepStrictEqual(sameShown(sameDotted(sameMain, 11, 13)), ['label size.cove:19',
    'measure ambiguous: Point::Area, Point::Size', 'x shapes.cove:10']);
assert.deepStrictEqual(sameShown(sameDotted(sameMain, 11, 19)), ['label shapes.cove:40', 'measure shapes.cove:50',
    'value shapes.cove:14']);
assert.deepStrictEqual(sameShown(sameDotted(sameMain, 11, 29)), ['label shapes.cove:40', 'value shapes.cove:14']);
assert.deepStrictEqual(sameShown(sameDotted(sameMain, 11, 41)), ['extra outer.cove:15', 'in outer.cove:14',
    'n outer.cove:4']);
assert.deepStrictEqual(sameShown(sameDotted(sameOne, 3, 13)), ['label shapes.cove:26', 'measure shapes.cove:22',
    'x shapes.cove:10']);
// Several lines at a name's first rank are one item, saying the call is ambiguous and naming the candidates in the
// index's order: by their structs' paths for two instances of one generic struct composed at one depth, whose members
// share their places, for two C structs' fields and for a struct composed through two paths (spec 5.2); by their
// declarations' containers for two bounds' functions, a static one included (spec 8.7). Box<int>'s Area `measure`,
// hidden by its inherent one at depth 2, does not hide Box<double>'s at depth 1.
const twin = `${process.cwd()}/twin`;
fs.mkdirSync(`${twin}/source`, { recursive: true });
fs.writeFileSync(`${twin}/cove.project`, '[project]\nname = "twin"\n');
fs.writeFileSync(`${twin}/source/pair.h`, `struct box { int w; };
struct crate { int w; };
`);
fs.writeFileSync(`${twin}/source/main.cove`, `import c "pair.h";

trait Area {
    int measure() const;
}

struct Box<T> {
    T value;
    int count;
}

impl<T> Area for Box<T> {
    int measure() const {
        return 4;
    }
}

impl Box<int> {
    int measure() const {
        return 7;
    }
}

struct Mid {
    compose Box<int> bi;
}

struct Far {
    compose Box<double> bd;
    compose Mid mid;
}

struct Near {
    compose Box<double> bd;
    compose Box<int> bi;
}

struct Held {
    compose struct box b;
    compose struct crate c;
}

struct C {
    int n;
}

struct A {
    compose C c;
}

struct B {
    compose C c;
}

struct D {
    compose A a;
    compose B b;
}

int main() {
    Far f = {};
    Near n = {};
    Held h = {};
    D d = {};

    return f.measure() + n.bd.value + h.b.w + d.a.c.n;
}

trait Get {
    int m() const;
}

trait Put {
    int m() const;
}

trait Make {
    static int m();
}

int both<T: Get + Put>(T t) {
    return t.m();
}

int made<T: Get + Make>(T t) {
    return t.m();
}
`);
const twinIndex = parseIndex(twin, childProcess.spawnSync(process.env.COVE, ['check', '--index'],
    { maxBuffer: indexBytes, cwd: twin }).stdout.toString());
const twinMain = `${twin}/source/main.cove`;
const twinDotted = (line, character) => {
    const entry = twinIndex.get(twinMain);
    return membersAt({ index: twinIndex, entry, mapping: lineMapping(entry.lines, entry.lines) }, twinMain,
        { line, character }, entry.lines[line].slice(0, character));
};
assert.deepStrictEqual(sameShown(twinDotted(65, 13)), ['bd main.cove:29', 'bi main.cove:25', 'count main.cove:9',
    'measure main.cove:13', 'mid main.cove:30', 'value main.cove:8']);
assert.deepStrictEqual(['measure', 'value'].map(name => twinDotted(65, 13).get(name).type),
    ['int (const struct Box<double> *)', 'double']);
assert.deepStrictEqual(sameShown(twinDotted(65, 27)), ['bd main.cove:34', 'bi main.cove:35',
    'count ambiguous: bd.count, bi.count', 'measure ambiguous: bd.measure, bi.measure',
    'value ambiguous: bd.value, bi.value']);
assert.deepStrictEqual(sameShown(twinDotted(65, 40)), ['b main.cove:39', 'c main.cove:40', 'w ambiguous: b.w, c.w']);
assert.deepStrictEqual(sameShown(twinDotted(65, 48)), ['a main.cove:56', 'b main.cove:57', 'c ambiguous: a.c, b.c',
    'n ambiguous: a.c.n, b.c.n']);
assert.deepStrictEqual(sameShown(twinDotted(81, 13)), ['m ambiguous: Get, Put']);
assert.deepStrictEqual(sameShown(twinDotted(85, 13)), ['m ambiguous: Make, Get']);
const sameStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
sameStore.update(checkTarget(sameMain), sameText);
// qualified FILE LINE TEXT: the items after the first TEXT, ending in `::`, on line LINE (from 0) of FILE, as
// `label detail`.
const qualified = (file, line, text) => {
    const lines = fs.readFileSync(file, 'utf8').split('\n');
    const document = { uri: { fsPath: file }, getText: () => lines.join('\n'), lineAt: n => ({ text: lines[n] }) };
    const character = lines[line].indexOf(text) + text.length;
    return completer.provideCompletionItems(document, { line, character }).map(i => `${i.label} ${i.detail}`).sort();
};
assert.deepStrictEqual(qualified(sameMain, 11, 'Point::'), ['make ambiguous: Point::Area, Point::Size']);
assert.deepStrictEqual(qualified(sameMain, 11, 'Box<int>::'), ['make static int make()']);
assert.deepStrictEqual(qualified(sameMain, 11, 'Box<P>::'), []);
assert.deepStrictEqual(qualified(sameOne, 3, 'Point::'), ['make static int make()']);
// Import paths (hand-written index): after `import `, the next segment of each module an
// `importable` line names under the typed path, a module bare with its file as detail, a folder with `::` that opens
// completion again, both for a name that is both; not the document's own module, nor one another import statement of
// the document names, while the statement on the cursor's line counts for none; a test file of the source root, marked,
// only in a test file (spec 7.8). A file the index does not hold gets the items of its target's index.
const imp = `${process.cwd()}/imp`;
fs.mkdirSync(`${imp}/source`, { recursive: true });
fs.writeFileSync(`${imp}/cove.project`, '[project]\nname = "imp"\n');
const impFile = `${imp}/source/main.cove`;
const impSaved = ['import geo;', 'import std::io as out;', ''];
fs.writeFileSync(impFile, impSaved.join('\n'));
fs.writeFileSync(`${imp}/source/helper.cove`, impSaved.join('\n'));
// The program build's index holds main.cove, the test build's helper.cove, which only a test file imports.
const impIndex = held => indexFrom([`use|source/${held}|1|8|3|namespace|@source/geo.cove|1|1|||`,
    `importstmt|source/${held}|1|1|1|8|1|11|1|11|1|11|geo|geo`,
    `importstmt|source/${held}|2|1|2|8|2|15|2|22|2|22|std::io|out`,
    'importable|source/geo.cove|geo|0', 'importable|source/geo_test.cove|geo_test|1',
    'importable|source/main.cove|main|0', 'importable|source/net/http.cove|net::http|0',
    'importable|/sys/std/io.cove|std::io|0', 'importable|/sys/std/libc.cove|std::libc|0',
    'importable|/sys/std/libc/math.cove|std::libc::math|0', 'importable|/sys/std/posix/signal.cove|std::posix::signal|0',
].join('\n').replaceAll('|', '\t'));
const impStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
impStore.update(checkTarget(impFile), impIndex('main.cove'));
impStore.update(checkTarget(`${imp}/source/main_test.cove`), impIndex('helper.cove'));
// The items for `typed` added as line 3 of `file` (its saved lines when `typed` is null, the cursor on line `line`
// at `character`), as `label kind` each.
const impItems = (typed, file = impFile, line = 2, character = typed?.length) => {
    const lines = typed === null ? impSaved : [...impSaved.slice(0, 2), typed, ...impSaved.slice(2)];
    const document = { uri: { fsPath: file }, getText: () => lines.join('\n'), lineAt: n => ({ text: lines[n] }) };
    return completer.provideCompletionItems(document, { line, character });
};
const kinds = items => items.map(i => `${i.label} ${i.kind}`);
assert.deepStrictEqual(kinds(impItems('import ')), ['net Folder', 'std Folder']);
assert.deepStrictEqual(kinds(impItems('import std::')), ['libc Module', 'libc Folder', 'posix Folder']);
assert.deepStrictEqual(kinds(impItems('import std :: li')), ['libc Module', 'libc Folder', 'posix Folder']);
// After `export `, the next segment of the file's own import paths (spec 2.2).
assert.deepStrictEqual(kinds(impItems('export ')), ['geo Module', 'std Folder']);
assert.deepStrictEqual(kinds(impItems('export std::')), ['io Module']);
// Inside `export {` (hand-written index): the module names the file binds, inserted with `::`, the names its import
// lists bind by their own names, not `z`, which `as` renames, and the C names of its own headers that it does not pass
// on (its cprivate lines), without the entries the line lists already (spec 2.2).
const exl = `${process.cwd()}/exl`;
fs.mkdirSync(exl, { recursive: true });
const exlFile = `${exl}/hub.cove`;
const exlLines = ['import geo { Point, z as w };', 'import c "own.h";', '', ''];
fs.writeFileSync(exlFile, exlLines.join('\n'));
require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] }).update(checkTarget(exlFile), indexFrom([
    'use|hub.cove|1|8|3|namespace|@geo.cove|1|1|||', 'binding|hub.cove|geo|@geo.cove',
    'importstmt|hub.cove|1|1|1|8|1|11|1|11|1|30|geo|geo',
    'importentry|hub.cove|1|1|1|14|1|19|Point', 'importentry|hub.cove|1|1|1|21|1|27|z',
    'import|hub.cove|Point|struct|@geo.cove|1|8|0', 'import|hub.cove|w|variable|@geo.cove|3|5|0',
    'cprivate|hub.cove|own_fn|function|@own.h|1|5', 'cprivate|hub.cove|OWN_MAX|macro|@own.h|2|9',
    'export|geo.cove|Point|struct|@geo.cove|1|8|0', 'export|geo.cove|area|function|@geo.cove|5|5|0',
    'use|user.cove|1|8|3|namespace|@hub.cove|1|1|||', 'binding|user.cove|hub|@hub.cove',
].join('\n').replaceAll('|', '\t')));
fs.writeFileSync(`${exl}/user.cove`, 'import hub;\n\n');
const exlItems = typed => {
    const lines = [...exlLines.slice(0, 2), typed, ''];
    const document = { uri: { fsPath: exlFile }, getText: () => lines.join('\n'), lineAt: n => ({ text: lines[n] }) };
    return completer.provideCompletionItems(document, { line: 2, character: typed.length })
        .map(i => `${i.label} ${i.insertText}`);
};
assert.deepStrictEqual(exlItems('export { '), ['geo geo::', 'Point Point', 'own_fn own_fn', 'OWN_MAX OWN_MAX']);
assert.deepStrictEqual(exlItems('export { Point, own_fn, '), ['geo geo::', 'OWN_MAX OWN_MAX']);
// After `m::` in the list, what `m::name` reaches, inserted bare.
assert.deepStrictEqual(exlItems('export { geo::'), ['Point Point', 'area area']);
// The cprivate names are the file's own: a file importing hub does not see them (spec 2.2).
const exlScope = (file, lines) => completer.provideCompletionItems({ uri: { fsPath: file },
    getText: () => lines.join('\n'), lineAt: n => ({ text: lines[n] }) }, { line: lines.length - 1, character: 0 })
    .map(i => i.label).sort();
assert.ok(exlScope(exlFile, exlLines).includes('own_fn'));
assert.deepStrictEqual(exlScope(`${exl}/user.cove`, ['import hub;', '', '']), ['hub']);
assert.deepStrictEqual(impItems('import nothing::'), []);
assert.deepStrictEqual(kinds(impItems(null, impFile, 1, 'import std::'.length)),
    ['io Module', 'libc Module', 'libc Folder', 'posix Folder']);
// Not an import path: the names in scope answer, none here, as the hand-written index has no keyword lines.
assert.deepStrictEqual(impItems('import std::io as ').map(i => i.label), []);
const [libcModule, libcFolder] = impItems('import std::').filter(i => i.label === 'libc');
assert.deepStrictEqual([libcModule.insertText, libcModule.command, libcModule.detail],
    [undefined, undefined, '/sys/std/libc.cove']);
assert.deepStrictEqual([libcFolder.insertText, libcFolder.command.command, libcFolder.detail],
    ['libc::', 'editor.action.triggerSuggest', undefined]);
// A file no index holds: the modules its other import statements name come from its text, `geo` and `std::io` here.
assert.deepStrictEqual(kinds(impItems('import ', `${imp}/source/fresh.cove`)), ['main Module', 'net Folder', 'std Folder']);
assert.deepStrictEqual(kinds(impItems('import std::', `${imp}/source/fresh.cove`)),
    ['libc Module', 'libc Folder', 'posix Folder']);
// There too the statement on the cursor's line counts for none.
assert.deepStrictEqual(kinds(impItems(null, `${imp}/source/fresh.cove`, 1, 'import std::'.length)),
    ['io Module', 'libc Module', 'libc Folder', 'posix Folder']);
// A test file is offered the source root's test files, from the test build's index; another file is not, even one
// that index answers for.
assert.deepStrictEqual(kinds(impItems('import ', `${imp}/source/fresh_test.cove`)),
    ['geo_test Module', 'main Module', 'net Folder', 'std Folder']);
assert.deepStrictEqual(kinds(impItems('import ', `${imp}/source/helper.cove`)),
    ['main Module', 'net Folder', 'std Folder']);
// Only a project has test files (spec 7.8): a file checked alone marks no module, so `y_test` is offered to
// `x_test.cove` as any module is, and a file outside a project that its index does not list is no test file by its
// name either. No check prints the second index, since a file's own check lists it; it pins the extension's rule.
const looseTests = `${process.cwd()}/loose-tests`;
fs.mkdirSync(looseTests, { recursive: true });
const looseStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
looseStore.update(checkTarget(`${looseTests}/x_test.cove`),
    indexFrom('importable\tx_test.cove\tx_test\nimportable\ty_test.cove\ty_test'));
assert.deepStrictEqual(kinds(impItems('import ', `${looseTests}/x_test.cove`)), ['y_test Module']);
looseStore.update(checkTarget(`${looseTests}/w_test.cove`), indexFrom('importable\ty_test.cove\ty_test\t1'));
assert.deepStrictEqual(kinds(impItems('import ', `${looseTests}/w_test.cove`)), []);
// A run of lines the build skips is a faded hint that says so, none while a line of it is edited since the check.
const { skippedIn } = require(`${process.env.EXT}/skipped.js`);
assert.deepStrictEqual(skippedIn(handDocument).map(d => [d.range.start.line, d.range.end.line, d.range.end.character,
    d.severity, d.tags, d.message]), [[5, 5, 5, 3, [1], 'Not compiled in this build: the preprocessor skips these lines']]);
const editedHand = handLines.map((text, n) => (n === 5 ? '    y' : text));
assert.deepStrictEqual(skippedIn({ ...handDocument, getText: () => editedHand.join('\n') }), []);
const longFile = `${hand}/long.cove`;
const longLines = ['#if 0', 'a', 'b', 'c', '#endif', ''];
fs.writeFileSync(longFile, longLines.join('\n'));
require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] }).update(checkTarget(longFile),
    indexFrom('top\tlong.cove\t5\t1\t1\tvariable\t@long.cove\t5\t1\t\t\t\nskip\tlong.cove\t2\t4'));
const longDocument = lines => ({ uri: { fsPath: longFile }, getText: () => lines.join('\n') });
assert.deepStrictEqual([skippedIn(longDocument(longLines)).length,
    skippedIn(longDocument(longLines.map((text, n) => (n === 2 ? 'B' : text)))).length,
    skippedIn(longDocument([...longLines.slice(0, 2), '#endif', ...longLines.slice(2)])).length], [1, 0, 0]);
// Hover and completion show a declaration's doc comment, against a real index: a Cove struct's comment above it, a
// field's and an enumerator's at the end of their lines, which the code block and the detail leave out, a C header's
// block comment with its paragraph break, and std's own docs.
const docs = `${process.cwd()}/docs`;
fs.mkdirSync(`${docs}/source`, { recursive: true });
fs.writeFileSync(`${docs}/cove.project`, '[project]\nname = "docs"\n');
fs.writeFileSync(`${docs}/source/kit.h`, '/* Doubles x.\n\n   Never fails. */\nint kit_twice(int x);\n\n/* Halves x. */\n' +
    'int kit_half(int x); // the half\n');
fs.writeFileSync(`${docs}/source/main.cove`, ['import c "kit.h";\nimport std::list as list;\n',
    '/** A point on the plane, in pixels. */\nstruct Point {\n    int x;    // the column, from the left\n    int y;\n}\n',
    'enum Shade {\n    DARK,     // "d": no light\n    LIGHT,\n}\n',
    'int main() {\n    list::List<int> v = {};\n    Point p = { 1, 2 };\n\n    if (v.push(kit_twice(kit_half(p.x))).failed()) {\n' +
    '        return 1;\n    }\n\n    v.free();\n\n    return LIGHT - DARK - 1 + p.y;\n}\n',
    'typedef void Nothing;\n', 'Nothing reset(Point *q) {\n    q.x = 0;\n}\n', 'typedef int Twice(int);\n',
    '[[gnu::const]] int square(int n) { // int in a comment\n    const char *name = "struct";\n    int c = 0;\n\n' +
    '    return n * n + c + (int)sizeof(name);\n}\n', '[[gnu::aligned(alignof(long))]] static int slot = 0;\n',
    'struct Pair {\n    int a;\n}\n', 'impl Pair {\n    int first() const {\n        return self.a;\n    }\n}\n',
    'int bits(unsigned long long v) {\n    return __builtin_popcountll(v);\n}\n'].join('\n'));
const docsFile = `${docs}/source/main.cove`;
const docsText = childProcess.execFileSync(process.env.COVE, ['check', '--index'],
    { maxBuffer: indexBytes, cwd: docs }).toString();
const docsStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
docsStore.update(checkTarget(docsFile), docsText);
const docsLines = fs.readFileSync(docsFile, 'utf8').split('\n');
const docsDocument = current => ({ uri: { fsPath: docsFile }, getText: () => current.join('\n'),
    lineAt: n => ({ text: current[n] }) });
const hovered = (line, name, from = 0) => hoverer.provideHover(docsDocument(docsLines),
    { line, character: docsLines[line].indexOf(name, from) + 1 }).contents.value;
const order = (text, ...parts) => parts.map(part => text.indexOf(part)).every((at, i, all) => at >= 0 &&
    (i === 0 || at > all[i - 1]));
assert.ok(order(hovered(16, 'Point'), '```cove\nstruct Point\n```', 'A point on the plane, in pixels.'));
assert.ok(order(hovered(18, 'x)'), '```cove\nint x;\n```', 'Type: `int`', 'the column, from the left'));
assert.ok(hovered(24, 'y;').endsWith('Type: `int`'));
assert.ok(hovered(24, 'DARK').endsWith('"d": no light'));
assert.ok(order(hovered(18, 'kit_twice'), '```c\n', 'Doubles x.\n\nNever fails.'));
// A C declaration's comment at the end of its line wins over the one above it, by the same rule, and is cut off.
assert.ok(order(hovered(18, 'kit_half'), '```c\nint kit_half(int x);\n```', 'the half'));
// A C header's comment is plain text, not Markdown, as a `<stdio.h>` in it would be taken for HTML; a Cove one stays.
const plainOf = (line, name) => hoverer.provideHover(docsDocument(docsLines),
    { line, character: docsLines[line].indexOf(name) + 1 }).contents.plain;
assert.deepStrictEqual([plainOf(18, 'kit_twice'), plainOf(16, 'Point')], [['Doubles x.\n\nNever fails.'], undefined]);
assert.ok(hovered(18, 'push').includes('Appends'));
// A keyword, an attribute's name or an import line word shows its key and its text from the index, after a name's
// hover where one is there too, as for `self`; nothing in a comment, a literal, a name `c` or a line typed since.
const wordDocs = parseIndex(docs, docsText).wordDocs;
const docsLineOf = text => docsLines.findIndex(line => line.includes(text));
const hoverOf = (line, name, from = 0, current = docsLines) => hoverer.provideHover(docsDocument(current),
    { line, character: current[line].indexOf(name, from) + 1 })?.contents.value;
const square = docsLineOf('int square');
assert.ok(order(hovered(docsLineOf('struct Point {'), 'struct'), '```cove\nstruct\n```', wordDocs.get('struct')));
assert.ok(order(hovered(square, 'const'), '```cove\n[[gnu::const]]\n```', wordDocs.get('[[gnu::const]]')));
assert.ok(order(hovered(square, 'gnu'), '```cove\n[[gnu::const]]\n```', wordDocs.get('[[gnu::const]]')));
assert.deepStrictEqual([hoverOf(square, 'int', 30), hoverOf(square + 1, 'struct')], [undefined, undefined]);
assert.ok(order(hovered(docsLineOf('alignof'), 'alignof'), '```cove\nalignof\n```', wordDocs.get('alignof')));
assert.ok(order(hovered(0, 'c'), '```cove\nc\n```', wordDocs.get('c')));
assert.ok(order(hovered(1, 'as'), '```cove\nas\n```', wordDocs.get('as')));
assert.ok(!hovered(docsLineOf('int c = 0'), 'c =').includes(wordDocs.get('c')));
assert.ok(order(hovered(docsLineOf('self.a'), 'self'), '```cove\n', 'Type: ', wordDocs.get('self')));
assert.ok(!hovered(docsLineOf('self.a'), 'self').includes('```cove\nself\n```'));
const typedLines = [...docsLines.slice(0, square + 2), '    return 0;', ...docsLines.slice(square + 2)];
assert.strictEqual(hoverOf(square + 2, 'return', 0, typedLines), undefined);
// A clang builtin shows its name and its text, which says that only the C compiler knows it.
const bits = docsLineOf('__builtin_popcountll');
assert.ok(order(hovered(bits, '__builtin_popcountll'), '```cove\n__builtin_popcountll\n```',
    wordDocs.get('__builtin_popcountll')));
assert.ok(wordDocs.get('__builtin_popcountll').includes('only the C compiler knows'));
// Completion answers from a check of the text with the line being typed, as it waits for one.
const docItems = text => {
    const current = [...docsLines.slice(0, 17), text, ...docsLines.slice(17)];
    const joined = current.join('\n');
    const run = childProcess.spawnSync(process.env.COVE, ['check', '--index', '--unsaved'], { cwd: docs,
        maxBuffer: indexBytes, input: `${Buffer.byteLength(joined)} source/main.cove\n${joined}` });
    docsStore.update(checkTarget(docsFile), run.stdout.toString(), new Map([[docsFile, joined]]));
    const items = completer.provideCompletionItems(docsDocument(current), { line: 17, character: text.length });
    docsStore.update(checkTarget(docsFile), docsText);
    return new Map(items.map(i => [i.label, i]));
};
const fields = docItems('    p.');
assert.deepStrictEqual([...fields.keys()].sort(), ['x', 'y']);
assert.strictEqual(completer.resolveCompletionItem(fields.get('x')).documentation.value, 'the column, from the left');
assert.strictEqual(completer.resolveCompletionItem(fields.get('y')).documentation, undefined);
assert.ok(completer.resolveCompletionItem(docItems('    list::').get('List')).documentation.value.includes('growable array'));
const bare = docItems('    ki');
assert.strictEqual(completer.resolveCompletionItem(bare.get('kit_twice')).documentation.value, 'Doubles x.\n\nNever fails.');
assert.strictEqual(bare.get('Point').detail, 'struct Point');
assert.strictEqual(bare.get('DARK').detail, 'DARK,');
// The index gives a function's type where it is declared, a typedef of `void` resolved, and a method's type as called,
// substituted for `List<int>`, and a typedef's the type it names, a function type too; `return` is bare in a function
// returning `void`, through the typedef too.
const docsRecords = parseIndex(docs, docsText).get(docsFile).records;
const recordOf = (role, line, name) => docsRecords.find(r => r.role === role && r.line === line &&
    docsLines[line].slice(r.start, r.end) === name);
assert.deepStrictEqual([recordOf('top', 14, 'main').detail, recordOf('top', 14, 'main').container], ['int (void)', '']);
assert.strictEqual(recordOf('top', 29, 'reset').detail, 'void (struct Point *)');
assert.strictEqual(recordOf('top', 33, 'Twice').detail, 'int (int)');
assert.match(recordOf('use', 18, 'push').detail, /^struct Error \(/);
const returnAt = line => {
    const current = [...docsLines.slice(0, line), '    ', ...docsLines.slice(line)];
    return completer.provideCompletionItems(docsDocument(current), { line, character: 4 }).find(i => i.label === 'return');
};
assert.strictEqual(returnAt(31).insertText, undefined); // after `q.x = 0;` in `Nothing reset`
assert.strictEqual(returnAt(17).insertText, 'return ');
// A keyword's item, and `self`'s and `Self`'s, show the word's text.
const selfAt = docsLineOf('self.a');
const methodItems = completer.provideCompletionItems(docsDocument([...docsLines.slice(0, selfAt), '        ',
    ...docsLines.slice(selfAt)]), { line: selfAt, character: 8 });
assert.deepStrictEqual(['return', 'self', 'Self'].map(label => completer.resolveCompletionItem(methodItems
    .find(i => i.label === label)).documentation?.value), ['return', 'self', 'Self'].map(key => wordDocs.get(key)));
// A doc statement's comment (spec 2.8) replaces a C declaration's header comment, in hover as Markdown and in
// completion, by the name the use or the item spells: `fam.h`, which includes itself, declares `one` and `two` at one
// place, and only `one` is documented, so `two` keeps the header's comment; `lens.h`'s macro call declares two structs'
// `len` members and a function `len` at one place, each with its own text, a member by its struct (C23 6.2.3).
const cdocs = `${process.cwd()}/cdocs`;
fs.mkdirSync(`${cdocs}/source`, { recursive: true });
fs.writeFileSync(`${cdocs}/cove.project`, '[project]\nname = "cdocs"\n');
fs.writeFileSync(`${cdocs}/source/dt.h`, '/* Twice its argument. */\nint twice(int x);\n');
fs.writeFileSync(`${cdocs}/source/fam.h`, '#ifndef FAM_ONE\n#define FAM_ONE\n#define FAM_NAME one\n' +
    '#include "fam.h"\n#undef FAM_NAME\n#define FAM_NAME two\n#endif\n/* A family member. */\nint FAM_NAME(int x);\n');
fs.writeFileSync(`${cdocs}/source/lens.h`, '#define LENS struct sized { int len; }; struct other { int len; }; ' +
    'int len(const struct sized *s);\nLENS\n');
const cdocsFile = `${cdocs}/source/main.cove`;
const cdocsLines = ['import c "dt.h";', 'import c "fam.h";', 'import c "lens.h";', '',
    '/** Doubles `x`, **exactly**. See: dt.h. */', '[[doc(twice, one)]];', '',
    '[[doc(struct sized.len)]];  // The size.', '[[doc(struct other.len)]];  // The other size.',
    '[[doc(len)]];  // Measures.', '', 'int main() {', '    struct sized s = { 1 };', '    struct other o = { 2 };',
    '    return twice(one(0)) + two(0) + len(&s) + s.len + o.len;', '}', ''];
fs.writeFileSync(cdocsFile, cdocsLines.join('\n'));
const cdocsText = childProcess.execFileSync(process.env.COVE, ['check', '--index'], { maxBuffer: indexBytes,
    cwd: cdocs }).toString();
const cdocsStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
cdocsStore.update(checkTarget(cdocsFile), cdocsText);
const cdocsDocument = current => ({ uri: { fsPath: cdocsFile }, getText: () => current.join('\n'),
    lineAt: n => ({ text: current[n] }) });
const cdocHover = (text, offset = 1) => hoverer.provideHover(cdocsDocument(cdocsLines),
    { line: 14, character: cdocsLines[14].indexOf(text) + offset }).contents;
const cove = 'Doubles `x`, **exactly**. See: dt.h.';
assert.ok(order(cdocHover('twice').value, '```c\nint twice(int x);\n```', `\n\n${cove}`));
assert.deepStrictEqual([cdocHover('twice').value.includes('Twice its argument'), cdocHover('twice').plain],
    [false, undefined]);
assert.ok(cdocHover('one').value.endsWith(`\n\n${cove}`));
assert.deepStrictEqual(cdocHover('two').plain, ['A family member.']);
assert.deepStrictEqual(['len(', 's.len', 'o.len'].map(text => cdocHover(text, text.indexOf('len') + 1).value
    .split('\n\n').at(-1).trim()), ['Measures.', 'The size.', 'The other size.']);
const cdocItems = text => {
    const current = [...cdocsLines.slice(0, 14), text, ...cdocsLines.slice(14)];
    const joined = current.join('\n');
    const run = childProcess.spawnSync(process.env.COVE, ['check', '--index', '--unsaved'], { cwd: cdocs,
        maxBuffer: indexBytes, input: `${Buffer.byteLength(joined)} source/main.cove\n${joined}` });
    cdocsStore.update(checkTarget(cdocsFile), run.stdout.toString(), new Map([[cdocsFile, joined]]));
    const items = completer.provideCompletionItems(cdocsDocument(current), { line: 14, character: text.length });
    cdocsStore.update(checkTarget(cdocsFile), cdocsText);
    return new Map(items.map(i => [i.label, i]));
};
const cdocNames = cdocItems('    t');
assert.deepStrictEqual(['twice', 'one', 'two', 'len'].map(name => completer.resolveCompletionItem(cdocNames.get(name))
    .documentation.value), [cove, cove, 'A family member.', 'Measures.']);
assert.deepStrictEqual(['    s.', '    o.'].map(text => completer.resolveCompletionItem(cdocItems(text).get('len'))
    .documentation.value), ['The size.', 'The other size.']);
// Of a group's comment, hover shows a name with a paragraph of its own no line that belongs only to other names, then a
// link to the whole; a name without one sees it all, with no link; completion shows the same text, without the link.
const groups = `${process.cwd()}/groups`;
fs.mkdirSync(`${groups}/source`, { recursive: true });
fs.writeFileSync(`${groups}/cove.project`, '[project]\nname = "groups"\n');
fs.writeFileSync(`${groups}/source/g.h`, '#define GA 1\n#define GB 2\n#define GC 3\n#define SOLE 4\n');
const groupsFile = `${groups}/source/main.cove`;
const groupsLines = ['import c "g.h";', '', '/**', ' * Opening.', ' *', ' * `GA`: the first.', ' *', ' * Example:',
    ' * ```cove', ' * int a = GA;', ' *', ' * `GB`: code.', ' * ```', ' *', ' * `GB`: the second.', ' *', ' * See: g.h.',
    ' */', '[[doc(GA, GB, GC)]];', '', '/** `SOLE`: a name alone. */', '[[doc(SOLE)]];', '', 'int main() {',
    '    return GA + GB + GC + SOLE;', '}', ''];
fs.writeFileSync(groupsFile, groupsLines.join('\n'));
const groupsStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
groupsStore.update(checkTarget(groupsFile), childProcess.execFileSync(process.env.COVE, ['check', '--index'],
    { maxBuffer: indexBytes, cwd: groups }).toString());
const groupsDocument = { uri: { fsPath: groupsFile }, getText: () => groupsLines.join('\n'),
    lineAt: n => ({ text: groupsLines[n] }) };
const groupHover = (name, line = groupsLines.length - 3) => hoverer.provideHover(groupsDocument,
    { line, character: groupsLines[line].indexOf(name) + 1 }).contents.value;
const [groupStart, groupOwn, groupOther, groupEnd] = ['Opening.', '`GA`: the first.\n\nExample:\n```cove\nint a = GA;\n\n' +
    '`GB`: code.\n```', '`GB`: the second.', 'See: g.h.'];
const groupLink = `\n\n*[The whole comment](file://${encodeURI(groupsFile)}#3%2C1) documents other names too.*`;
const groupText = { GA: [groupStart, groupOwn, groupEnd], GB: [groupStart, groupOther, groupEnd],
    GC: [groupStart, groupOwn, groupOther, groupEnd], SOLE: ['`SOLE`: a name alone.'] };

for (const [n, name] of ['GA', 'GB', 'GC', 'SOLE'].entries()) {
    const shown = `\`\`\`c\n#define ${name} ${n + 1}\n\`\`\`\n\n\nType: \`int\`\n\n${groupText[name].join('\n\n')}`;
    assert.strictEqual(groupHover(name).trim(), shown + (n < 2 ? groupLink : ''));
}

assert.ok(groupHover('GB', groupsLines.indexOf('[[doc(GA, GB, GC)]];')).endsWith(`${groupText.GB.join('\n\n')}${groupLink}`));
const groupItems = completer.provideCompletionItems(groupsDocument, { line: groupsLines.length - 3,
    character: groupsLines.at(-3).indexOf('GA') + 1 });
assert.deepStrictEqual(Object.keys(groupText).map(name => completer.resolveCompletionItem(groupItems
    .find(i => i.label === name)).documentation.value), Object.values(groupText).map(text => text.join('\n\n')));
// The doc statement's `doc` is an attribute name, which shows its text; `optional` has one too.
const docWord = hoverer.provideHover(cdocsDocument(cdocsLines), { line: cdocsLines.indexOf('[[doc(twice, one)]];'), character: 3 }).contents.value;
assert.ok(order(docWord, '```cove\n[[doc]]\n```', wordDocs.get('[[doc]]')));
assert.match(wordDocs.get('[[optional]]'), /\n\nSee: \[spec 2\.8\]/);
// A text's example keeps its lines, their indentation and the empty ones.
assert.match(wordDocs.get('trait'),
    /\.\n\nExample:\n```cove\n(?:.*\n)+trait Shape \{\n {4}double .*;\n\}\n\n(?:.*\n)+```\n\nSee: /);
// Hover and completion show a number type's size and limits before the text that was there: for a keyword those of the
// whole type it is part of, in completion of the type it names alone; for a typedef and a macro that names a type those
// of its type, by its own name where one macro call declares two; none for a variable.
const num = `${process.cwd()}/num`;
fs.mkdirSync(num, { recursive: true });
fs.writeFileSync(`${num}/num.h`, '#define u8 unsigned char\n#define BOTH typedef int a_t; typedef long b_t;\nBOTH\n');
fs.writeFileSync(`${num}/ids.cove`, '/** A key. */\ntypedef unsigned int Id;\n');
const numFile = `${num}/main.cove`;
const numLines = ['import ids { Id, Id as Key };', 'import std::types { size_t };', 'import c "num.h";', '',
    'typedef short Own;', '', 'int main() {', '    unsigned long wide = 1;', '    Id id = 2;', '    Key key = 3;',
    '    size_t n = 4;', '    u8 byte = 5;', '    a_t a = 6;', '    b_t b = 7;', '    Own own = 8;', '    double d = 9;',
    '', '    return (int)(wide + id + key + n + byte + a + b + own + d) - 45;', '}', ''];
fs.writeFileSync(numFile, numLines.join('\n'));
const numStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
const numCheck = text => childProcess.spawnSync(process.env.COVE, ['check', '--index', '--unsaved', 'main.cove',
    '--cflag', '--target=x86_64-linux-gnu'], { cwd: num, maxBuffer: indexBytes,
    input: `${Buffer.byteLength(text)} main.cove\n${text}` }).stdout.toString();
const numText = numCheck(numLines.join('\n'));
numStore.update(checkTarget(numFile), numText);
const numDocument = lines => ({ uri: { fsPath: numFile }, getText: () => lines.join('\n'),
    lineAt: n => ({ text: lines[n] }) });
const numHover = (text, name) => {
    const line = numLines.findIndex(l => l.includes(text));
    return hoverer.provideHover(numDocument(numLines), { line,
        character: numLines[line].indexOf(text) + text.indexOf(name) + 1 }).contents.value;
};
// The type whose size and limits a text shows, by its one line of them.
const limited = text => (text ?? '').match(/^`[^`]+`(?=: \d+ bytes?, .* on x86_64-unknown-linux-gnu$)/gm)?.join() ?? '';
const numHovers = [['unsigned long wide', 'unsigned', 'unsigned long'], ['unsigned long wide', 'long', 'unsigned long'],
    ['double d', 'double', 'double'], ['Id id', 'Id', 'unsigned int'], ['Key key', 'Key', 'unsigned int'],
    ['size_t n', 'size_t', 'unsigned long'], ['u8 byte', 'u8', 'unsigned char'], ['a_t a', 'a_t', 'int'],
    ['b_t b', 'b_t', 'long'], ['typedef short Own', 'Own', 'short'], ['{ Id,', 'Id', 'unsigned int'],
    ['Id as Key', 'Id', 'unsigned int'], ['Id as Key', 'Key', 'unsigned int'], ['{ size_t }', 'size_t', 'unsigned long'],
    ['long wide', 'wide', ''], ['wide + id', 'wide', ''], ['wide + id', 'id', '']];
assert.deepStrictEqual(numHovers.map(([text, name]) => [text, name, limited(numHover(text, name)).replaceAll('`', '')]),
    numHovers);
const numWords = parseIndex(num, numText).wordDocs;
assert.ok(numHover('unsigned long wide', 'long').endsWith('0 to 18,446,744,073,709,551,615 on ' +
    `x86_64-unknown-linux-gnu\n\n${numWords.get('long')}`));
assert.ok(order(numHover('Id id', 'Id'), 'typedef unsigned int Id;\n```', '`unsigned int`: 4 bytes, ', 'A key.'));
const numItems = new Map(['u', 'l', 'I', 'O', 's', 'w'].flatMap(typed => {
    const lines = [...numLines.slice(0, 16), `    ${typed}`, ...numLines.slice(16)];
    numStore.update(checkTarget(numFile), numCheck(lines.join('\n')), new Map([[numFile, lines.join('\n')]]));
    const items = completer.provideCompletionItems(numDocument(lines), { line: 16, character: 5 });
    return items.map(i => [i.label, completer.resolveCompletionItem(i).documentation?.value]);
}));
assert.deepStrictEqual(['long', 'unsigned', 'signed', 'Id', 'Own', 'size_t', 'u8', 'wide'].map(name =>
    limited(numItems.get(name))), ['`long`', '', '', '`unsigned int`', '`short`', '`unsigned long`', '`unsigned char`', '']);
assert.ok(numItems.get('long').endsWith(`\n\n${numWords.get('long')}`));
// One place read as two number types has no line, however many modules read it.
assert.deepStrictEqual([['int', 'int'], ['int', 'long'], ['int', 'long', 'int']].map(types =>
    [...parseIndex(num, indexFrom(types.map(type => `number\tx.h\t1\t1\t${type}\tt`).join('\n'))).numbers
        .values()]), [['int'], [null], [null]]);
// Hover and completion show, against a real index: on a module name `module <name>` and its module doc comment; on a
// function of a trait impl its own doc comment, if any, then its trait function's after a line naming it; on a struct
// or an enum its doc comment, then its members, each with its comment, an enumerator with its value, an internal one
// left out.
const tallyProject = `${process.cwd()}/tally`;
fs.mkdirSync(`${tallyProject}/source`, { recursive: true });
fs.writeFileSync(`${tallyProject}/cove.project`, '[project]\nname = "tally"\n');
fs.writeFileSync(`${tallyProject}/source/tally.cove`, ['/**', ' * Counts of bytes by class.', ' */',
    'import std::types { size_t };', '', '/** A value that falls into one class. */', 'trait Classify {',
    '    /** The class of this value. */', '    int classify() const;', '}', '', 'impl Classify for char {',
    '    int classify() const {', '        return 0;', '    }', '}', '', 'impl Classify for short {',
    '    /** Always 1. */', '    int classify() const {', '        return 1;', '    }', '}', '',
    '/** Counts of bytes, by class. */', 'struct Tally {', '    size_t counts[4];    // the bytes of each class',
    '    size_t total;        // the bytes of every class together', '    int _seen;           // internal',
    '    int spare;', '}', '', '/** The class of a byte. */', 'enum Class {', '    LETTER,       // a letter',
    '    DIGIT = 4,    // a digit', '    OTHER,', '}', '', '/** A shape. */', 'struct Shape {', '    int kind;    // which',
    '    union {', '        int radius;    // round', '        int side;      // square', '    };', '    struct {',
    '        int a;', '    } pair;      // two', '}', '', 'enum Way { UP, DOWN }    // where to go', ''].join('\n'));
const tallyFile = `${tallyProject}/source/main.cove`;
const tallyLines = ['import tally;', '', 'int main() {', "    char c = 'a';", '    short s = 2;',
    '    tally::Tally t = {};', '    tally::Class k = tally::OTHER;', '',
    '    return c.classify() + s.classify() - 1 + (int)t.total + k - 5;', '}', '',
    'int shape(tally::Shape p, tally::Way w) {', '    return p.radius + w;', '}', ''];
fs.writeFileSync(tallyFile, tallyLines.join('\n'));
const tallyStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
const tallyText = childProcess.execFileSync(process.env.COVE, ['check', '--index'], { maxBuffer: indexBytes,
    cwd: tallyProject }).toString();
tallyStore.update(checkTarget(tallyFile), tallyText);
const tallyDocument = current => ({ uri: { fsPath: tallyFile }, getText: () => current.join('\n'),
    lineAt: n => ({ text: current[n] }) });
const tallyHover = (line, name, from = 0) => hoverer.provideHover(tallyDocument(tallyLines),
    { line, character: tallyLines[line].indexOf(name, from) + 1 }).contents.value;
assert.strictEqual(tallyHover(0, 'tally'), '\n```cove\nmodule tally\n```\n\n\nCounts of bytes by class.');
const traitDoc = 'From `Classify::classify`:\n\nThe class of this value.';
assert.ok(tallyHover(8, 'classify').endsWith(`\`\`\`\n\n\n${traitDoc}`), tallyHover(8, 'classify'));
assert.ok(tallyHover(8, 'classify', tallyLines[8].indexOf('s.')).endsWith(`\`\`\`\n\n\nAlways 1.\n\n${traitDoc}`));
const tallyFields = 'Counts of bytes, by class.\n\nFields:\n- `size_t counts[4]`: the bytes of each class\n' +
    '- `size_t total`: the bytes of every class together\n- `int spare`';
assert.ok(tallyHover(5, 'Tally').endsWith(tallyFields), tallyHover(5, 'Tally'));
assert.ok(tallyHover(6, 'Class').endsWith('The class of a byte.\n\nValues:\n- `LETTER` = 0: a letter\n' +
    '- `DIGIT` = 4: a digit\n- `OTHER` = 5'), tallyHover(6, 'Class'));
// The fields of an anonymous union are its enclosing struct's, a nested struct's are not, and a one-line enum's comment
// is its own, not its values'.
assert.ok(tallyHover(11, 'Shape').endsWith('A shape.\n\nFields:\n- `int kind`: which\n- `int radius`: round\n' +
    '- `int side`: square\n- `pair` (`struct <anonymous>`): two'), tallyHover(11, 'Shape'));
assert.ok(tallyHover(11, 'Way').endsWith('where to go\n\nValues:\n- `UP` = 0\n- `DOWN` = 1'), tallyHover(11, 'Way'));
// Completion answers from a check of the text with the line being typed, as it waits for one.
const tallyItems = text => {
    const current = [...tallyLines.slice(0, 7), text, ...tallyLines.slice(7)];
    const joined = current.join('\n');
    const run = childProcess.spawnSync(process.env.COVE, ['check', '--index', '--unsaved'], { cwd: tallyProject,
        maxBuffer: indexBytes, input: `${Buffer.byteLength(joined)} source/main.cove\n${joined}` });
    tallyStore.update(checkTarget(tallyFile), run.stdout.toString(), new Map([[tallyFile, joined]]));
    const items = completer.provideCompletionItems(tallyDocument(current), { line: 7, character: text.length });
    tallyStore.update(checkTarget(tallyFile), tallyText);
    return new Map(items.map(i => [i.label, i]));
};
const documentation = (text, label) => completer.resolveCompletionItem(tallyItems(text).get(label)).documentation.value;
assert.strictEqual(documentation('    tal', 'tally'), 'Counts of bytes by class.');
assert.strictEqual(documentation('    c.', 'classify'), traitDoc);
assert.strictEqual(documentation('    tally::', 'Tally'), tallyFields);
// Hover shows on a function's parameter, after what it showed before, its item in the function's doc comment, for a
// trait impl's function then that of the trait's parameter of the same number, after a line naming the trait's
// function; so in the signature, in the body and on a named argument, against a real index. Nothing more on a parameter
// without an item: one of a function pointer, one of a function without a doc comment, one whose comment is not laid
// out as docs/conventions.md says.
const itemsProject = `${process.cwd()}/items`;
fs.mkdirSync(`${itemsProject}/source`, { recursive: true });
fs.writeFileSync(`${itemsProject}/cove.project`, '[project]\nname = "items"\n');
const itemsFile = `${itemsProject}/source/main.cove`;
let itemsText = `import std::io;
import std::math { Vec4f };

/**
 * Applies.
 *
 * Parameters:
 * - \`a\`: the base
 * - \`f\`: a multiple of \`a\`: 2 or 4,
 *   **never** 0
 * - \`v\`, \`w\`: the bounds
 *
 * Example:
 * \`\`\`cove
 * - \`a\`: not this
 * \`\`\`
 */
int apply(int a, int f, int v = 0, int w = 0) {
    return a + f + v + w;
}

/**
 * Prints.
 *
 * Parameters:
 * - \`format\`: the text
 * - \`...args\`: the values
 */
void show(const char *format, ...args) {
    io::printf(format, ...args);
}

/**
 * Twice.
 *
 * Parameters:
 * - \`item\`: any value
 */
T same<T>(T item) {
    return item;
}

trait Area {
    /**
     * Scaled area.
     *
     * Parameters:
     * - \`factor\`: the factor
     * - \`extra\`: the extra
     */
    int scaled(int factor, int, int extra);
}

struct P {
    int side;
}

struct Q {
    int side;
}

impl Area for P {
    int scaled(int by, int extra, int factor) {
        return self.side * by + extra + factor;
    }
}

impl Area for Q {
    /**
     * Its own.
     *
     * Parameters:
     * - \`extra\`: its own extra
     */
    int scaled(int factor, int middle, int extra) {
        return self.side * factor + middle + extra;
    }
}

int bare(int plain) {
    return plain;
}

/**
 * Calls.
 *
 * Parameters:
 * - \`a\`: the value to pass
 */
int call(int a, int (*g)(int a, int b)) {
    return g(a, 1);
}

/**
 * Loose.
 *
 * Parameters:
 *
 * - \`loose\`: not read
 */
int spaced(int loose) {
    return loose;
}

/**
 * Opens.
 *
 * Parameters:
 * - \`mode\`: one of
 *   - \`at\`: append
 *   - \`rd\`: read
 * - \`at\`: the address
 */
void nested(int mode, int at) {}

/**
 * Runs together.
 *
 * Parameters:
 * - \`joined\`: the count
 * Returns:
 * - \`other\`: nothing
 */
void crowded(int joined, int other) {}

/**
 * Two paragraphs.
 *
 * Parameters:
 * - \`first\`: one
 *
 *   more
 * - \`second\`: two
 */
void loosely(int first, int second) {}

/**
 * Apart.
 *
 * Parameters:
 * - \`near\`: one
 *
 * - \`far\`: two
 */
void apart(int near, int far) {}

/**
 * Reads a comment such as
 * \`\`\`text
 *
 * Parameters:
 * - \`sample\`: not this
 * \`\`\`
 *
 * Parameters:
 * - \`sample\`: the count
 */
void sampled(int sample) {}

/**
    Without stars.

    Parameters:
    - \`way\`: one of
      - \`to\`: there
    - \`to\`: the end
*/
void starless(int way, int to) {}

/**
 * Compares.
 *
 * Parameters:
 * - \`left\`: the first
 */
typedef int Compare(int left, int right);

int main() {
    int x = 1;
    P p = { 1 };
    Vec4f lanes = {};
    lanes = lanes.clamp(.low = lanes, .high = lanes);
    show("%d", 1);
    x = apply(x, .f = 2);
    x = same(.item = x) + bare(.plain = x) + call(x, nullptr) + spaced(.loose = x);

    return p.scaled(1, 2, .extra = 3);
}
`;
fs.writeFileSync(itemsFile, itemsText);
const itemsStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
let itemsIndex = childProcess.execFileSync(process.env.COVE, ['check', '--index'], { maxBuffer: indexBytes,
    cwd: itemsProject }).toString();
itemsStore.update(checkTarget(itemsFile), itemsIndex);
const itemsDocument = (text, file = itemsFile) => ({ uri: { fsPath: file }, getText: () => text,
    lineAt: n => ({ text: text.split('\n')[n] }) });
// The hover on the name at the `@` of `marked`, a piece of the text with an `@` put before the name.
const itemHover = (marked, text = itemsText, file = itemsFile) => {
    const at = text.indexOf(marked.replace('@', ''));
    assert.ok(at >= 0 && text.indexOf(marked.replace('@', ''), at + 1) < 0, `not one: ${marked}`);
    const before = text.slice(0, at + marked.indexOf('@')).split('\n');
    return hoverer.provideHover(itemsDocument(text, file), { line: before.length - 1,
        character: before.at(-1).length }).contents.value;
};
// What hover shows after the declaration and its type.
const itemOf = shown => shown.slice(shown.lastIndexOf('```') + 3).split('\n\n').map(part => part.trim())
    .filter(part => part && !part.startsWith('Type: ')).join('\n\n');
const multiple = '`f`: a multiple of `a`: 2 or 4,\n**never** 0';
const fromTrait = item => `From \`Area::scaled\`:\n\n${item}`;
const ownExtra = `\`extra\`: its own extra\n\n${fromTrait('`extra`: the extra')}`;
for (const [marked, item] of [
    ['apply(int @a', '`a`: the base'], ['return @a + f', '`a`: the base'],
    ['int @f, int v', multiple], ['a + @f + v', multiple], ['.@f = 2', multiple],
    ['int @v = 0', '`v`, `w`: the bounds'], ['int @w = 0', '`v`, `w`: the bounds'],
    ['...@args) {', '`...args`: the values'], ['...@args);', '`...args`: the values'],
    ['T @item', '`item`: any value'], ['return @item', '`item`: any value'], ['.@item = x', '`item`: any value'],
    ['int @factor, int, ', '`factor`: the factor'], ['int, int @extra', '`extra`: the extra'],
    ['.@extra = 3', '`extra`: the extra'],
    ['int @by', fromTrait('`factor`: the factor')], ['* @by', fromTrait('`factor`: the factor')],
    ['int by, int @extra', ''], ['by + @extra', ''],
    ['extra, int @factor', fromTrait('`extra`: the extra')], ['+ extra + @factor', fromTrait('`extra`: the extra')],
    ['middle, int @extra', ownExtra], ['middle + @extra', ownExtra],
    ['int @factor, int middle', fromTrait('`factor`: the factor')],
    ['side * @factor', fromTrait('`factor`: the factor')], ['int @middle', ''],
    ['int @plain', ''], ['return @plain', ''], ['.@plain = x', ''],
    ['call(int @a', '`a`: the value to pass'], ['g)(int @a', ''], ['a, int @b)', ''],
    ['int @loose', ''], ['return @loose', ''], ['.@loose = x', ''],
    ['nested(int @mode', '`mode`: one of\n- `at`: append\n- `rd`: read'], ['int mode, int @at', '`at`: the address'],
    ['int @joined', ''], ['int joined, int @other', ''], ['int @first', ''], ['int first, int @second', ''],
    ['int @near', ''], ['int near, int @far', ''],
    ['int @sample', '`sample`: the count'], ['int @way', ''], ['int way, int @to', ''],
    ['Compare(int @left', '`left`: the first'], ['int left, int @right', ''], ['apply(@x', ''],
]) {
    const shown = itemHover(marked);
    assert.strictEqual(itemOf(shown), item, `${marked}: ${shown}`);
}
assert.ok(order(itemHover('return @self.side * by'), 'Type: `struct P *`\n\n`self` is the implicit first'));
assert.ok(itemHover('.@low = lanes').endsWith("\n\n`low`: each lane's lower bound."));
assert.ok(itemHover('.@high = lanes').endsWith("\n\n`high`: each lane's upper bound, not below `low`."));
// Completion's item details show the same, from a check of the text with the line being typed.
const itemsIn = (head, typed) => {
    const at = itemsText.indexOf('{\n', itemsText.indexOf(head)) + 2;
    const text = `${itemsText.slice(0, at)}${typed}\n${itemsText.slice(at)}`;
    const run = childProcess.spawnSync(process.env.COVE, ['check', '--index', '--unsaved'], { cwd: itemsProject,
        maxBuffer: indexBytes, input: `${Buffer.byteLength(text)} source/main.cove\n${text}` });
    itemsStore.update(checkTarget(itemsFile), run.stdout.toString(), new Map([[itemsFile, text]]));
    const items = completer.provideCompletionItems(itemsDocument(text), {
        line: itemsText.slice(0, at).split('\n').length - 1, character: typed.length });
    itemsStore.update(checkTarget(itemsFile), itemsIndex);
    return items;
};
const itemDetails = (head, typed) => {
    const items = itemsIn(head, typed);
    return name => completer.resolveCompletionItem(items.find(i => i.label === name)).documentation.value;
};
assert.deepStrictEqual(['a', 'f'].map(itemDetails('int apply(', '    ar')), ['`a`: the base', multiple]);
assert.strictEqual(itemDetails('void show(', '    ar')('args'), '`...args`: the values');
// Hover shows on a type parameter, in its list, a signature, a body and a bound, its item in its declaration's doc
// comment, then in that of the declaration an impl takes it from, after a line naming that: the struct's parameter at
// its position, that of the trait it is the type argument for, or the trait function's. Nothing where no comment has an
// item: a declaration without a doc comment, a section with a blank line below its label, or `E` in `Elem<E *>`.
itemsText = `import std::list { List };
import std::ops;

/**
 * Two values.
 *
 * Type parameters:
 * - \`A\`: the first half
 * - \`B\`: the second half,
 *   **last**
 */
struct Pair<A, B> {
    A a;
    B b;
}

/**
 * Leads to an element.
 *
 * Type parameters:
 * - \`E\`: what it leads to
 */
trait Elem<E> {
    E elem() const;
}

/**
 * Scales.
 *
 * Type parameters:
 * - \`S\`: the scale
 */
trait Scale<S> {
    /**
     * By a factor of another type.
     *
     * Type parameters:
     * - \`U\`: the factor
     */
    S scaled<U>(S by, U factor) const;
}

trait Twin<D> {
    Self twin(D by) const;
}

/** A pointer-like value. */
struct Ptr<K> {
    K k;
}

/**
 * A holder.
 *
 * Type parameters:
 * - \`H\`: what is held
 */
struct Hold<H> {
    H h;
}

/**
 * Picks.
 *
 * Type parameters:
 * - \`T\`: any value
 *
 * Parameters:
 * - \`one\`: the value
 */
T pick<T: Elem<int>, O: Elem<Hold<Hold<T>>>>(T one, O other) {
    T copy = one;
    (void)other;
    return copy;
}

impl<X: ops::Eq, Y> Pair<X, Y> {
    Y second(Y instead) const {
        Y kept = instead;
        return self.a == self.a ? self.b : kept;
    }

    /**
     * Both.
     *
     * Type parameters:
     * - \`W\`: a weight
     */
    W both<W, Z: Elem<W>>(W weight, Z z) const {
        W copy = weight;
        (void)z;
        return copy;
    }
}

/**
 * Of what it holds.
 *
 * Type parameters:
 * - \`G\`: held, and an element
 * - \`N\`: the inner one
 */
impl<G: Elem<N>, N> Hold<G> {
    N inner(N other) const {
        N got = self.h.elem();
        (void)other;
        return got;
    }
}

impl<K: Elem<E *>, E> Ptr<K> {
    E *to() const {
        return self.k.elem();
    }
}

impl<Q, R> Scale<Q> for Pair<Q, R> {
    Q scaled<V>(Q by, V factor) const {
        V copy = factor;
        (void)copy;
        return by;
    }
}

impl<F: ops::Float> Scale<F> for F<3> {
    F scaled<U>(F by, U factor) const {
        F lane = self.x;
        (void)factor;
        return lane * by;
    }
}

/**
 * Of three lanes.
 *
 * Type parameters:
 * - \`L\`: a lane
 */
impl<L: ops::Float> L<3> {
    L first_of(L other) const {
        L lane = self.x;
        return lane + other;
    }
}

M bare<M>(M m) {
    return m;
}

/**
 * Spaced.
 *
 * Type parameters:
 *
 * - \`J\`: not read
 */
J spaced<J>(J j) {
    return j;
}

int main() {
    List<int> none = {};
    none.free();
    return bare(0) + spaced(0);
}
`;
fs.writeFileSync(itemsFile, itemsText);
const typesRun = childProcess.spawnSync(process.env.COVE, ['check', '--index', '--no-warn-missing-docs'],
    { maxBuffer: indexBytes, cwd: itemsProject });
assert.strictEqual(typesRun.stderr.toString(), '');
itemsIndex = typesRun.stdout.toString();
itemsStore.update(checkTarget(itemsFile), itemsIndex);
const [ofHalf, ofLast] = ['From `Pair`:\n\n`A`: the first half', 'From `Pair`:\n\n`B`: the second half,\n**last**'];
const [ofScale, ofFactor] = ['From `Scale`:\n\n`S`: the scale', 'From `Scale::scaled`:\n\n`U`: the factor'];
const [ofHeld, ofInner] = ['`G`: held, and an element\n\nFrom `Hold`:\n\n`H`: what is held',
    '`N`: the inner one\n\nFrom `Elem`:\n\n`E`: what it leads to'];
for (const [marked, item] of [
    ['pick<@T', '`T`: any value'], ['(@T one', '`T`: any value'], ['@T copy = one', '`T`: any value'],
    ['O: Elem<Hold<Hold<@T>>>', '`T`: any value'], ['Hold<T>>>>(T @one', '`one`: the value'], ['@O: Elem<Hold<Hold<T>>>', ''],
    ['Pair<@A, B> {', '`A`: the first half'], ['@B b;', '`B`: the second half,\n**last**'],
    ['trait Elem<@E>', '`E`: what it leads to'], ['@E elem()', '`E`: what it leads to'],
    ['trait Scale<@S>', '`S`: the scale'], ['@S scaled<U>(S', '`S`: the scale'],
    ['S scaled<@U>', '`U`: the factor'], ['S by, @U factor', '`U`: the factor'],
    ['<@X: ops', ofHalf], ['Eq, @Y>', ofLast], ['second(@Y', ofLast], ['@Y kept', ofLast],
    ['both<@W', '`W`: a weight'], ['(@W weight', '`W`: a weight'], ['@W copy', '`W`: a weight'],
    ['Z: Elem<@W>', '`W`: a weight'], ['W, @Z', ''],
    ['<@G: Elem', ofHeld], ['> Hold<@G>', ofHeld], ['<G: Elem<@N>', ofInner], ['Elem<N>, @N>', ofInner], ['inner(@N', ofInner],
    ['@N got', ofInner],
    ['impl<@K: Elem', ''], ['@E *>, E', ''], ['@E *to', ''],
    ['impl<@Q, R', ofHalf], ['Q, @R> Scale', ofLast], ['Scale<@Q> for', ofHalf], ['@Q scaled', ofHalf],
    ['scaled<@V>', ofFactor], ['by, @V factor', ofFactor], ['@V copy', ofFactor],
    ['<@F: ops', ofScale], ['Scale<@F>', ofScale], ['@F lane', ofScale], ['F scaled<@U>', ofFactor],
    ['<@L: ops', '`L`: a lane'], ['(@L other', '`L`: a lane'], ['@L lane', '`L`: a lane'],
    ['bare<@M', ''], ['(@M m', ''], ['spaced<@J', ''], ['(@J j', ''],
]) {
    const shown = itemHover(marked);
    assert.strictEqual(itemOf(shown), item, `${marked}: ${shown}`);
}
assert.ok(itemHover('@Self twin').includes('`Self`') && !itemHover('@Self twin').includes('From `'));
// In a method of std's `List<T>` the item comes from the struct, its own of `impl<T> List<T>` being none.
const listFile = /^span\t(\S*\/std\/list\.cove)\t/m.exec(rowsOf(itemsIndex).join('\n'))[1];
const listText = fs.readFileSync(listFile, 'utf8');
const listItem = itemOf(itemHover('struct List<@T>', listText, listFile));
assert.ok(listItem.startsWith('`T`: an element, whose size must not be 0.'), listItem);
const listImpl = itemHover('\nimpl<@T> List<T> {', listText, listFile);
assert.strictEqual(itemOf(listImpl), `From \`List\`:\n\n${listItem}`);
assert.deepStrictEqual([['T pick<', '    '], ['Y second(', '    '], ['N inner(', '    ']].map(([head, typed], n) =>
    itemDetails(head, typed)('TYN'[n])), ['`T`: any value', ofLast, ofInner]);
// A type parameter after a bound with type arguments of its own has its stop too.
assert.strictEqual(inserted(itemsIn('T pick<', '    ').find(i => i.label === 'pick')), 'pick<${1:T}, ${2:O}>($3)');
// A typedef of a file's top level shows, after its doc comment, a vector's lanes and operators or a matrix's columns
// and operators, then the impls in scope through it, each by its head as written, by file and line, with its module
// and its functions as called, those of a module the file cannot call and a `_` name left out, in hover and in
// completion's item details alike; a pointer to a vector shows no lanes, a struct's typedef only its impls; a variable
// of the type keeps its `Type:` line.
const lanesProject = `${process.cwd()}/lanes`;
fs.mkdirSync(`${lanesProject}/source`, { recursive: true });
fs.writeFileSync(`${lanesProject}/cove.project`, '[project]\nname = "lanes"\n');
fs.writeFileSync(`${lanesProject}/source/shapes.cove`, ['/** A point in space. */', 'typedef float<3> Point;',
    'typedef float<8> Wide;        // eight lanes', 'typedef double<4,3> Frame;    // a frame', '', 'impl Point {',
    '    /** The sum of the lanes. */', '    float sum() const {', '        return self.x + self.y + self.z;', '    }', '',
    '    /** The origin. */', '    static Point origin() {', '        return (Point){};', '    }', '',
    '    /** Half the first lane. */', '    float _half() const {', '        return self.x / 2;', '    }', '}', '',
    '/** A value with a size. */', 'trait Measure {', '    /** The size. */', '    float measure() const;', '}', '',
    'impl Measure for Point {', '    float measure() const {', '        return self.x;', '    }', '}', '',
    'typedef float<3> Spot;        // the same type', 'typedef Point *Ref;           // a reference', '',
    'struct pair {', '    int a;', '    int b;', '}', '', 'typedef struct pair Pair;     // two numbers', '',
    'impl Pair {', '    /** The total. */', '    int total() const {', '        return self.a + self.b;', '    }', '}',
    ''].join('\n'));
fs.writeFileSync(`${lanesProject}/source/extra.cove`, ['import shapes { Point };', '', 'impl Point {',
    '    /** Twice the sum. */', '    float doubled() const {', '        return 2 * self.sum();', '    }', '}', '']
    .join('\n'));
fs.writeFileSync(`${lanesProject}/source/helper.cove`, 'import extra;\n\n/** One. */\nint one() {\n    return 1;\n}\n');
const lanesFile = `${lanesProject}/source/main.cove`;
const extraFile = `${lanesProject}/source/extra.cove`;
const lanesLines = ['import shapes { Point, Wide, Frame, Spot, Ref, Pair };', 'import helper;', '', 'int main() {',
    '    Point p = Point::origin();', '    Wide w = {};', '    Frame f = {};', '',
    '    return (int)(p.sum() + w[0] + f[0][0]) + helper::one() - 1;', '}', '',
    'int other(Spot s, Ref r, Pair q) {', '    return (int)(s.x + r.x) + q.total();', '}', ''];
fs.writeFileSync(lanesFile, lanesLines.join('\n'));
const lanesStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
const lanesText = childProcess.execFileSync(process.env.COVE, ['check', '--index'], { maxBuffer: indexBytes,
    cwd: lanesProject }).toString();
lanesStore.update(checkTarget(lanesFile), lanesText);
const lanesDocument = (file, current) => ({ uri: { fsPath: file }, getText: () => current.join('\n'),
    lineAt: n => ({ text: current[n] }) });
const lanesHover = (file, current, line, name) => hoverer.provideHover(lanesDocument(file, current),
    { line, character: current[line].indexOf(name) + 1 }).contents.value;
const ops = '- operators act lane by lane, `<`, `<=`, `>` and `>=` giving a lane mask and `==`, `!=` one `bool`; ' +
    "`&&`, `||` and `!` keep C's rules";
const shapesImpl = '- `impl Point`, `shapes`: `.sum`, `Point::origin`\n- `impl Measure for Point`, `shapes`: `.measure`';
const pointText = 'A point in space.\n\nVector of 3 `float` lanes:\n- `.x`, `.y`, `.z`, or `[0]` to `[2]`; a swizzle ' +
    `such as \`.zyx\` names 1 to 4 of them (spec 7.11)\n${ops}\n\nImpls in scope:\n${shapesImpl}`;
const pointHover = lanesHover(lanesFile, lanesLines, 4, 'Point');
assert.ok(pointHover.endsWith(pointText), pointHover);
const wideHover = lanesHover(lanesFile, lanesLines, 5, 'Wide');
assert.ok(wideHover.endsWith('eight lanes\n\nVector of 8 `float` lanes:\n- `[0]` to `[7]`; no swizzles past 4 ' +
    `lanes (spec 7.11)\n${ops}`), wideHover);
const frameHover = lanesHover(lanesFile, lanesLines, 6, 'Frame');
assert.ok(frameHover.endsWith('a frame\n\nMatrix of 4 `double<3>` columns:\n- `[0]` to `[3]`, each a vector, ' +
    '`[c][r]` an element (spec 7.17)\n- `*` with a matrix or a vector is the product; `+` and `-` with a matrix, ' +
    "`+`, `-`, `*`, `/` with a scalar, and unary `-`, `+` act per element"), frameHover);
const spotHover = lanesHover(lanesFile, lanesLines, 11, 'Spot');
assert.ok(spotHover.endsWith('the same type\n\nVector of 3 `float` lanes:\n- `.x`, `.y`, `.z`, or `[0]` to `[2]`; a ' +
    `swizzle such as \`.zyx\` names 1 to 4 of them (spec 7.11)\n${ops}\n\nImpls in scope:\n` +
    shapesImpl.replace('Point::origin', 'Spot::origin')), spotHover);
const refHover = lanesHover(lanesFile, lanesLines, 11, 'Ref');
assert.strictEqual(refHover.split('```').at(-1).trim(), 'a reference');
const pairTypedefHover = lanesHover(lanesFile, lanesLines, 11, 'Pair');
assert.ok(pairTypedefHover.endsWith('two numbers\n\nImpls in scope:\n- `impl Pair`, `shapes`: `.total`'), pairTypedefHover);
const extraHover = lanesHover(extraFile, fs.readFileSync(extraFile, 'utf8').split('\n'), 0, 'Point');
assert.ok(extraHover.endsWith(`Impls in scope:\n- \`impl Point\`, \`extra\`: \`.doubled\`\n${shapesImpl}`), extraHover);
assert.ok(lanesHover(lanesFile, lanesLines, 8, 'p.').endsWith('Type: `float<3>`'));
const lanesCurrent = [...lanesLines.slice(0, 7), '    Poi', ...lanesLines.slice(7)];
const lanesJoined = lanesCurrent.join('\n');
const lanesRun = childProcess.spawnSync(process.env.COVE, ['check', '--index', '--unsaved'], { cwd: lanesProject,
    maxBuffer: indexBytes, input: `${Buffer.byteLength(lanesJoined)} source/main.cove\n${lanesJoined}` });
lanesStore.update(checkTarget(lanesFile), lanesRun.stdout.toString(), new Map([[lanesFile, lanesJoined]]));
const pointItem = completer.provideCompletionItems(lanesDocument(lanesFile, lanesCurrent), { line: 7, character: 7 })
    .find(i => i.label === 'Point');
assert.strictEqual(completer.resolveCompletionItem(pointItem).documentation.value, pointText);
// Each function of a typedef's impls list is written as the hovering file calls it: the typedef and a trait as the
// file writes them before `::`, a function the plain call does not reach (an `unreached` line) by its trait, and one
// the file can write no call of left out; completion's item details show the hover's text.
const callsProject = `${process.cwd()}/calls`;
fs.mkdirSync(`${callsProject}/source`, { recursive: true });
fs.writeFileSync(`${callsProject}/cove.project`, '[project]\nname = "calls"\n');
fs.writeFileSync(`${callsProject}/source/traits.cove`, ['/** Lane order. */', 'trait Order {',
    '    /** The first two lanes, swapped. */', '    float<2> yx() const;', '}', ''].join('\n'));
const callsShapes = ['import traits { Order };', '', '/** A point in space. */', 'typedef float<3> Point;', '',
    '/** A value with a size. */', 'trait Measure {', '    /** The size. */', '    float measure() const;', '',
    '    /** A unit value. */', '    static Self unit();', '}', '', '/** One side. */', 'trait Left {',
    '    /** Which side. */', '    int side() const;', '}', '', '/** The other side. */', 'trait Right {',
    '    /** Which side. */', '    int side() const;', '}', '', 'impl Point {',
    '    /** The size, by the first lane. */', '    float measure() const {', '        return self.x;', '    }', '', '    /** The unit point. */',
    '    static Point unit() {', '        return (Point){ 1, 1, 1 };', '    }', '', '    /** The sum. */',
    '    float sum() const {', '        return self.x + self.y + self.z;', '    }', '}', '',
    'impl Measure for Point {', '    float measure() const {', '        return self.y;', '    }', '',
    '    static Point unit() {', '        return (Point){ 2, 2, 2 };', '    }', '}', '', 'impl Left for Point {',
    '    int side() const {', '        return 0;', '    }', '}', '', 'impl Right for Point {', '    int side() const {',
    '        return 1;', '    }', '}', '', 'impl Order for Point {', '    float<2> yx() const {',
    '        return self.yx;', '    }', '}', '', '/** A box. */', 'struct Box<T> {', '    /** The value. */', '    T v;',
    '}', '', 'impl Box<int> {', '    /** The size, by the value. */', '    float measure() const {',
    '        return (float)self.v;', '    }', '}', '', 'impl Measure for Box<int> {', '    float measure() const {',
    '        return 0;', '    }', '', '    static Box<int> unit() {', '        return (Box<int>){ 1 };', '    }', '}',
    ''];
fs.writeFileSync(`${callsProject}/source/shapes.cove`, callsShapes.join('\n'));
fs.writeFileSync(`${callsProject}/source/mid.cove`, 'import shapes;\n\nexport shapes;\n');
const callsThrough = ['import mid;', '', '/** A unit sum. */', 'float unit_sum() {',
    '    mid::Point p = mid::Point::unit();', '', '    return p.sum() + mid::Measure::measure(&p);', '}', ''];
fs.writeFileSync(`${callsProject}/source/through.cove`, callsThrough.join('\n'));
const callsRenamed = ['import shapes { Point as P, Measure };', '', '/** A sum. */', 'float total(P p) {',
    '    return P::Measure::unit().x + Measure::measure(&p) + P::unit().x;', '}', ''];
fs.writeFileSync(`${callsProject}/source/renamed.cove`, callsRenamed.join('\n'));
const callsMain = ['import shapes as geo;', 'import renamed;', 'import through;', '',
    '/** The same type, named like the module. */', 'typedef float<3> geo;', '', 'int main() {',
    '    geo::Point p = geo::Point::unit();', '    geo::Point q = geo::Point::geo::Measure::unit();', '    geo g = p;',
    '    float m = geo::Measure::measure(&p) + p.measure() + g.sum() + through::unit_sum();',
    '    int s = geo::Left::side(&p) + geo::Right::side(&q);', '    float<2> o = p.yx;', '',
    '    return (int)(m + o.x) + s;', '}', ''];
const callsFile = `${callsProject}/source/main.cove`;
fs.writeFileSync(callsFile, callsMain.join('\n'));
const callsStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
const callsText = childProcess.execFileSync(process.env.COVE, ['check', '--index'], { maxBuffer: indexBytes,
    cwd: callsProject }).toString();
callsStore.update(checkTarget(callsFile), callsText);
// The items of one column, by the static functions' entries, the way `Measure` and the sides' traits are written, and
// `impl Order for Point`'s item where the file can name `Order`.
const callsItems = (statics, measure, sides, order) => [
    `- \`impl Point\`, \`shapes\`: \`.measure\`${statics[0]}, \`.sum\``,
    `- \`impl Measure for Point\`, \`shapes\`: \`${measure}::measure(p)\`${statics[1]}`,
    `- \`impl Left for Point\`, \`shapes\`: \`${sides}Left::side(p)\``,
    `- \`impl Right for Point\`, \`shapes\`: \`${sides}Right::side(p)\``, ...order].join('\n');
const callsHovers = [
    [`${callsProject}/source/shapes.cove`, callsShapes, 3, 'Point', callsItems([', `Point::unit`',
        ', `Point::Measure::unit`'], 'Measure', '', ['- `impl Order for Point`, `shapes`: `Order::yx(p)`'])],
    [callsFile, callsMain, 8, 'Point', callsItems([', `geo::Point::unit`', ', `geo::Point::geo::Measure::unit`'],
        'geo::Measure', 'geo::', [])],
    [`${callsProject}/source/renamed.cove`, callsRenamed, 3, 'P', callsItems([', `P::unit`', ', `P::Measure::unit`'],
        'Measure', 'shapes::', [])],
    [`${callsProject}/source/through.cove`, callsThrough, 4, 'Point', callsItems([', `mid::Point::unit`',
        ', `mid::Point::mid::Measure::unit`'], 'mid::Measure', 'mid::', [])],
    [callsFile, callsMain, 10, 'geo', callsItems(['', ''], 'geo::Measure', 'geo::', [])],
];

for (const [file, current, line, word, items] of callsHovers) {
    const hover = lanesHover(file, current, line, word);
    assert.ok(hover.endsWith(`Impls in scope:\n${items}`), `${file}:${line} ${word}\n${hover}`);
}

const callsPoint = completer.provideCompletionItems(lanesDocument(callsFile, callsMain), { line: 8, character: 11 })
    .find(i => i.label === 'Point');
assert.strictEqual(completer.resolveCompletionItem(callsPoint).documentation.value,
    lanesHover(callsFile, callsMain, 8, 'Point').split('```').at(-1).trim());
const callsLines = rowsOf(callsText);
const typedefPlace = 'unreached\tsource/shapes.cove\t4\t18\t';
assert.ok(callsLines.includes(`${typedefPlace}source/main.cove\tsource/shapes.cove\t45\t11`), callsText);
assert.ok(callsLines.includes(`${typedefPlace}source/shapes.cove\tsource/shapes.cove\t67\t14`), callsText);
assert.ok(!callsLines.some(l => /^unreached\t.*\tsource\/shapes\.cove\t(29\t11|39\t11)$/.test(l)), callsText);
// Only a typedef of a module's top level, whose hover lists the calls, has `unreached` lines: none for `Box<int>`'s
// own spelling, whose `measure` of `impl Measure` the inherent one hides (docs/build/editor-index.md).
const ownTypedefs = [typedefPlace, 'unreached\tsource/main.cove\t6\t18\t'];
assert.ok(callsLines.filter(l => l.startsWith('unreached\t')).every(l => ownTypedefs.some(p => l.startsWith(p))),
    callsText);
// A typedef's impls are those that apply to its type: the `alias` lines of `impl<T: ops::Ord> Box<T>` at `PBox`, whose
// `P` does not meet the bound, end in `0`, so the hover leaves the impl out (spec 8.7).
const bounded = `${process.cwd()}/boundedhover`;
fs.mkdirSync(`${bounded}/source`, { recursive: true });
fs.writeFileSync(`${bounded}/cove.project`, '[project]\nname = "boundedhover"\n');
const boundedMain = ['import std::ops;', '', 'struct Box<T> {', '    T value;', '}', '', 'impl<T> Box<T> {',
    '    int size() const {', '        return 1;', '    }', '}', '', 'impl<T: ops::Ord> Box<T> {', '    int least() const {',
    '        return 3;', '    }', '}', '', 'struct P {', '    int x;', '}', '', 'typedef Box<P> PBox;', '', 'int main() {',
    '    return 0;', '}', ''];
const boundedFile = `${bounded}/source/main.cove`;
fs.writeFileSync(boundedFile, boundedMain.join('\n'));
const boundedStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
boundedStore.update(checkTarget(boundedFile), childProcess.execFileSync(process.env.COVE, ['check', '--index'],
    { maxBuffer: indexBytes, cwd: bounded }).toString());
const boundedHover = lanesHover(boundedFile, boundedMain, 22, 'PBox');
assert.ok(boundedHover.endsWith('Impls in scope:\n- `impl<T> Box<T>`, `main`: `.size`'), boundedHover);
// Navigation, against a real index: highlights of a name's group in its file, declarations and stores as writes,
// reads and calls as reads, a taken address as text, and of a keyword's text; implementations of a trait, a struct, a
// trait's function, a call on a known type and a function; type definitions through a pointer, of a struct, of a type
// parameter and none for a built-in type; workspace symbols by the query's characters in order, fields among them, a
// file both builds hold listed once; callers and callees, a call through a trait labelled. Places are written from 1,
// as the index writes them.
const nav = `${process.cwd()}/nav`;
fs.mkdirSync(`${nav}/source`, { recursive: true });
fs.writeFileSync(`${nav}/cove.project`, '[project]\nname = "nav"\n');
fs.writeFileSync(`${nav}/source/geo.cove`, ['struct Point {\n    int x;\n    int y;\n}\n', 'struct Square {\n    int side;\n}\n',
    'trait Area {\n    int area() const;\n}\n', 'impl Point {\n    int sum() const {\n        return self.x + self.y;\n    }\n}\n',
    'impl Area for Point {\n    int area() const {\n        return self.x * self.y;\n    }\n}\n',
    'impl Area for Square {\n    int area() const {\n        return self.side * self.side;\n    }\n}\n',
    'int twice<T: Area>(const T *shape) {\n    return 2 * shape.area();\n}\n'].join('\n'));
fs.writeFileSync(`${nav}/source/main.cove`, ['import geo { Point, Square, twice };\n',
    'int total(const Point *p) {\n    return p.sum() + p.area();\n}\n',
    'int main() {\n    Point p = { .x = 2, .y = 3 };\n    Square s = { .side = 4 };\n' +
    '    int all = total(&p) + twice<Square>(&s);\n\n    all = all - 43;\n\n    return all;\n}\n'].join('\n'));
const navIndex = args => childProcess.execFileSync(process.env.COVE, args,
    { maxBuffer: indexBytes, cwd: nav }).toString();
const navText = navIndex(['check', '--index']);
const navRows = rowsOf(navText);
for (const line of ['impl\tsource/geo.cove\t14\t6\t\t0\t0\tsource/geo.cove\t1\t8',
    'impl\tsource/geo.cove\t20\t15\tsource/geo.cove\t10\t7\tsource/geo.cove\t1\t8',
    'impl\tsource/geo.cove\t26\t15\tsource/geo.cove\t10\t7\tsource/geo.cove\t6\t8',
    'type\tsource/main.cove\t3\t24\tsource/geo.cove\t1\t8', 'type\tsource/main.cove\t9\t12\tsource/geo.cove\t6\t8']) {
    assert.ok(navRows.includes(line), line);
}
assert.ok(!navRows.some(line => line.startsWith('type\tsource/main.cove\t10\t9\t'))); // `int all`
const navStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
navStore.update(checkTarget(`${nav}/source/main.cove`), navText);
require(`${process.env.EXT}/navigation.js`).registerNavigation({ subscriptions: [] });
const navAt = (name, line, column) => {
    const fsPath = path.normalize(`${nav}/source/${name}.cove`);
    const open = vscode.workspace.textDocuments.find(d => d.uri.fsPath === fsPath);
    const text = open ? open.getText() : fs.readFileSync(fsPath, 'utf8');
    return [{ uri: { fsPath }, getText: () => text }, { line: line - 1, character: column - 1 }];
};
const navPlace = (uri, range) => `${path.basename(uri.fsPath, '.cove')} ${range.start.line + 1}:${range.start.character + 1}`;
const lit = (...at) => navigators.highlights.provideDocumentHighlights(...navAt(...at))
    .map(h => `${h.range.start.line + 1}:${h.range.start.character + 1} ${['Text', 'Read', 'Write'][h.kind]}`).sort();
assert.deepStrictEqual(lit('main', 8, 11), ['10:22 Text', '8:11 Write']);
assert.deepStrictEqual(lit('geo', 16, 16), ['16:16 Read', '16:25 Read']);
assert.deepStrictEqual(lit('geo', 21, 9), ['11:9 Write', '21:9 Write', '27:9 Write', '33:22 Read']);
assert.deepStrictEqual(lit('main', 4, 5), ['14:5 Text', '4:5 Text']);
assert.deepStrictEqual(lit('main', 12, 5), ['10:9 Write', '12:11 Read', '12:5 Write', '14:12 Read']);
const implementations = (...at) => navigators.implementation.provideImplementation(...navAt(...at))
    .map(l => navPlace(l.uri, l.range)).sort();
for (const [at, expected] of [
    [['geo', 10, 7], ['geo 20:15', 'geo 26:15']],
    [['geo', 20, 6], ['geo 20:15', 'geo 26:15']],
    [['geo', 1, 8], ['geo 14:6', 'geo 20:15']],
    [['main', 8, 5], ['geo 14:6', 'geo 20:15']],
    [['geo', 11, 9], ['geo 21:9', 'geo 27:9']],
    [['geo', 33, 22], ['geo 21:9', 'geo 27:9']],
    [['main', 4, 24], ['geo 21:9']],
    [['main', 4, 14], ['geo 15:9']],
]) {
    assert.deepStrictEqual(implementations(...at), expected, at.join(':'));
}
// A typedef of a vector or built-in type has the impls its `alias` lines name, whichever typedef their heads name: a
// file of its own, so that the places above stay.
const typedefs = `${process.cwd()}/typedefimpls/shapes.cove`;
fs.mkdirSync(path.dirname(typedefs), { recursive: true });
fs.writeFileSync(typedefs, ['typedef float<3> Vec3;', 'typedef float<3> Color;', 'typedef long Ticks;', '', 'impl Vec3 {',
    '    float sum() const {', '        return self.x + self.y + self.z;', '    }', '}', '', 'impl Ticks {',
    '    long twice() const {', '        return *self * 2;', '    }', '}', '', 'int main() {', '    return 0;', '}',
    ''].join('\n'));
navStore.update(checkTarget(typedefs), childProcess.execFileSync(process.env.COVE, ['check', '--index', typedefs],
    { maxBuffer: indexBytes }).toString());
const typedefFile = path.relative(`${nav}/source`, typedefs).replace(/\.cove$/, '');
assert.deepStrictEqual([[1, 18], [2, 18], [3, 14], [5, 6]].map(([line, column]) =>
    implementations(typedefFile, line, column)), [['shapes 5:6'], ['shapes 5:6'], ['shapes 11:6'], ['shapes 5:6']]);
const typeOf = (...at) => {
    const location = navigators.typeDefinition.provideTypeDefinition(...navAt(...at));
    return location && navPlace(location.uri, location.range);
};
assert.deepStrictEqual([typeOf('main', 4, 12), typeOf('main', 10, 42), typeOf('main', 12, 5), typeOf('geo', 33, 16)],
    ['geo 1:8', 'geo 6:8', null, 'geo 32:11']);
const symbols = query => navigators.symbols.provideWorkspaceSymbols(query).filter(s => s.location.uri.fsPath.startsWith(nav))
    .map(s => `${s.name} ${s.kind} ${navPlace(s.location.uri, s.location.range)} ${s.containerName}`.trim()).sort();
assert.deepStrictEqual(symbols('area'), ['Area Interface geo 10:7', 'area Method geo 11:9 Area',
    'area Method geo 21:9 Point::Area', 'area Method geo 27:9 Square::Area']);
assert.deepStrictEqual(symbols('sid'), ['side Field geo 7:9 Square']);
assert.deepStrictEqual(symbols('TW'), ['twice Function geo 32:5']);
assert.deepStrictEqual(symbols('').map(s => s.split(' ')[0]), ['Area', 'Point', 'Square', 'area', 'area', 'area', 'main',
    'side', 'sum', 'total', 'twice', 'x', 'y']);
assert.deepStrictEqual(symbols('zzz'), []);
fs.writeFileSync(`${nav}/source/geo_test.cove`, 'import std::test;\nimport geo { Point };\n\n[[test]] void sums() {\n' +
    '    Point p = { 1, 2 };\n    test::check(p.sum() == 3);\n}\n');
navStore.update(checkTarget(`${nav}/source/geo_test.cove`), navIndex(['check', '--tests', '--index']));
assert.deepStrictEqual(symbols('sum').filter(s => s.startsWith('sum ')), ['sum Method geo 15:9 Point']);
// The call hierarchy: each item by its name and declaration's place, each call by its range's start.
const calls = item => `${item.name} ${navPlace(item.uri, item.selectionRange)}`;
const prepared = (...at) => navigators.calls.prepareCallHierarchy(...navAt(...at));
const callers = (...at) => navigators.calls.provideCallHierarchyIncomingCalls(prepared(...at))
    .map(c => `${calls(c.from)} [${c.fromRanges.map(r => navPlace(c.from.uri, r)).join(', ')}]`).sort();
const callees = (...at) => navigators.calls.provideCallHierarchyOutgoingCalls(prepared(...at))
    .map(c => `${calls(c.to)} [${c.fromRanges.map(r => `${r.start.line + 1}:${r.start.character + 1}`).join(', ')}]`).sort();
assert.deepStrictEqual(callers('geo', 21, 9), ['total main 3:5 [main 4:24]', 'twice geo 32:5 [geo 33:22]']);
assert.deepStrictEqual(navigators.calls.provideCallHierarchyIncomingCalls(prepared('geo', 21, 9)).map(c => c.from.detail)
    .sort(), ["calls through trait 'Area', which may call another impl", 'int (const struct Point *)']);
assert.deepStrictEqual(callers('geo', 11, 9), ['total main 3:5 [main 4:24]', 'twice geo 32:5 [geo 33:22]']);
assert.deepStrictEqual(callers('geo', 32, 5), ['main main 7:5 [main 10:27]']);
assert.deepStrictEqual(callers('main', 7, 5), []);
assert.deepStrictEqual(callers('main', 3, 5), ['main main 7:5 [main 10:15]']);
assert.deepStrictEqual(callees('geo', 21, 9), []);
assert.deepStrictEqual(callees('geo', 11, 9), []);
assert.deepStrictEqual(callees('geo', 32, 5), ['area geo 11:9 [33:22]']);
assert.deepStrictEqual(callees('main', 7, 5), ['total main 3:5 [10:15]', 'twice geo 32:5 [10:27]']);
assert.deepStrictEqual(callees('main', 3, 5), ['area geo 21:9 [4:24]', 'sum geo 15:9 [4:14]']);
assert.deepStrictEqual([prepared('main', 12, 5), prepared('main', 8, 5)], [null, null]);
const total = prepared('main', 10, 15);
assert.deepStrictEqual([total.name, total.detail, calls(total)], ['total', 'int (const struct Point *)', 'total main 3:5']);
// In a buffer edited since the check, with `total`'s return line changed and a line inserted after it, a record on a
// changed line is not shown and the records below follow the edit: highlights, calls and symbols alike.
const navMain = `${nav}/source/main.cove`;
const editedMain = fs.readFileSync(navMain, 'utf8').split('\n');
editedMain.splice(3, 1, '    return p.area() + p.sum();', '    // inserted');
vscode.workspace.textDocuments = [{ uri: { fsPath: navMain }, getText: () => editedMain.join('\n') }];
assert.deepStrictEqual(lit('main', 13, 5), ['11:9 Write', '13:11 Read', '13:5 Write', '15:12 Read']);
assert.deepStrictEqual(lit('main', 3, 24), ['3:24 Write']);
assert.deepStrictEqual(callees('main', 3, 5), []);
assert.deepStrictEqual(callees('main', 8, 5), ['total main 3:5 [11:15]', 'twice geo 32:5 [11:27]']);
assert.deepStrictEqual(symbols('').filter(s => s.includes(' main ')), ['main Function main 8:5', 'total Function main 3:5']);
// A target on a line edited since the check: Go to Implementation gives the declaration, as go to definition does,
// highlights compare within the cursor's index, and workspace symbols leave the edited declaration out.
const navGeo = `${nav}/source/geo.cove`;
const editedGeo = fs.readFileSync(navGeo, 'utf8').split('\n').map((text, n) => (n === 14 ? `${text}    // edited` : text));
vscode.workspace.textDocuments = [{ uri: { fsPath: navGeo }, getText: () => editedGeo.join('\n') }];
assert.deepStrictEqual(implementations('main', 4, 14), ['geo 15:9']);
assert.deepStrictEqual(lit('main', 4, 14), ['4:14 Read']);
assert.deepStrictEqual(symbols('sum').filter(s => s.startsWith('sum ')), []);
// Two callees whose lines one edit changed, `sum` and `area`, stay two items, though both show where that edit starts.
const editedRun = fs.readFileSync(navGeo, 'utf8').split('\n').map((text, n) => (n >= 14 && n <= 20 ? `${text} //` : text));
vscode.workspace.textDocuments = [{ uri: { fsPath: navGeo }, getText: () => editedRun.join('\n') }];
assert.deepStrictEqual(callees('main', 3, 5), ['area geo 15:1 [4:24]', 'sum geo 15:9 [4:14]']);
editedRun[14] = '    long sum() const {';
assert.deepStrictEqual(callees('main', 3, 5), ['area geo 15:1 [4:24]', 'sum geo 15:1 [4:14]']);
vscode.workspace.textDocuments = [];
// Two callers whose lines were edited since the checks of two indexes, which read each on the same line number, `low` in
// the test build's and `high`, inserted since, in the program's, stay two items.
const twoDir = `${process.cwd()}/two_reads`;
fs.mkdirSync(`${twoDir}/source`, { recursive: true });
fs.writeFileSync(`${twoDir}/cove.project`, '[project]\nname = "two"\n');
fs.writeFileSync(`${twoDir}/source/main.cove`, 'import geo;\n\nint main() {\n    return geo::one();\n}\n');
fs.writeFileSync(`${twoDir}/source/geo_test.cove`, 'import geo;\n\n[[test]] void ones() {\n    (void)geo::one();\n}\n');
const twoFile = `${twoDir}/source/geo.cove`;
const one = 'int one() {\n    return 1;\n}\n\n';
const low = 'int low() {\n    return one();\n}\n';
const high = 'int high() {\n    return one() + 1;\n}\n\n';
const twoStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
const checkTwo = (text, name, ...options) => {
    fs.writeFileSync(twoFile, text);
    twoStore.update(checkTarget(`${twoDir}/source/${name}.cove`), childProcess.execFileSync(process.env.COVE,
        ['check', ...options, '--index'], { maxBuffer: indexBytes, cwd: twoDir }).toString());
};
checkTwo(one + low, 'main'); // first, as of a use that both hold the later index's is shown
checkTwo(one + low, 'geo_test', '--tests');
checkTwo(one + high + low, 'main');
const twoCallers = text => {
    const document = { languageId: 'cove', uri: { fsPath: twoFile }, getText: () => text };
    vscode.workspace.textDocuments = [document];
    return navigators.calls.provideCallHierarchyIncomingCalls(navigators.calls.prepareCallHierarchy(document,
        { line: 0, character: 4 })).filter(c => c.from.uri.fsPath === twoFile)
        .map(c => `${c.from.name} ${c.fromRanges.map(range => range.start.line + 1).sort()}`).sort();
};
const retyped = text => text.replace(/int (?=low|high)/g, 'long ');
assert.deepStrictEqual(twoCallers(retyped(one + high + low)), ['high 6', 'low 10']);
// One caller, whose two calls the two indexes hold one each of, stays one item, also on another line in each text.
const twice = low.replace('{\n', '{\n    int n = one();\n');
checkTwo(one + twice, 'main');
assert.deepStrictEqual(twoCallers(retyped(one + twice)), ['low 6,7']);
checkTwo(one + high + twice, 'main');
assert.deepStrictEqual(twoCallers(retyped(one + high + twice)), ['high 6', 'low 10,11']);
// An item of an open call hierarchy keeps its index, which later checks replace: its callers are those of that index,
// also when the lines of its function and of a caller were edited before those checks.
vscode.workspace.textDocuments = [];
checkTwo(one + low, 'main');
const opened = navigators.calls.prepareCallHierarchy({ languageId: 'cove', uri: { fsPath: twoFile },
    getText: () => one + low }, { line: 0, character: 4 });
const longer = (one + low).replaceAll('int ', 'long ');
checkTwo(longer, 'main');
checkTwo(longer, 'geo_test', '--tests');
assert.deepStrictEqual(navigators.calls.provideCallHierarchyIncomingCalls(opened)
    .filter(c => c.from.uri.fsPath === twoFile).map(c => `${c.from.name} ${c.fromRanges.map(range => range.start.line + 1)}`), ['low 6']);
vscode.workspace.textDocuments = [];
// What the call hierarchy cannot follow, against a real index of one file: a function's address taken in a body and at
// file scope, its name passed to a macro whose expansion C rejects, each an item that says so, the file's for the one
// outside every function; the calls through a pointer and of a macro, and in a macro's expansion as libclang reads it,
// each an item that says why it is not followed; what a body passes on, an item for the function and how.
const hier = `${process.cwd()}/hier`;
fs.mkdirSync(hier, { recursive: true });
fs.writeFileSync(`${hier}/macros.h`, '#define CALL(f) f(1)\n#define BAD(f) (f)->x\n#define CAT(x, y) x##y\n' +
    'extern int (*hook)(int);\n#define GP hook\nint real(int x);\n#define cb real\n');
fs.writeFileSync(`${hier}/calls.cove`, ['import c "macros.h";\n// CALL, BAD and CAT are macros.h\'s.',
    'static int\ntwice(int x) {\n    return 2 * x;\n}\n',
    'int (*g)(int) = twice;\n', 'int main() {\n    int (*fp)(int) = &twice;\n    int n = twice(1);\n\n' +
    '    n = n + fp(1) + CALL(fp) + CALL(twice) + BAD(twice);\n\n    return n + g(0);\n}\n',
    '// CAT pastes its arguments.\n\nint odd(void) {\n    return CAT(a, b).x;\n}\n',
    '// GP is macros.h\'s, the pointer `hook`, and cb the function `real`.\n\nint via(void) {\n' +
    '    return GP(3) + cb(4) + real(5);\n}\n', 'int keep(void) {\n    int (*p)(int) = cb;\n\n    return p(1);\n}\n']
    .join('\n'));
const hierFile = `${hier}/calls.cove`;
const hierStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
hierStore.update(checkTarget(hierFile), childProcess.execFileSync(process.env.COVE, ['check', '--index', 'calls.cove'],
    { maxBuffer: indexBytes, cwd: hier, stdio: ['pipe', 'pipe', 'ignore'] }).toString());
const hierAt = (line, column) => [{ uri: { fsPath: hierFile }, getText: () => fs.readFileSync(hierFile, 'utf8') },
    { line: line - 1, character: column - 1 }];
const hierItem = navigators.calls.prepareCallHierarchy(...hierAt(4, 1));
const ranged = ranges => ranges.map(r => `${r.start.line + 1}:${r.start.character + 1}`).join(', ');
assert.deepStrictEqual(navigators.calls.provideCallHierarchyIncomingCalls(hierItem)
    .map(c => `${c.from.name} ${c.from.detail} [${ranged(c.fromRanges)}]`).sort(), [
    'calls.cove file scope: takes its address: calls through that pointer are not followed [8:17]',
    'main int (void) [12:13, 14:37]',
    'main passes it to a macro: what the expansion does with it is not followed [14:50]',
    'main takes its address: calls through that pointer are not followed [11:23]']);
assert.deepStrictEqual(navigators.calls.provideCallHierarchyOutgoingCalls(navigators.calls.prepareCallHierarchy(
    ...hierAt(10, 5))).map(c => `${c.to.name} ${c.to.detail} [${ranged(c.fromRanges)}]`).sort(), [
    'BAD a macro: the calls in its expansion are not followed [14:46]',
    'CALL a macro: the calls in its expansion are not followed [14:21, 14:32]',
    'fp calls through this pointer: the functions it points to are not followed [14:13, 14:26]',
    'g calls through this pointer: the functions it points to are not followed [16:16]',
    'twice int (int) [12:13, 14:37]',
    'twice passes it to a macro: what the expansion does with it is not followed [14:50]',
    'twice takes its address: calls through that pointer are not followed [11:23]']);
// An object-like macro whose value can be called is called through, as a pointer is; a call of one whose value
// designates a function is a call of that function, whose incoming calls it is among, and which the hierarchy starts
// from there; a read of such a macro takes the function's address.
const viaCalls = navigators.calls.provideCallHierarchyOutgoingCalls(navigators.calls.prepareCallHierarchy(
    ...hierAt(27, 5)));
assert.deepStrictEqual(viaCalls.map(c => `${c.to.name} ${c.to.detail} [${ranged(c.fromRanges)}]`), [
    'GP calls through this pointer: the functions it points to are not followed [28:12]',
    'real int (int) [28:20, 28:28]']);
assert.deepStrictEqual(navigators.calls.provideCallHierarchyIncomingCalls(viaCalls[1].to)
    .map(c => `${c.from.name} ${c.from.detail} [${ranged(c.fromRanges)}]`), ['via int (void) [28:28, 28:20]',
    'keep takes its address: calls through that pointer are not followed [32:21]']);
assert.deepStrictEqual(navigators.calls.provideCallHierarchyOutgoingCalls(navigators.calls.prepareCallHierarchy(
    ...hierAt(31, 5))).map(c => `${c.to.name} ${c.to.detail} [${ranged(c.fromRanges)}]`), [
    'real takes its address: calls through that pointer are not followed [32:21]',
    'p calls through this pointer: the functions it points to are not followed [34:12]']);
assert.strictEqual(navigators.calls.prepareCallHierarchy(...hierAt(28, 20)).name, 'real');
// The calls Cove makes where no name is written, against a real index: the call hierarchy follows them, each with a
// detail that says so, a call on a `T` or a `K` through its trait's function, incoming calls kept to the file's; no
// name feature acts on their places, so hover and definition there give what a record there gives, none at an
// operator, and rename and highlights leave them out, while references list them.
const madeDir = `${process.cwd()}/made`;
fs.mkdirSync(`${madeDir}/source`, { recursive: true });
fs.writeFileSync(`${madeDir}/cove.project`, '[project]\nname = "made"\n');
const madeFile = `${madeDir}/source/main.cove`;
fs.writeFileSync(madeFile, `import std::string { Str, String };
import std::map { Map };
import std::slice { Slice };
import std::ops;
import std::hash;

struct Money {
    int cents;
}

impl ops::Eq for Money {
    bool equals(const Money *other) const {
        return self.cents == other.cents;
    }
}

impl ops::Ord for Money {
    int compare(const Money *other) const {
        return self.cents - other.cents;
    }
}

impl ops::Add for Money {
    Money add(const Money *other) const {
        return (Money){ self.cents + other.cents };
    }
}

size_t count(Str s) {
    return s.len;
}

bool has<K: hash::Hash + ops::Eq + ops::Key<Str>>(const Map<K, int> *m, const K *k) {
    return m.get(*k) != nullptr;
}

int same<T: ops::Eq>(const T *a, const T *b) {
    return *a == *b;
}

int strings(const String *name) {
    size_t n = count(*name);
    int eq = *name == "x";
    Map<String, int> m = {};
    const int *got = m.get(*name);

    return (int)n + eq + (got != nullptr) + has(&m, name);
}

int slices() {
    int a[3] = { 1, 2, 3 };
    Slice<int> s = a;
    Slice<int> part = s[1:2];
    Slice<int> rest = s[1:];

    return s[0] + (int)part.len + (int)rest.len;
}

int money() {
    Money x = { 1 };
    Money y = x + x;

    return (x == y) + (x < y) + x.equals(&y) + same(&x, &y);
}

int main() {
    String name = {};

    return strings(&name) + slices() + money();
}
`);
const madeStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
madeStore.update(checkTarget(madeFile), childProcess.execFileSync(process.env.COVE, ['check', '--index'],
    { maxBuffer: indexBytes, cwd: madeDir }).toString());
const madeAt = (line, column) => [{ uri: { fsPath: madeFile }, getText: () => fs.readFileSync(madeFile, 'utf8') },
    { line: line - 1, character: column - 1 }];
const MADE = 'calls where no name is written: an operator, a subscript or a conversion';
const madeIn = (line, column) => navigators.calls.provideCallHierarchyIncomingCalls(
    navigators.calls.prepareCallHierarchy(...madeAt(line, column))).filter(c => c.from.uri.fsPath === madeFile)
    .map(c => `${calls(c.from)} [${c.fromRanges.map(r => navPlace(c.from.uri, r)).join(', ')}] ${c.from.detail}`).sort();
const madeOut = (line, column) => navigators.calls.provideCallHierarchyOutgoingCalls(
    navigators.calls.prepareCallHierarchy(...madeAt(line, column))).map(c => `${c.to.name} [${ranged(c.fromRanges)}]`)
    .sort();
assert.deepStrictEqual(madeIn(24, 11), [`money main 59:5 [main 61:17] ${MADE}`]);
assert.deepStrictEqual(madeIn(18, 9), [`money main 59:5 [main 63:26] ${MADE}`]);
assert.deepStrictEqual(madeIn(12, 10), [`money main 59:5 [main 63:15] ${MADE}`, 'money main 59:5 [main 63:35] int (void)',
    "same main 37:5 [main 38:15] calls through trait 'Eq', which may call another impl"]);
assert.deepStrictEqual(madeOut(41, 5), ['as_str [42:21, 43:20]', 'count [42:16]', 'equals [43:20]', 'get [45:24]',
    'has [47:45]', 'key [45:27]']);
assert.deepStrictEqual(madeOut(50, 5), ['at [56:13]', 'slice [53:24]', 'slice_from [54:24]']);
assert.deepStrictEqual(madeOut(59, 5), ['add [61:17]', 'compare [63:26]', 'equals [63:15]', 'equals [63:35]',
    'same [63:48]']);
assert.deepStrictEqual(madeOut(33, 6), ['get [34:14]', 'key [34:17]']);
assert.deepStrictEqual(madeOut(37, 5), ['equals [38:15]']);
// At an operator no record stands; at the `(` of `count(*name)` and the `[` of `s[0]` the name before ends, as a
// position just after a name is on it, so hover and definition give `count`'s and `s`'s.
const madeTo = (line, column) => {
    const location = definer.provideDefinition(...madeAt(line, column));
    return location && navPlace(location.uri, location.range);
};
const operators = [[63, 15], [61, 17], [43, 20]];
assert.deepStrictEqual(operators.map(at => [hoverer.provideHover(...madeAt(...at)), madeTo(...at)]),
    operators.map(() => [null, null]));
assert.deepStrictEqual([madeTo(42, 21), madeTo(56, 13)], ['main 29:8', 'main 52:16']);
assert.strictEqual(navigators.calls.prepareCallHierarchy(...madeAt(63, 15)), null);
assert.deepStrictEqual(referencer.provideReferences(...madeAt(12, 10), { includeDeclaration: false })
    .filter(l => l.uri.fsPath === madeFile).map(l => navPlace(l.uri, l.range)).sort(),
    ['main 38:15', 'main 43:20', 'main 63:15', 'main 63:35']);
assert.deepStrictEqual(navigators.highlights.provideDocumentHighlights(...madeAt(12, 10))
    .map(h => `${h.range.start.line + 1}:${h.range.start.character + 1}`).sort(), ['12:10', '63:35']);
const { renameEdits } = require(`${process.env.EXT}/rename.js`);
const madeIndexes = require(`${process.env.EXT}/index.js`);
assert.deepStrictEqual(renameEdits([...madeIndexes.indexes.values()], madeIndexes.recordAt(...madeAt(12, 10)), 'equals',
    checkTarget(madeFile)).map(e => `${e.from.line + 1}:${e.from.character + 1}`).sort(), ['12:10', '63:35']);
// Hover shows a declaration's lines from its first to its signature's last, `static int` above the name included;
// a function-like macro's call its type, or why Cove cannot tell it.
const hierHover = (line, column) => hoverer.provideHover(...hierAt(line, column)).contents.value;
assert.ok(hierHover(12, 13).startsWith('\n```cove\nstatic int\ntwice(int x)\n```'), hierHover(12, 13));
assert.ok(hierHover(14, 21).endsWith('Type of this call: `int`'), hierHover(14, 21));
assert.ok(hierHover(22, 12).endsWith("Cove cannot tell this call's type: libclang reports " +
    '"use of undeclared identifier \'ab\'" for this call of \'CAT\' with stand-ins for its arguments'), hierHover(22, 12));
// A call of an object-like macro whose value can be called, a pointer or a function, has the call's type, as a
// function-like macro's call has; any other use of it, as a read, its value's type.
assert.ok(hierHover(28, 12).endsWith('\n\nType of this call: `int`'), hierHover(28, 12));
assert.ok(hierHover(28, 20).endsWith('\n\nType of this call: `int`'), hierHover(28, 20));
assert.ok(hierHover(32, 21).endsWith('\n\nType: `int (int)`'), hierHover(32, 21));
// Go to Type Definition by a declaration's type line, through a typedef's name, for a macro's call by its type and
// from `self`, of an impl on a pointer to a typedef, to the typedef the impl's head names, as from `b`; Go to
// Implementation on a struct finds the impl on a typedef of a pointer to it, and on a function used before its
// definition, the definition.
const types = `${process.cwd()}/types`;
fs.mkdirSync(types, { recursive: true });
fs.writeFileSync(`${types}/same.h`, '#define SAME(x) (x)\n');
fs.writeFileSync(`${types}/box.cove`, ['import c "same.h";\ntypedef struct box box_t;\n', 'struct box {\n    int w;\n}\n',
    'impl box_t * {\n    int width() const {\n        return (*self)->w;\n    }\n}\n', '// area is defined after main.\n',
    'int main() {\n    box_t b = { 1 };\n\n    return area(b.w) - 1;\n}\n', 'int area(int s) {\n    return s * s;\n}\n',
    '\n\nint width_of(box_t b) {\n    return SAME(b).w;\n}\n'].join('\n'));
const boxFile = `${types}/box.cove`;
require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] }).update(checkTarget(boxFile),
    childProcess.execFileSync(process.env.COVE, ['check', '--index', 'box.cove'],
        { maxBuffer: indexBytes, cwd: types }).toString());
const boxAt = (line, column) => [{ uri: { fsPath: boxFile }, getText: () => fs.readFileSync(boxFile, 'utf8') },
    { line: line - 1, character: column - 1 }];
const at1 = location => location && `${location.range.start.line + 1}:${location.range.start.character + 1}`;
assert.deepStrictEqual([at1(navigators.typeDefinition.provideTypeDefinition(...boxAt(17, 11))),
    at1(navigators.typeDefinition.provideTypeDefinition(...boxAt(17, 5))),
    at1(navigators.typeDefinition.provideTypeDefinition(...boxAt(29, 12))),
    at1(navigators.typeDefinition.provideTypeDefinition(...boxAt(10, 18)))], ['2:20', '4:8', '4:8', '2:20']);
// A C declaration's own doc comment and uses are told apart from those of others at its place alike: `both` and `extra`
// are arguments of `PAIRS`, whose name is their place and whose comment is not theirs, and `len` stands in it; the
// header's one call of `TWO` declares `one` and `two`. The type of a member is found from its use.
const listed = `${process.cwd()}/listed`;
fs.mkdirSync(listed, { recursive: true });
fs.writeFileSync(`${listed}/made.h`, 'struct part { int id; };\n/** Two members, and more. */\n' +
    '#define PAIRS(a, b) struct { int len; struct part a; char bytes[4]; int b; }\n' +
    '#define TWO struct first { int one; }; struct second { int two; };\nTWO\n');
const listedFile = `${listed}/main.cove`;
const listedLines = ['import c "made.h";', '', 'int main() {', '    PAIRS(both, extra) p = {};', '    struct first f = {};',
    '    struct second s = {};', '    return p.len + p.both.id + p.extra + f.one + s.two;', '}', ''];
fs.writeFileSync(listedFile, listedLines.join('\n'));
const listedStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
listedStore.update(checkTarget(listedFile), childProcess.execFileSync(process.env.COVE, ['check', '--index', 'main.cove'],
    { maxBuffer: indexBytes, cwd: listed }).toString());
const listedOf = (line, text) => [{ uri: { fsPath: listedFile }, getText: () => listedLines.join('\n'),
    lineAt: n => ({ text: listedLines[n] }) }, { line, character: listedLines[line].indexOf(text) + text.length - 1 }];
const listedDocs = (line, text) => hoverer.provideHover(...listedOf(line, text)).contents.plain;
assert.deepStrictEqual([[3, 'PAIRS'], [6, 'p.len'], [6, 'p.both'], [6, 'p.extra']].map(at => listedDocs(...at)),
    [['Two members, and more.'], undefined, undefined, undefined]);
const listedRefs = (line, text) => referencer.provideReferences(...listedOf(line, text), { includeDeclaration: true })
    .map(l => `${l.range.start.line}:${l.range.start.character}`);
assert.deepStrictEqual([[3, 'PAIRS'], [6, 'p.both'], [6, 'p.extra'], [6, 'f.one']].map(at => listedRefs(...at)),
    [['3:4'], ['6:21'], ['6:33'], ['6:43']]);
const listedType = navigators.typeDefinition.provideTypeDefinition(...listedOf(6, 'p.both'));
assert.deepStrictEqual([path.basename(listedType.uri.fsPath), listedType.range.start.line], ['made.h', 0]);
assert.deepStrictEqual([boxAt(4, 8), boxAt(17, 5), boxAt(19, 12)].map(at => navigators.implementation
    .provideImplementation(...at).map(at1)), [['8:1'], ['8:1'], ['22:5']]);
// Every declaration of std has a doc comment, a `doc` line of the index, which hover shows: each `top` record, field and
// method of a std file, in the index of a project that imports every std module.
const everything = `${process.cwd()}/everything`;
fs.mkdirSync(`${everything}/source`, { recursive: true });
fs.writeFileSync(`${everything}/cove.project`, '[project]\nname = "everything"\n');
// A program that imports std::text::simdutf needs the library, so where cove reports that pkg-config cannot give
// simdutf as std::text::simdutf::raw's import line requires it, the binding's modules are left out, as tests/run.sh
// reports with its SKIP line. Its stderr decides, not its status, so that any other failure still fails below.
const simdutfProbe = `${process.cwd()}/simdutf_probe.cove`;
fs.writeFileSync(simdutfProbe, 'import std::text::simdutf::raw;\n\nint main() {\n    return 0;\n}\n');
const simdutf = !childProcess.spawnSync(process.env.COVE, ['check', simdutfProbe]).stderr.toString()
    .includes("cannot get the flags of package 'simdutf'");
const stdModules = fs.readdirSync(path.resolve(process.env.EXT, '../../lib/std'), { recursive: true })
    .filter(name => name.endsWith('.cove') && !/\.\w+\.cove$/.test(name))
    .map(name => `std::${name.slice(0, -'.cove'.length).split(path.sep).join('::')}`)
    .filter(m => simdutf || !m.startsWith('std::text::simdutf'));
fs.writeFileSync(`${everything}/source/main.cove`, `${stdModules.map((m, n) => `import ${m} as m${n};\n`).join('')}\n` +
    'int main() {\n    if (false) {\n        __builtin_trap();\n    }\n\n    return 0;\n}\n');
const all = parseIndex(everything, childProcess.execFileSync(process.env.COVE, ['check', '--index'],
    { maxBuffer: indexBytes, cwd: everything }).toString());
// A function of a trait impl needs none when it adds nothing to its trait function's, which hover shows for it.
const implementing = new Set(all.implements.map(([impl]) => placeKey(impl)));
const undocumented = [...all].filter(([file]) => !file.startsWith(everything)).flatMap(([file, entry]) => entry.records
    .filter(r => r.role === 'top' || (r.role === 'decl' && (r.kind === 'property' || r.kind === 'method')))
    .filter(r => ![all.docs, implementing].some(keys => keys.has(placeKey({ file, line: r.line, character: r.start }))))
    .map(r => `${file}:${r.line + 1}`));
assert.deepStrictEqual([...new Set(undocumented)], []);
// Every clang builtin that a std file calls has its own text in the compiler's table (WORDS): one it lacks has the text
// that every such builtin shares, which the program above gives `__builtin_trap`.
const sharedBuiltin = all.wordDocs.get('__builtin_trap');
const undescribed = [...all].filter(([file]) => !file.startsWith(everything)).flatMap(([file, entry]) => entry.words
    .filter(w => all.wordDocs.get(w.key) === sharedBuiltin).map(w => `${file}:${w.line + 1}: ${w.key}`));
assert.ok(sharedBuiltin?.includes('only the C compiler knows'));
assert.deepStrictEqual([...new Set(undescribed)], []);
// Every C name that std::libc's topics pass on has Cove's text, a doc statement's comment (its `cdoc` line) in a
// topic's file, or in a std::posix module's for a name that is not C23's and that a std::posix header declares too, as
// `pid_t`: each name of the topics' export lines but the keywords and the internal names, those starting with `_` other
// than C23's five and its Annex H `_FloatN` types, glibc's `_tolower` and `_toupper` and POSIX's `_POSIX` minimum
// values; each tag they pass on, at its place; and each member of their structures and unions that a topic documents,
// which a check of a probe that dots a pointer to each of their types and tags lists, `_` members apart. The topics'
// files are those of the index's `std::libc::` modules. The probes load std::posix's modules too, and fail on any
// diagnostic, so a name documented in both fails them. A `cdoc` line's key is the name in its name space of C (C23
// 6.2.3): a tag's after its keyword, `struct tm`, a member's after its struct's or union's, `struct tm.tm_year`, which
// the member's container gives, any other name bare.
const libcProbe = `${process.cwd()}/libcprobe`;
fs.mkdirSync(`${libcProbe}/source`, { recursive: true });
fs.writeFileSync(`${libcProbe}/cove.project`, '[project]\nname = "libcprobe"\n');
const libcMain = `${libcProbe}/source/main.cove`;
// Each module of lib/std/posix, target files apart, with the header of its one `import c` line, so that a new module
// there is checked below without a change here.
const posixDir = path.resolve(process.env.EXT, '../../lib/std/posix');
const posixHeaders = Object.fromEntries(fs.readdirSync(posixDir).filter(name => /^[^.]+\.cove$/.test(name))
    .map(name => [name.slice(0, -'.cove'.length), [...fs.readFileSync(`${posixDir}/${name}`, 'utf8')
        .matchAll(/^import c "([^"]+)";$/gm)].map(([, header]) => header)])
    .map(([name, headers]) => (assert.strictEqual(headers.length, 1, name), [name, headers[0]])));
const libcImports = ['libc', ...Object.keys(posixHeaders).map(name => `posix::${name}`)]
    .map(name => `import std::${name};\n`).join('');
// A probe's index, checked with `flags`, with its text and its diagnostics, once its check reports no diagnostic but
// those `expected` matches, so that a probe that cove cannot read in full fails here instead of dropping what it checks.
const probeIndex = (expected, flags = []) => {
    const run = childProcess.spawnSync(process.env.COVE, ['check', '--index', '--no-warn-missing-docs', ...flags],
        { maxBuffer: indexBytes, cwd: libcProbe });
    assert.deepStrictEqual(run.stderr.toString().split('\n').filter(line => /^\S/.test(line) &&
        !expected?.test(line)), []);
    return Object.assign(parseIndex(libcProbe, run.stdout.toString()),
        { text: run.stdout.toString(), errors: run.stderr.toString() });
};
const underscored = new Set(['_Exit', '_IOFBF', '_IOLBF', '_IONBF', '_PRINTF_NAN_LEN_MAX', '_tolower', '_toupper']);
const libcInScope = (index, name) => (!name.startsWith('_') || underscored.has(name) || /^_Float\d+x?$/.test(name) ||
    /^_POSIX2?_/.test(name) && !name.endsWith('_SOURCE')) && !index.keywords.includes(name);
const filesOf = (index, prefix) => new Set([...index.modules].filter(([, name]) => name.startsWith(prefix))
    .map(([file]) => file));
const libcOf = (index, map) => [...map].filter(([file]) => filesOf(index, 'std::libc::').has(file))
    .flatMap(([, entries]) => entries).filter(e => libcInScope(index, e.name));
fs.writeFileSync(libcMain, libcImports);
const probed = probeIndex();
const probeTypes = [...new Set([...libcOf(probed, probed.exports).filter(e => e.kind === 'type').map(e => e.name),
    ...libcOf(probed, probed.tags).map(e => `${e.keyword} ${e.name}`)])];
fs.writeFileSync(libcMain, `${libcImports}\nvoid probe(${probeTypes.map((type, n) =>
    `${type} *p${n}`).join(', ')}) {\n${probeTypes.map((_, n) => `    p${n}.zz;\n`).join('')}}\n`);
// Each dot reports that its type has no member `zz` or is no structure.
const libc = probeIndex(new RegExp("^source/main\\.cove:\\d+:\\d+: error: ('[^']*' has no member named 'zz'|" +
    "'\\.zz' needs a struct or union, )"));
const libcFiles = filesOf(libc, 'std::libc::');
const posixDocFiles = filesOf(libc, 'std::posix::');
const docsIn = files => new Set([...libc.cdocs].filter(([, at]) => files.has(at.file)).map(([key]) => key));
const [libcDocs, posixDocs] = [docsIn(libcFiles), docsIn(posixDocFiles)];
const libcNames = new Set([...libcDocs, ...posixDocs].map(key => key.split('\t')[1]));
const posixNames = new Set([...posixDocs].map(key => key.split('\t')[1]));
const tagKey = tag => `${tag.keyword} ${tag.name}`;
const libcExports = libcOf(libc, libc.exports);
const libcTags = libcOf(libc, libc.tags);
assert.strictEqual(libc.dots.get(libcMain)?.length, probeTypes.length);
const posixTypes = new Set([...libc.dots.get(libcMain)].sort((a, b) => a.line - b.line)
    .filter((_, n) => posixNames.has(probeTypes[n])).map(dot => dot.type));
const libcMembers = [...libc.members].filter(([type]) => !posixTypes.has(type))
    .flatMap(([, members]) => members).filter(m => !m.name.startsWith('_'));
assert.ok(libcExports.length && libcTags.length && libcMembers.length && posixTypes.size);
// The names whose text std::posix holds are those the user moved there, which no C23 name is among.
assert.deepStrictEqual([...new Set([...libcExports.map(e => e.name), ...libcTags.map(tagKey)]
    .filter(key => posixNames.has(key)))].sort(), ['WCONTINUED', 'WEXITED', 'WEXITSTATUS', 'WIFCONTINUED', 'WIFEXITED',
    'WIFSIGNALED', 'WIFSTOPPED', 'WNOHANG', 'WNOWAIT', 'WSTOPPED', 'WSTOPSIG', 'WTERMSIG', 'WUNTRACED',
    'dev_t', 'gid_t', 'ino_t', 'mode_t', 'nlink_t', 'off_t', 'pid_t',
    'pthread_attr_t', 'pthread_barrier_t', 'pthread_barrierattr_t', 'pthread_cond_t', 'pthread_condattr_t',
    'pthread_key_t', 'pthread_mutex_t', 'pthread_mutexattr_t', 'pthread_once_t', 'pthread_rwlock_t',
    'pthread_rwlockattr_t', 'pthread_spinlock_t', 'pthread_t', 'sigset_t', 'ssize_t', 'struct sigevent', 'uid_t',
    'union pthread_attr_t']);
assert.deepStrictEqual([...new Set(libcExports.map(e => e.name).filter(name => !libcNames.has(name)))].sort(), []);
assert.deepStrictEqual([...new Set(libcTags.filter(e => ![libcDocs, posixDocs].some(docs =>
    docs.has(`${placeKey(e)}\t${tagKey(e)}`))).map(tagKey))].sort(), []);
assert.deepStrictEqual([...new Set(libcMembers.filter(m => !libcDocs.has(`${placeKey(m)}\t${m.container}.${m.name}`))
    .map(m => `${m.file}:${m.line + 1} ${m.name}`))].sort(), []);
// The sample arguments of each family of std::libc's function-like macros, by its parameter count, over the locals of
// the label probe below; a third item, `'statement'`, marks a family whose calls are statements, `do … while (0)`,
// which the index types `void` and Cove reports where a value is needed, as in the probe's `typeof`.
const libcMacroCalls = [
    [/^assert::assert$/, { 1: 'c' }],
    [/^ctype::/, { 1: 'c', 2: 'c, locale' }],
    [/^math::/, { 1: 'x', 2: 'x, x' }],
    [/^stddef::offsetof$/, { 2: 'struct tm, tm_year' }],
    [/^stddef::unreachable$/, { 0: '' }],
    [/^stdint::/, { 1: '1' }],
    [/^stdlib::FD_ZERO$/, { 1: '&set' }, 'statement'],
    [/^stdlib::FD_/, { 2: 'c, &set' }],
    [/^stdlib::(alloca|htobe|htole|be|le)/, { 1: 'c' }],
    [/^varargs::va_(start|end)$/, { 1: 'ap', '1...': 'ap' }],
    [/^varargs::va_arg$/, { 2: 'ap, int' }],
    [/^varargs::va_copy$/, { 2: 'ap, ap' }],
];
// Each documented function's and function-like macro's `Returns:` labels, one per name in order, as docs/conventions.md
// asks of a family, name the type it returns, `void` only beside a label of another name, and no label means no value:
// a probe that imports `imports` takes the address of each function, and the `typeof` of a call of each macro with its
// family's sample arguments from `macroCalls`, over `locals`, among the names that a doc statement of `files`
// documents, and declares a pointer to each label's type, or to `void`, and the probe's index, checked with `flags`,
// gives the two the same type; `index`'s `cdocentry` lines give each name's shape and module. A label that names a
// parameter, as `va_arg`'s `type`, stands for that parameter's sample argument. Each name's shape is its `cdocentry`
// line's: a parameter count, and a result count for a function only. A function's address has the type of its result,
// then its parameter list in parentheses, then ` *`.
const resultOf = type => {
    const signature = type.slice(0, -' *'.length);

    for (let at = signature.length - 1, depth = 0; at >= 0; at--) {
        depth += signature[at] === ')' ? 1 : signature[at] === '(' ? -1 : 0;

        if (depth === 0) {
            return signature.slice(0, at).trimEnd();
        }
    }
};
const topicLines = new Map();
const topicLine = (file, line) => (topicLines.get(file) ??
    topicLines.set(file, fs.readFileSync(file, 'utf8').split('\n')).get(file))[line - 1];
const checkLabels = (index, files, imports, macroCalls, locals, flags = []) => {
    const shapes = new Map(rowsOf(index.text).map(line => line.split('\t')).filter(f => f[0] === 'cdocentry')
        .map(f => [topicLine(f[1], f[2]).substr(f[3] - 1, f[4]),
            { module: index.modules.get(path.resolve(libcProbe, f[1])), parameters: f[5], results: f[6] }]));
    const statements = file => fs.readFileSync(file, 'utf8')
        .matchAll(/\/\*\*((?:(?!\*\/)[^])*)\*\/\s*\[\[doc\(([^)]*)\)(?:, optional)?\]\];/g);
    const calls = [...files].flatMap(file => [...statements(file)].flatMap(([, doc, list]) => {
        const labels = [...(doc.match(/Returns:\s*\* - ((?:`[^`]*`(?:, )?)+):/)?.[1] ?? '').matchAll(/`([^`]*)`/g)]
            .map(([, label]) => label);
        const parameters = [...(doc.split('Parameters:')[1]?.split(/\n\s*\*\s*\n/)[0] ?? '')
            .matchAll(/- `([^`]*)`:/g)].map(([, parameter]) => parameter);
        const names = list.split(',').map(name => name.trim());
        const fits = labels.length === 0 || labels.length === names.length && labels.some(label => label !== 'void');
        return names.map((name, n) => ({ name, label: labels[n] ?? 'void', fits, parameters }));
    })).filter(call => /^\d/.test(shapes.get(call.name)?.parameters ?? ''));
    assert.deepStrictEqual(calls.filter(call => !call.fits).map(call => call.name), []);
    for (const call of calls.filter(call => shapes.get(call.name).results === '-')) {
        const key = `${shapes.get(call.name).module.split('::').pop()}::${call.name}`;
        const [, samples, kind] = macroCalls.find(([pattern]) => pattern.test(key)) ?? [];
        const samplesOf = samples?.[shapes.get(call.name).parameters];
        Object.assign(call, { macro: `${call.name}(${samplesOf ?? '?'})`, statement: kind === 'statement',
            sampled: samplesOf !== undefined });
        const at = call.parameters.indexOf(call.label);
        call.label = at < 0 ? call.label : samplesOf.split(', ')[at];
    }
    assert.deepStrictEqual(calls.filter(call => call.macro && !call.sampled).map(call => call.name), []);
    fs.writeFileSync(libcMain, `${imports}\nvoid probe(int n, ...) {\n${locals.map(local => `    ${local}\n`)
        .join('')}${calls.map((call, n) => `    ${call.macro ? `typeof(${call.macro}) *` : 'auto '}f${n}` +
        `${call.macro ? '' : ` = &${call.name}`};\n    ${call.label} *q${n};\n`).join('')}}\n`);
    const first = imports.split('\n').length + 1 + locals.length;
    const statement = /^source\/main\.cove:\d+:\d+: error: '(\w+)' expands to a statement, which has no value/;
    const probe = probeIndex(statement, flags);
    assert.deepStrictEqual(probe.errors.split('\n').map(line => line.match(statement)?.[1]).filter(Boolean),
        calls.filter(call => call.statement).map(call => call.name));
    const types = new Map(probe.get(libcMain).records.filter(r => r.role === 'decl').map(r => [r.line, r.detail]));
    assert.ok(calls.some(call => call.macro) && calls.some(call => !call.macro));
    // One `decl` record a line: the probe's, each local's, and two for each call.
    assert.strictEqual(types.size, 1 + locals.length + 2 * calls.length);
    // Every call has a type, so a cove that cannot type one fails here.
    assert.deepStrictEqual(calls.filter((call, n) => ['<unknown> *', ''].includes(types.get(first + 2 * n) ?? ''))
        .map(call => call.name), []);
    // A macro call's value is the type of its expansion, an array converted to a pointer to its first element, as C
    // converts it in every use but `sizeof`, `typeof` and `&` (C23 6.3.2.1), as `CMSG_DATA`'s.
    const calledType = (call, type) => (call.macro ? type.slice(0, -' *'.length).replace(/\[\d*\]$/, ' *') :
        resultOf(type));
    assert.deepStrictEqual(calls.filter((call, n) => calledType(call, types.get(first + 2 * n)) !==
        types.get(first + 1 + 2 * n).slice(0, -' *'.length)).map(call => `${call.name}: ${call.label}`), []);
};
checkLabels(libc, libcFiles, libcImports, libcMacroCalls,
    ['int c = 0;', 'double x = 0;', 'locale_t locale = nullptr;', 'fd_set set = {};', 'va_list ap;']);
// The sample arguments of each family of std::posix's function-like macros, as `libcMacroCalls` gives std::libc's.
const posixMacroCalls = [
    [/^signal::sigmask$/, { 1: 'c' }],
    [/^stat::S_IS/, { 1: 'c' }],
    [/^stat::S_TYPEIS/, { 1: '&info' }],
    [/^unistd::TEMP_FAILURE_RETRY$/, { 1: 'c' }],
    [/^wait::W/, { 1: 'c', 2: 'c, c' }],
    [/^dirent::IFTODT$/, { 1: 'info.st_mode' }],
    [/^dirent::DTTOIF$/, { 1: 'c' }],
    [/^socket::CMSG_(ALIGN|LEN|SPACE)$/, { 1: 'c' }],
    [/^socket::CMSG_DATA$/, { 1: 'cmsg' }],
    [/^socket::CMSG_FIRSTHDR$/, { 1: '&message' }],
    [/^socket::CMSG_NXTHDR$/, { 2: '&message, cmsg' }],
    [/^in::IN6_/, { 1: '&a6', 2: '&a6, &a6' }],
    [/^in::IN_/, { 1: 'c' }],
    [/^in::(GROUP_FILTER|IP_MSFILTER)_SIZE$/, { 1: 'c' }],
];
// Every C name that std::posix's modules pass on from their own header has Cove's text, from a std::posix module or a
// std::libc topic, and none is documented twice when a program loads both: the names, tags and members that a module
// of the source root holding the header's `import c` and `export c` lines passes on, as strict visibility keeps them to
// the header and its private files; of the names starting with `_`, POSIX's families and `_exit` and `_Fork`; not the
// kernel's register layouts of `bits/sigcontext.h`. Checked under Cove's default flags and under `-D_GNU_SOURCE`, which
// declares what their `optional` statements name, the architectures' own names apart, and there the `Returns:` labels.
for (const [name, header] of Object.entries(posixHeaders)) {
    fs.writeFileSync(`${libcProbe}/source/h${name}.cove`, `import c "${header}";\n\nexport c "${header}";\n`);
}
const posixImports = ['import std::libc;', ...Object.keys(posixHeaders).flatMap(name =>
    [`import std::posix::${name};`, `import h${name};`])].join('\n') + '\n';
const posixInScope = name => (!name.startsWith('_') || /^_(SC|CS|PC|POSIX|XOPEN|XBS5|LFS)/.test(name) ||
    ['_exit', '_Fork'].includes(name)) && !/^(FP_XSTATE_MAGIC|sigcontext)/.test(name);
const documentingFiles = index => new Set([...index.modules].filter(([, name]) => /^std::(libc|posix)::/.test(name))
    .map(([file]) => file));
const headerProbes = map => [...map].filter(([file]) => file.startsWith(`${libcProbe}/source/h`))
    .flatMap(([, entries]) => entries).filter(e => posixInScope(e.name));
for (const flags of [[], ['--cflag', '-D_GNU_SOURCE']]) {
    fs.writeFileSync(libcMain, posixImports);
    const plain = probeIndex(undefined, flags);
    const types = [...new Set([...headerProbes(plain.exports).filter(e => e.kind === 'type').map(e => e.name),
        ...headerProbes(plain.tags).map(e => `${e.keyword} ${e.name}`)])];
    fs.writeFileSync(libcMain, `${posixImports}\nvoid probe(${types.map((type, n) => `${type} *p${n}`).join(', ')}) ` +
        `{\n${types.map((_, n) => `    p${n}.zz;\n`).join('')}}\n`);
    // Each dot reports that its type has no member `zz` or is no structure, or that it is incomplete, as `DIR` is.
    const posix = probeIndex(new RegExp("^source/main\\.cove:\\d+:\\d+: error: ('[^']*' has no member named 'zz'|" +
        "'\\.zz' needs a struct or union, |'[^']*' is incomplete here:)"), flags);
    const files = documentingFiles(posix);
    const docs = new Set([...posix.cdocs].filter(([, at]) => files.has(at.file)).map(([key]) => key));
    const names = new Set([...docs].map(key => key.split('\t')[1]));
    const members = [...posix.members.values()].flat().filter(m => !m.name.startsWith('_'));
    assert.ok(headerProbes(posix.exports).length && headerProbes(posix.tags).length && members.length);
    assert.strictEqual(posix.dots.get(libcMain)?.length, types.length);
    assert.deepStrictEqual([...new Set(headerProbes(posix.exports).map(e => e.name).filter(name => !names.has(name)))]
        .sort(), []);
    assert.deepStrictEqual([...new Set(headerProbes(posix.tags).filter(e => !docs.has(`${placeKey(e)}\t${tagKey(e)}`))
        .map(tagKey))].sort(), []);
    assert.deepStrictEqual([...new Set(members.filter(m => !docs.has(`${placeKey(m)}\t${m.container}.${m.name}`))
        .map(m => `${m.file}:${m.line + 1} ${m.name}`))].sort(), []);

    if (flags.length) {
        const posixFiles = new Set([...files].filter(file => /^std::posix::/.test(posix.modules.get(file))));
        checkLabels(posix, posixFiles, posixImports, posixMacroCalls, ['int c = 0;', 'struct stat info = {};',
            'struct msghdr message = {};', 'struct cmsghdr *cmsg = nullptr;', 'struct in6_addr a6 = {};'], flags);
    }
}
// Hover on each of `keys` in a project whose one file holds `lines` shows the first sentence of its Cove text, a doc
// statement's comment in a std::libc topic or a std::posix module, which its `cdoc` line's key finds; hover is on the
// key's last word, `tm` of `struct tm` and `st_mtim` of `struct stat.st_mtim`. Returns each key's hover text.
const checkHovers = (project, lines, keys) => {
    const dir = `${process.cwd()}/${project}`;
    const file = `${dir}/source/main.cove`;
    fs.mkdirSync(`${dir}/source`, { recursive: true });
    fs.writeFileSync(`${dir}/cove.project`, `[project]\nname = "${project}"\n`);
    fs.writeFileSync(file, lines.join('\n'));
    const text = childProcess.execFileSync(process.env.COVE, ['check', '--index'], { maxBuffer: indexBytes, cwd: dir })
        .toString();
    require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] }).update(checkTarget(file), text);
    const index = parseIndex(dir, text);
    const files = documentingFiles(index);
    const document = { uri: { fsPath: file }, getText: () => lines.join('\n'), lineAt: n => ({ text: lines[n] }) };
    const hovers = new Map();

    for (const key of keys) {
        const name = key.split(/[ .]/).pop();
        const line = lines.findIndex(text => new RegExp(`\\b${name}\\b`).test(text));
        const hover = hoverer.provideHover(document, { line, character: lines[line].search(`\\b${name}\\b`) + 1 })
            .contents.value;
        const [, at] = [...index.cdocs].find(([cdoc, doc]) => cdoc.endsWith(`\t${key}`) && files.has(doc.file)) ??
            assert.fail(`${key} has no Cove text`);
        const sentence = docOf(fs.readFileSync(at.file, 'utf8').split('\n'), at).match(/^[^]*?\.(?=\s|$)/)[0]
            .replace(/\s+/g, ' ');
        assert.ok(hover.replace(/\s+/g, ' ').includes(sentence), `${name}: ${hover}`);
        hovers.set(key, hover);
    }
    return hovers;
};
const libcHovers = checkHovers('libchover', ['import std::libc;', '', 'int main() {', '    char buffer[8];', '    struct tm when = {};',
    '    FILE *out = stdout;', '    size_t n = sizeof buffer;', '', '    memcpy(buffer, "1234567", n);',
    '    printf("%" PRId64 " %d\\n", (int64_t)n, INT_MAX);',
    '    return EDOM + ENOENT + when.tm_year + (out == nullptr ? 1 : 0);', '}', ''],
    ['memcpy', 'printf', 'size_t', 'FILE', 'EDOM', 'ENOENT', 'INT_MAX', 'PRId64', 'struct tm']);
// A documented function's declaration has its doc comment's parameter names; `printf`'s comment, which `vprintf` and
// others with other parameters share, gives none, so the header's line shows.
assert.strictEqual(libcHovers.get('memcpy').split('```')[1],
    'c\nvoid *memcpy(void *restrict dest, const void *restrict src, size_t n);\n');
assert.match(libcHovers.get('printf').split('```')[1], /^c\nextern int printf \(/);
// An `errno` code shows its own paragraph of its group's comment, and `printf`, whose comment has none, all of it.
assert.match(libcHovers.get('ENOENT'), /no file or directory/);
assert.doesNotMatch(libcHovers.get('ENOENT'), /`EACCES`/);
assert.match(libcHovers.get('printf'), /\nParameters:\n[^]*\nExample:\n[^]*\nSee: [^\n]*$/);
// The same for std::posix's names, members that a macro gives, as `st_mtime` and `sa_handler`, among them; a call
// through `sa_handler`, a pointer to a function, has the call's type, as every call of a macro.
const posixHovers = checkHovers('posixhover', ['import std::posix::unistd;', 'import std::posix::stat;',
    'import std::posix::mman;', 'import std::posix::signal;', '', 'int main() {', '    struct stat info = {};',
    '    struct sigaction act = {};', '    char buffer[8];', '', '    read(0, buffer, sizeof buffer);',
    '    lstat("x", &info);', '    madvise(nullptr, 0, MADV_HUGEPAGE);', '    act.sa_handler(SIGPWR);',
    '    return (int)(info.st_mtime + info.st_mtim.tv_nsec + sysconf(_SC_PAGESIZE) + SIGPWR);', '}', ''],
    ['read', 'lstat', 'madvise', 'MADV_HUGEPAGE', 'st_mtime', 'struct stat.st_mtim', '_SC_PAGESIZE', 'SIGPWR',
        'sa_handler']);
assert.ok(posixHovers.get('sa_handler').includes('\n\nType of this call: `void`\n\n'), posixHovers.get('sa_handler'));
// The same for the raw modules' names, of a function, a function-like macro, a flag and a member among them.
checkHovers('posixrawhover', ['import std::posix::dirent;', 'import std::posix::fcntl;', 'import std::posix::spawn;',
    'import std::posix::wait;', '', 'int main() {', '    int status = 0;', '    DIR *dir = opendir(".");',
    '    struct dirent *entry = dir == nullptr ? nullptr : readdir(dir);',
    '    int fd = open(".", O_RDONLY | O_CLOEXEC);', '    posix_spawn_file_actions_t actions;', '',
    '    posix_spawn_file_actions_init(&actions);', '    waitpid(-1, &status, WNOHANG);',
    '    return WEXITSTATUS(status) + fd + (entry == nullptr ? 0 : entry->d_type);', '}', ''],
    ['opendir', 'readdir', 'O_CLOEXEC', 'posix_spawn_file_actions_init', 'waitpid', 'WNOHANG', 'WEXITSTATUS',
    'struct dirent.d_type']);
// The same for the socket headers' modules, members of a struct and a tag among them.
checkHovers('posixnethover', ['import std::posix::socket;', 'import std::posix::in;', 'import std::posix::netdb;',
    'import std::posix::inet;', '', 'int main() {', '    struct sockaddr_in address = {};',
    '    struct addrinfo *found = nullptr;', '    int fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);', '',
    '    address.sin_port = htons(8080);', '    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);',
    '    getaddrinfo("localhost", nullptr, nullptr, &found);',
    '    return fd + found.ai_family + INET_ADDRSTRLEN + MSG_NOSIGNAL;', '}', ''],
    ['htons', 'inet_pton', 'getaddrinfo', 'AF_INET', 'SOCK_CLOEXEC', 'MSG_NOSIGNAL', 'INET_ADDRSTRLEN',
    'struct sockaddr_in', 'struct sockaddr_in.sin_port', 'struct addrinfo', 'struct addrinfo.ai_family']);
// `poll` is no key: the import line names the module first, which hover would show.
checkHovers('posixpollhover', ['import std::posix::poll;', '', 'int main() {',
    '    struct pollfd entry = { .fd = 0, .events = POLLIN };', '    nfds_t count = 1;', '',
    '    return poll::poll(&entry, count, 0) + entry.revents;', '}', ''],
    ['nfds_t', 'POLLIN', 'struct pollfd', 'struct pollfd.revents']);
// Every enumerator of std has a value Cove computes.
assert.deepStrictEqual([...all.values.values()].flat().filter(v => v.value === '-'), []);
// Every keyword and every key of a word line has its text, whose last paragraph is its See: line, and each spec page
// and heading the texts link names one of docs/spec, by MkDocs' anchors: a heading's words, lowercase, joined by '-'.
const wordKeys = new Set([...all.keywords, ...[...all].flatMap(([, entry]) => entry.words.map(w => w.key))]);
assert.deepStrictEqual([...wordKeys].filter(key => !/(?:^|\n\n)See: [^\n]*$/.test(all.wordDocs.get(key) ?? '')), []);
const anchorsOf = page => fs.readFileSync(path.resolve(process.env.EXT, `../../docs/spec/${page}.md`), 'utf8')
    .split('\n').filter(line => line.startsWith('#')).map(line => line.replace(/^#+\s*/, '').toLowerCase()
        .replace(/[^\w\s-]/g, '').trim().replace(/[-\s]+/g, '-'));
const specLinks = [...all.wordDocs.values()].flatMap(text => [...text
    .matchAll(/covelang\.org\/spec\/([\w-]+)\/(?:#([\w-]+))?/g)]);
assert.deepStrictEqual(specLinks.filter(([, page, anchor]) => !fs.existsSync(path.resolve(process.env.EXT,
    `../../docs/spec/${page}.md`)) || (anchor && !anchorsOf(page).includes(anchor))).map(([link]) => link), []);
// Where nothing fits, VS Code's word list stays off in Cove files too.
const manifest = JSON.parse(fs.readFileSync(`${process.env.EXT}/package.json`));
assert.strictEqual(manifest.contributes.configurationDefaults['[cove]']['editor.wordBasedSuggestions'], 'off');
assert.strictEqual(manifest.contributes.configurationDefaults['[cove]']['editor.suggest.matchOnWordStartOnly'], false);
// Unused imports (imports.js), from real indexes of the project `uimp`: each row's import section, what its main returns,
// the section after each finding's own fix, and after the removals Organize Imports makes before it sorts.
const { findingsIn, registerUnusedImports } = require(`${process.env.EXT}/imports.js`);
const uimp = `${process.cwd()}/uimp`;
fs.mkdirSync(`${uimp}/source`, { recursive: true });
fs.writeFileSync(`${uimp}/cove.project`, '[project]\nname = "uimp"\n');
for (const [name, text] of [['shapes', 'struct Box {\n    int w;\n}\n'], ['ext', 'int ext_value(void) {\n    return 0;\n}\n'],
    ['util', 'int one(void) {\n    return 1;\n}\n\nint two(void) {\n    return 2;\n}\n\nint three(void) {\n    return 3;\n}\n'],
    ['text', 'int text_size(void) {\n    return 0;\n}\n'], ['geo', 'struct Point {\n    int x;\n}\n\nstruct Size {\n    int w;\n}\n'],
    ['geometrie', 'struct Flaeche {\n    int a;\n}\n\nstruct Punkt {\n    int x;\n}\n'], ['a', ''], ['b', ''],
    ['wide', [...Array(9).keys()].map(n => `int long_name_${n}(void) {\n    return ${n};\n}\n`).join('\n')]]) {
    fs.writeFileSync(`${uimp}/source/${name}.cove`, text);
}
fs.writeFileSync(`${uimp}/source/calc.h`, 'int calc(int x);\n');
const unusedFile = `${uimp}/source/main.cove`;
const uimpPrinted = () => childProcess.spawnSync(process.env.COVE, ['check', '--index'],
    { maxBuffer: indexBytes, cwd: uimp }).stdout.toString();
// The text and the index of main.cove holding `head`, its import section, then a main returning `value`.
const uimpIndex = (head, value = '0') => {
    const text = `${head}\n\nint main() {\n    return ${value};\n}\n`;
    fs.writeFileSync(unusedFile, text);
    return [text, parseIndex(uimp, uimpPrinted())];
};
const applied = (text, spans) => {
    const lines = text.split('\n');
    const offset = ({ line, character }) => lines.slice(0, line).reduce((n, l) => n + l.length + 1, 0) + character;
    return spans.map(({ from, to }) => [offset(from), offset(to)]).sort((a, b) => b[0] - a[0])
        .reduce((result, [from, to]) => result.slice(0, from) + result.slice(to), text);
};
const longNames = (count, joint) => [...Array(count).keys()].map(n => `long_name_${n}`).join(joint);
for (const [before, value, each, all] of [
    ['import geo;          // shapes\nimport c "calc.h";', '0', ['import c "calc.h";'], 'import c "calc.h";'],
    ['import geo; /* shapes */', '0', [''], ''],
    // The comments that go with an import: the `//` lines directly above it and what follows its `;`, but not those
    // above the first import, which may be about the file, nor the heading of a group.
    ['import util;\n// for geo\n// more\nimport geo;', 'util::one()', ['import util;'], 'import util;'],
    ['import util;\nimport geo; /* e\nf */', 'util::one()', ['import util;'], 'import util;'],
    ['import util;\n/* G */\nimport geo;', 'util::one()', ['import util;\n/* G */'], 'import util;\n/* G */'],
    ['import util;\n// H\n\nimport geo;', 'util::one()', ['import util;\n// H'], 'import util;\n// H'],
    ['// note\nimport geo;\nimport util;', 'util::one()', ['// note\nimport util;'], '// note\nimport util;'],
    ['import geo;\n// c\nimport util { one, two };', 'util::three() + sizeof(geo::Point)',
        ['import geo;\n// c\nimport util { two };', 'import geo;\n// c\nimport util { one };'],
        'import geo;\n// c\nimport util;'],
    ['import text;\n// c\nimport geo; import util; // e', 'text::text_size() + util::one()',
        ['import text;\nimport util; // e'], 'import text;\nimport util; // e'],
    // A comment with code after it is that code's.
    ['import geo; /* x */ import util;', 'util::one()', ['/* x */ import util;'], '/* x */ import util;'],
    ['import util; /* x */ import geo;', 'util::one()', ['import util;'], 'import util;'],
    ['  import geo;\t', '0', [''], ''],
    ['import a; import geo;', '0', ['import geo;', 'import a;'], ''],
    ['import util { one, two, three };', 'two() + three()', ['import util { two, three };'],
        'import util { two, three };'],
    ['import util { one, two, three };', 'one()', ['import util { one, three };', 'import util { one, two };'],
        'import util { one };'],
    ['import util { one, two, three };', 'two()', ['import util { two, three };', 'import util { one, two };'],
        'import util { two };'],
    ['import util { one, two };', 'util::three()', ['import util { two };', 'import util { one };'], 'import util;'],
    ['import text { * };', 'text::text_size()', ['import text;'], 'import text;'],
    ['import geo as g { Point };', 'sizeof(g::Size)', ['import geo as g;'], 'import geo as g;'],
    ['import geo { Size as S, Point };', 'sizeof(Point)', ['import geo { Point };'], 'import geo { Point };'],
    ['import geo {\n    Point,\n    Size,\n};', 'sizeof(Point)', ['import geo {\n    Point,\n};'],
        'import geo {\n    Point,\n};'],
    ['import geo {\n    Size, // the size\n    Point\n};', 'sizeof(Point)', ['import geo {\n    Point\n};'],
        'import geo {\n    Point\n};'],
    ['import geo { /* kept */ Point, Size };', 'sizeof(Point)', ['import geo { /* kept */ Point };'],
        'import geo { /* kept */ Point };'],
    ['/* é */ import geo { Size, Point };', 'sizeof(Point)', ['/* é */ import geo { Point };'],
        '/* é */ import geo { Point };'],
    // One declaration listed twice, of which the program uses one entry.
    ['import util { one, one as uno };', 'one()', ['import util { one };'], 'import util { one };'],
    ['import util { one, one as uno };', 'uno()', ['import util { one as uno };'], 'import util { one as uno };'],
    // The list goes past column 99, so the index's lines, sorted as text, are not in the order of the entries.
    [`import wide { ${longNames(9, ', ')} };`, `${longNames(8, '() + ')}()`,
        [`import wide { ${longNames(8, ', ')} };`], `import wide { ${longNames(8, ', ')} };`],
]) {
    const [text, index] = uimpIndex(before, value);
    const lines = text.split('\n');
    const found = findingsIn(index.unused.get(unusedFile), lineMapping(lines, lines));
    const heads = [...found.map(f => [f.removal]), found.map(f => f.share).filter(Boolean)]
        .map(spans => applied(text, spans).split('\nint main')[0].trimEnd());
    assert.deepStrictEqual(heads, [...each, all], before);
}
// The findings of main.cove by range and message, a hint over its name and alias. Once line 6 is no longer an import, or
// a line comes into a list, the findings on those lines go, and Organize Imports leaves out a deletion that meets them.
const unusedMain = ['import shapes;', 'import util { one, two };', 'import ext;', 'import std::libc::io;',
    'import std::libc::stdlib as cstd;', 'import std::libc::math;', 'import text { * };', 'import c "calc.h";'];
const findingText = f => `${f.from.line}:${f.from.character}-${f.to.line}:${f.to.character} ${f.message}`;
const findingsWhen = (index, before, now) => findingsIn(index.unused.get(unusedFile), lineMapping(before, now))
    .map(f => `${findingText(f)}${f.share ? '' : ', no share'}`);
const [spreadText, spreadIndex] = uimpIndex('import util {\n    one,\n    two,\n    three as last\n};', 'one()');
const spreadLines = spreadText.split('\n');
assert.deepStrictEqual(findingsWhen(spreadIndex, spreadLines, spreadLines), ["2:4-2:7 'two' is listed but never used",
    "3:4-3:17 'three' is listed but never used, no share"]);
assert.deepStrictEqual(findingsWhen(spreadIndex, spreadLines, ['// new', ...spreadLines]),
    ["3:4-3:7 'two' is listed but never used", "4:4-4:17 'three' is listed but never used, no share"]);
assert.deepStrictEqual(findingsWhen(spreadIndex, spreadLines, spreadLines.map((l, n) => (n === 3 ? '    three' : l))),
    []);
assert.deepStrictEqual(findingsWhen(spreadIndex, spreadLines,
    spreadLines.flatMap((l, n) => (n === 3 ? ['    // new', l] : [l]))), []);
const [unusedText, unusedIndex] = uimpIndex(unusedMain.join('\n'),
    'sizeof(shapes::Box) + one() + ext::ext_value() + text::text_size() + cstd::abs(0) + io::puts("")');
const unusedLines = unusedText.split('\n');
const unusedNow = ["1:19-1:22 'two' is listed but never used", "5:0-5:23 'math' is imported but never used",
    "6:14-6:15 no name that '*' brings from 'text' is used"];
assert.deepStrictEqual(findingsWhen(unusedIndex, unusedLines, unusedLines), unusedNow);
assert.deepStrictEqual(findingsWhen(unusedIndex, unusedLines, unusedLines.map((l, n) => (n === 5 ? 'int x;' : l))),
    [unusedNow[0], unusedNow[2]]);
fs.writeFileSync(unusedFile, unusedLines.join('\n'));
// The error count of a check that judged no import.
assert.deepStrictEqual([parseIndex(proj, indexFrom('paused\t2\n')).paused, index.paused], [2, 0]);
// After a check, the open file's findings are faded hints with a quick fix each, beside Organize Imports and Sort
// Imports, whose edits come when one is chosen; after a check with an error none show and the status bar says so, with
// the count; after a check that printed no index, which keeps the earlier one, none show and index.js's item says why
// instead; a file without imports hides it.
const unusedStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
const unusedIndexItem = statusItem; // index.js's, which says why an index is kept
registerUnusedImports({ subscriptions: [] }, unusedStore);
const organizer = fixer;
const unusedDoc = { uri: { fsPath: unusedFile, scheme: 'file' }, languageId: 'cove', getText: () => unusedLines.join('\n') };
vscode.workspace.textDocuments = [unusedDoc];
vscode.window.activeTextEditor = { document: unusedDoc };
const unusedPrinted = uimpPrinted();
const unusedCheck = printed => unusedStore.update(checkTarget(unusedFile), printed);
unusedCheck(unusedPrinted);
const hints = shown.get(unusedFile);
assert.deepStrictEqual(hints.map(d => [d.severity, d.tags, d.source]), Array(3).fill([3, [1], 'cove']));
assert.ok(!statusItem.shown);
const fixes = fixer.provideCodeActions(unusedDoc, new vscode.Range(1, 20, 1, 20), { diagnostics: hints });
assert.deepStrictEqual(fixes.map(a => [a.title, a.kind, a.diagnostics?.length]), [["Remove 'two' from the import",
    'quickfix', 1], ['Organize imports', 'source.organizeImports', undefined],
    ['Sort imports', { value: 'source.sortImports' }, undefined]]);
assert.ok(fixes.slice(1).every(action => action.edit === undefined));
const spansOf = edit => edit.deleted.map(r => ({ from: r.start, to: r.end }));
assert.strictEqual(applied(unusedLines.join('\n'), spansOf(fixes[0].edit)).split('\n')[1], 'import util { one };');
fs.writeFileSync(unusedFile, `${unusedText}int wrong = missing;\n`);
unusedCheck(uimpPrinted());
fs.writeFileSync(unusedFile, unusedText);
assert.deepStrictEqual([shown.get(unusedFile), statusItem.shown, statusItem.text], [[], true,
    '$(eye-closed) Unused imports paused: 1 error']);
unusedCheck(unusedPrinted);
assert.deepStrictEqual([shown.get(unusedFile).length, statusItem.shown], [3, false]);
unusedStore.update(checkTarget(unusedFile), '');
assert.deepStrictEqual([shown.get(unusedFile), statusItem.shown, unusedIndexItem.shown], [[], false, true]);
vscode.window.activeTextEditor = { document: { uri: { fsPath: `${proj}/source/main.cove` }, getText: () => 'int x;' } };
unusedStore.update(checkTarget(unusedFile), '');
assert.ok(!statusItem.shown);
// A refactoring's check (refactor.js newErrors): each current cove diagnostic of a file answers one error of its
// message, so three proposed errors where two stand now are one new error.
const { newErrors } = require(`${process.env.EXT}/refactor.js`);
const twiceFile = `${proj}/source/twice.cove`;
shown.set(twiceFile, [2, 5].map(line => Object.assign(new vscode.Diagnostic(new vscode.Range(line, 0, line, 1), 'x', 0),
    { source: 'cove' })));
assert.strictEqual(newErrors([1, 2, 3].map(line => ({ file: twiceFile, line, message: 'x' }))).length, 1);
shown.delete(twiceFile);
vscode.workspace.textDocuments = [];
// Rename (rename.js), against real indexes of both builds of the project `ren`, once the checks above have ended,
// since rename runs checks of its own: the plain edits of each rename and those needing confirmation, as `file
// line:column` from 1, and the refusals of prepareRename and of the edits, by their messages.
early.then(async () => {
    const ren = `${process.cwd()}/ren`;
    fs.mkdirSync(`${ren}/source`, { recursive: true });
    fs.writeFileSync(`${ren}/cove.project`, '[project]\nname = "ren"\n');
    fs.writeFileSync(`${ren}/source/geo.cove`, ['trait Area {\n    int area() const;\n}\n',
        'struct Point {\n    int x;\n    int y;\n}\n',
        'impl Area for Point {\n    int area() const {\n        return self.x * self.y;\n    }\n}\n',
        'int twice(int v) {\n    return 2 * v;\n}\n', 'int thrice(int v) {\n    return 3 * v;\n}\n',
        'trait Scale {\n    int scaled(int factor) const;\n}\n',
        'impl Scale for int {\n    int scaled(int k) const {\n        return *self * k;\n    }\n}\n'].join('\n'));
    fs.writeFileSync(`${ren}/source/area.h`, '#define AREA(p) (p).area()\n' +
        '#define ROUNDS(i, n) for (int i = 0; i < (n); i++)\n' +
        '#define BUFFER(name) struct { int len; int name; }\n');
    const renMain = ['import geo { Point as P, twice };', 'import std::libc::io;', 'import c "area.h";', '#ifdef area', '#endif',
        'int main() {', '    P p = { .x = 2, .y = 3 };', '    int total = twice(p.x) + AREA(p);', '    {',
        '        int inner = total;', '        total = inner + geo::twice(1);', '    }', '    io::printf("%d\\n", total);',
        '    return p.area() - total;', '}', '',
        'int rounds() {', '    int sum = 0;', '    ROUNDS(i, 3) {', '        sum += i;', '    }', '    return sum;', '}', '',
        'int made() {', '    BUFFER(size) b = {};', '    return b.len + b.size;', '}', ''];
    fs.writeFileSync(`${ren}/source/main.cove`, renMain.join('\n'));
    fs.writeFileSync(`${ren}/source/geo_test.cove`, 'import geo;\nimport std::test;\n\n[[test]] void doubles() {\n' +
        '    test::check(geo::twice(2) == 4);\n}\n\n[[test]] void triples() {\n' +
        '    test::check(geo::thrice(.v = 3) == 9);\n}\n\n[[test]] void scales() {\n' +
        '    int two = 2;\n    test::check(two.scaled(.factor = 2) == 4);\n}\n');
    vscode.workspace.textDocuments = [];
    const renStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
    const { checkNow: renCheck } = registerCheckOnSave({ subscriptions: [] }, renStore);
    const renIndex = args => childProcess.execFileSync(process.env.COVE, args,
        { maxBuffer: indexBytes, cwd: ren }).toString();
    renStore.update(checkTarget(`${ren}/source/main.cove`), renIndex(['check', '--index']));
    renStore.update(checkTarget(`${ren}/source/geo_test.cove`), renIndex(['check', '--tests', '--index']));
    require(`${process.env.EXT}/rename.js`).registerRename({ subscriptions: [] }, renStore, renCheck);
    const renAt = (name, line, column) => {
        const fsPath = `${ren}/source/${name}.cove`;
        const open = vscode.workspace.textDocuments.find(d => d.uri.fsPath === fsPath);
        const text = open ? open.getText() : fs.readFileSync(fsPath, 'utf8');
        return [{ uri: { fsPath }, getText: () => text }, { line: line - 1, character: column - 1 }];
    };
    const placed = list => list.map(e => `${path.basename(e.file, '.cove')} ${e.at[0] + 1}:${e.at[1] + 1}`).sort();
    const renamed = async (at, newName) => {
        const edit = await renamer.provideRenameEdits(...renAt(...at), newName);
        assert.ok(edit.replaced.every(e => e.text === newName));
        return [placed(edit.replaced.filter(e => !e.meta)), placed(edit.replaced.filter(e => e.meta?.needsConfirmation))];
    };
    const refusal = async run => {
        try {
            await run();
            return 'not refused';
        } catch (error) {
            return error.message;
        }
    };
    const areas = [['geo 2:9', 'geo 11:9', 'main 14:14'], ['main 4:8']];
    for (const [at, newName, plain, confirmed] of [
        [['main', 8, 17], 'double_it', ['geo 16:5', 'main 1:26', 'main 8:17', 'main 11:30', 'geo_test 5:22'], []],
        [['geo', 2, 9], 'size', ...areas],
        [['geo', 11, 9], 'size', ...areas],
        [['main', 14, 14], 'size', ...areas],
        [['main', 7, 5], 'Pt', ['main 1:23', 'main 7:5'], []],
        [['geo', 5, 8], 'Spot', ['geo 5:8', 'geo 10:15', 'main 1:14'], []],
        [['main', 7, 7], 'pt', ['main 7:7', 'main 8:23', 'main 8:35', 'main 14:12'], []],
        [['main', 10, 13], 'rest', ['main 10:13', 'main 11:17'], []],
        [['main', 18, 9], 'all', ['main 18:9', 'main 20:9', 'main 22:12'], []],
        [['geo', 20, 16], 'times', ['geo 20:16', 'geo 21:16', 'geo_test 9:30'], []],
        [['geo_test', 9, 30], 'times', ['geo 20:16', 'geo 21:16', 'geo_test 9:30'], []],
        // A trait's parameter, which a call of its impl's function names (spec 7.16).
        [['geo', 25, 20], 'by', ['geo 25:20', 'geo_test 14:29'], []],
        [['geo_test', 14, 29], 'by', ['geo 25:20', 'geo_test 14:29'], []],
    ]) {
        assert.deepStrictEqual(await renamed(at, newName), [[...plain].sort(), [...confirmed].sort()],
            `${at.join(':')} to ${newName}`);
    }
    // A Cove file under source/ that no build loads is not searched, which a message after the edits says.
    fs.writeFileSync(`${ren}/source/old.cove`, 'int old(void) {\n    return twice(1);\n}\n');
    await renamed(['main', 8, 17], 'double_it');
    assert.strictEqual(infos.at(-1), 'Not searched, as no build loads them: source/old.cove');
    fs.rmSync(`${ren}/source/old.cove`);
    // A directory that cannot be read, or a link that leads nowhere, is not searched either, and named apart, rather
    // than failing the refactoring; a dot-directory is no source. A link to a directory outside the root is followed,
    // one inside it or to a directory walked already is not, and a file counts by its real path, as an index may
    // name it through a link or not.
    const walked = `${process.cwd()}/walked`;
    const outside = `${process.cwd()}/outside`;
    fs.mkdirSync(`${walked}/locked`, { recursive: true });
    fs.mkdirSync(`${walked}/.hidden`);
    fs.mkdirSync(`${walked}/sub`);
    fs.mkdirSync(outside);
    fs.writeFileSync(`${walked}/.hidden/x.cove`, '');
    fs.writeFileSync(`${walked}/a.cove`, '');
    fs.writeFileSync(`${walked}/sub/c.cove`, '');
    fs.writeFileSync(`${outside}/b.cove`, '');
    fs.writeFileSync(`${outside}/held.cove`, '');
    fs.symlinkSync(`${walked}/sub`, `${walked}/again`);
    fs.symlinkSync(walked, `${walked}/loop`);
    fs.symlinkSync(outside, `${walked}/ext`);
    fs.symlinkSync(outside, `${outside}/back`);
    fs.symlinkSync(`${walked}/none`, `${walked}/broken`);
    fs.symlinkSync(`${walked}/self`, `${walked}/self`);
    fs.chmodSync(`${walked}/locked`, 0);
    const { unsearched, reportUnsearched } = require(`${process.env.EXT}/refactor.js`);
    const holding = new Map([[`${outside}/held.cove`, {}]]);
    const walkedTarget = { key: `${walked}/a.cove`, cwd: walked };
    const notSearched = unsearched([holding], walkedTarget);
    fs.chmodSync(`${walked}/locked`, 0o755);
    assert.deepStrictEqual(notSearched, { files: ['walked/a.cove', 'walked/ext/b.cove', 'walked/sub/c.cove'],
        unread: ['walked/broken', `walked/locked${path.sep}`, 'walked/self'] });
    reportUnsearched([holding], walkedTarget);
    assert.deepStrictEqual(infos.slice(-2), ['Not searched, as no build loads them: walked/a.cove, ' +
        'walked/ext/b.cove, walked/sub/c.cove', 'Not searched, as they cannot be read: walked/broken, walked/self']);
    // Messages compare with the old and the new name written alike, whatever quotes and apostrophes surround them.
    const alike = require(`${process.env.EXT}/rename.js`).namesAlike('count', 'total');
    assert.strictEqual(alike("a vector's lanes are 'count'"), alike("a vector's lanes are 'total'"));
    assert.notStrictEqual(alike("'counts' is not declared"), alike("'totals' is not declared"));
    const words = await renamer.provideRenameEdits(...renAt('geo', 2, 9), 'size');
    assert.strictEqual(words.replaced.find(e => e.meta).meta.label, 'In a preprocessor line, which cove does not read');
    const prepared = await renamer.prepareRename(...renAt('main', 8, 17));
    assert.deepStrictEqual([prepared.range.at, prepared.placeholder], [[7, 16, 7, 21], 'twice']);
    assert.strictEqual((await renamer.provideRenameEdits(...renAt('main', 8, 17), 'twice')).replaced.length, 0);
    for (const [at, newName, ...texts] of [
        [['main', 10, 13], 'total', 'main.cove', 'would name'],
        [['main', 7, 7], 'total', "main.cove:8: 'total' is already declared in this block, on line 7 (C23 6.7.1)"],
        [['main', 8, 9], 'inner', 'main.cove', 'would name'],
        [['geo', 16, 5], 'thrice', "redefinition of 'thrice'"],
        [['geo', 6, 9], 'area', 'has the same name as a field'],
        // The variable of a loop macro, whose name its call gives, which no edit of the body reaches (spec 2.4).
        [['main', 20, 16], 'k', "'k' is not declared"],
        [['main', 8, 17], '2x', 'is not an identifier'],
        [['main', 8, 17], 'int', 'is a keyword'],
        [['main', 8, 17], 'a__b', "'__'"],
    ]) {
        const message = await refusal(() => renamer.provideRenameEdits(...renAt(...at), newName));
        texts.forEach(text => assert.ok(message.includes(text), `${at.join(':')} to ${newName}: ${message}`));
    }
    for (const [at, text] of [
        [['main', 13, 5], 'declared outside this project'],
        [['main', 13, 9], 'declared outside this project'],
        [['geo_test', 5, 11], 'declared outside this project'],
        [['geo', 12, 16], "'self' cannot be renamed"],
        [['main', 6, 5], 'entry point'],
        [['main', 4, 2], 'Nothing cove indexed is here'],
        // A member that a macro call makes is declared in the macro's `#define`, which a rename leaves alone.
        [['main', 27, 14], 'source/area.h'],
        [['main', 27, 22], 'source/area.h'],
        [['main', 26, 5], 'source/area.h'],
    ]) {
        const message = await refusal(() => renamer.prepareRename(...renAt(...at)));
        assert.ok(message.includes(text), `${at.join(':')}: ${message}`);
    }
    assert.strictEqual(require(`${process.env.EXT}/refactor.js`).nameError('größe', ['int']), '');
    // A cove that rejects the command line cannot check the proposed text: every edit then needs confirmation.
    covePath = `${process.cwd()}/old-cove`;
    const unchecked = await renamer.provideRenameEdits(...renAt('main', 8, 17), 'double_it');
    covePath = process.env.COVE;
    assert.strictEqual(unchecked.replaced.length, 5);
    assert.ok(unchecked.replaced.every(e => e.meta?.needsConfirmation && e.meta.label.startsWith('Not checked by cove')));
    // An unsaved main.cove with a line the stored indexes lack: both builds are checked first, through checkNow, and
    // the range is where the buffer has it; with a syntax error in main's body, the indexes stay behind the text.
    const renDirty = text => ({ languageId: 'cove', isDirty: true, uri: { scheme: 'file', fsPath: `${ren}/source/main.cove` },
        getText: () => text });
    const insert = line => [...renMain.slice(0, 6), line, ...renMain.slice(6)].join('\n');
    vscode.workspace.textDocuments = [renDirty(insert('    int extra = 1;'))];
    // In a workspace not trusted, a refactoring runs no cove, as no check does.
    vscode.workspace.isTrusted = false;
    let before = spawned.length;
    assert.match(await refusal(() => renamer.prepareRename(...renAt('main', 9, 17))), /trusted/);
    assert.strictEqual(spawned.length, before);
    vscode.workspace.isTrusted = true;
    before = spawned.length;
    const moved = await renamer.prepareRename(...renAt('main', 9, 17));
    assert.deepStrictEqual(spawned.slice(before), ['check --index --unsaved', 'check --tests --index --unsaved']);
    assert.deepStrictEqual(moved.range.at, [8, 16, 8, 21]);
    // Text typed while cove checks the renamed text refuses the edits, whose places are those of the text before.
    const [dirty, checksBefore] = [renDirty(insert('    int extra = 1;')), spawned.length];
    const { getText: textBefore } = dirty;
    dirty.getText = () => `${spawned.length > checksBefore ? '\n' : ''}${textBefore.call(dirty)}`;
    vscode.workspace.textDocuments = [dirty];
    assert.strictEqual(await refusal(() => renamer.provideRenameEdits(...renAt('main', 9, 17), 'double_it')),
        'The text changed while cove read it: try again.');
    assert.ok(spawned.length > checksBefore);
    vscode.workspace.textDocuments = [renDirty(insert('    int x = ;'))];
    assert.match(await refusal(() => renamer.prepareRename(...renAt('main', 9, 17))), /does not match the text yet/);
    vscode.workspace.textDocuments = [];
    // An error the program has now is not new: the new name is written back as the old one only where the message
    // quotes a name, so `p` renamed to `n` keeps the letters of 'nosuch', and renamed to `member` the message's word;
    // and an error as cove reports it now is not new, so `p` renamed to `nosuch` does not make 'nosuch' new.
    fs.appendFileSync(`${ren}/source/geo.cove`, '\nint broken(Point q) {\n    return q.nosuch;\n}\n');
    await renCheck(checkTarget(`${ren}/source/main.cove`));
    await renCheck(checkTarget(`${ren}/source/geo_test.cove`));
    assert.match(shown.get(`${ren}/source/geo.cove`)?.[0]?.message ?? '', /nosuch/);
    for (const name of ['n', 'member', 'nosuch']) {
        assert.deepStrictEqual(await renamed(['main', 7, 7], name), [['main 14:12', 'main 7:7', 'main 8:23',
            'main 8:35'], []], name);
    }
    // An index of another target that holds the project's files and read them before a line was inserted at the top of
    // geo.cove (status 1, for `broken`): the edits are where the files have the names now, from the targets' indexes,
    // which are checked first.
    const staleTarget = { key: 'stale', cwd: ren, args: ['check', '--index', 'stale'] };
    const staleText = childProcess.spawnSync(process.env.COVE, ['check', '--index'], { maxBuffer: indexBytes, cwd: ren })
        .stdout.toString();
    renStore.update(staleTarget, staleText);
    fs.writeFileSync(`${ren}/source/geo.cove`, `// moved\n${fs.readFileSync(`${ren}/source/geo.cove`, 'utf8')}`);
    assert.deepStrictEqual(await renamed(['geo', 17, 5], 'double_it'), [['geo 17:5', 'geo_test 5:22', 'main 11:30',
        'main 1:26', 'main 8:17'], []]);
    // A single file's sibling that imports it is held only by its own index, not by the file's target's: renaming in
    // a.cove edits a.cove alone, though b.cove's index is in the store.
    const pair = `${process.cwd()}/pair`;
    fs.mkdirSync(pair, { recursive: true });
    fs.writeFileSync(`${pair}/a.cove`, 'int twice(int v) {\n    return 2 * v;\n}\n');
    fs.writeFileSync(`${pair}/b.cove`, 'import a;\n\nint main() {\n    return a::twice(1) - 2;\n}\n');
    for (const name of ['a', 'b']) {
        renStore.update(checkTarget(`${pair}/${name}.cove`),
            childProcess.execFileSync(process.env.COVE, ['check', '--index', `${name}.cove`],
                { maxBuffer: indexBytes, cwd: pair }).toString());
    }
    const inA = await renamer.provideRenameEdits({ uri: { fsPath: `${pair}/a.cove` },
        getText: () => fs.readFileSync(`${pair}/a.cove`, 'utf8') }, { line: 0, character: 4 }, 'double_it');
    assert.deepStrictEqual(placed(inA.replaced), ['a 1:5']);
}).then(async () => {
    // Module moves (module.js), against real indexes of the project `mv`: F2 on a module's name gives the renames of
    // its files, and the handler of VS Code's file-rename event, called with those renames or with an Explorer's, the
    // import edits, as `file line:column-column text` from 1; then the refusals of F2 and the Explorer's warnings.
    const { moduleOf, importsOf, registerModuleMoves } = require(`${process.env.EXT}/module.js`);
    assert.deepStrictEqual(['util/text.cove', 'geo.x86_64.cove', '../x.cove', 'notes.txt']
        .map(name => moduleOf(`/r/source/${name}`, '/r/source')), ['util::text', 'geo', null, null]);
    const mv = `${process.cwd()}/mv`;
    const put = (file, lines) => {
        fs.mkdirSync(path.dirname(file), { recursive: true });
        fs.writeFileSync(file, `${lines.join('\n')}\n`);
    };
    fs.mkdirSync(mv, { recursive: true });
    fs.writeFileSync(`${mv}/cove.project`, '[project]\nname = "mv"\n');
    for (const name of ['geo', 'geo.x86_64', 'geo.aarch64']) {
        put(`${mv}/source/${name}.cove`, ['int twice(int v) {', '    return 2 * v;', '}']);
    }
    put(`${mv}/source/util.cove`, ['int one(void) {', '    return 1;', '}']);
    put(`${mv}/source/util/text.cove`, ['import geo;', 'export geo;', 'export { geo::twice };', '', 'int size(void) {',
        '    return geo::twice(2);', '}']);
    put(`${mv}/source/main.cove`, ['import geo; import util;', '', 'import util::text as words;',
        'import std::libc::io;', '', 'struct calc {', '    int n;', '}', '', 'impl calc {', '    static int base() {',
        '        return 1;', '    }', '}', '', 'int main() {',
        '    io::printf("%d\\n", geo::twice(1) + util::one() + words::size() + calc::base());', '    return 0;', '}']);
    put(`${mv}/source/geo_test.cove`, ['import geo;', 'import main;', 'import std::test;', '',
        '[[test]] void doubles() {', '    test::check(geo::twice(2) == 4);', '}']);
    const covepath = `${process.cwd()}/covepath`;
    const shadow = `${process.cwd()}/shadow`;
    const loose2 = `${process.cwd()}/loose2`;
    put(`${covepath}/extra.cove`, ['int seven(void) {', '    return 7;', '}']);
    put(`${shadow}/cove.project`, ['[project]', 'name = "shadow"']);
    put(`${shadow}/source/a.cove`, ['import extra;', '', 'int a(void) {', '    return extra::seven();', '}']);
    put(`${shadow}/source/geo2.cove`, ['int f(void) {', '    return 1;', '}']);
    put(`${shadow}/source/main.cove`, ['import a;', 'import geo2;', '', 'int main() {',
        '    return a::a() + geo2::f() - 8;', '}']);
    put(`${loose2}/b.cove`, ['int f(void) {', '    return 1;', '}']);
    put(`${loose2}/a.cove`, ['import b;', '', 'int main() {', '    return b::f();', '}']);
    process.env.COVE_PATH = covepath; // the extension's checks inherit it
    vscode.workspace.textDocuments = [];
    const mvStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
    const { checkNow: mvCheck } = registerCheckOnSave({ subscriptions: [] }, mvStore);
    for (const [cwd, file, args] of [[mv, `${mv}/source/main.cove`, ['check', '--index']],
        [mv, `${mv}/source/geo_test.cove`, ['check', '--tests', '--index']],
        [shadow, `${shadow}/source/main.cove`, ['check', '--index']],
        [loose2, `${loose2}/a.cove`, ['check', '--index', 'a.cove']]]) {
        mvStore.update(checkTarget(file), childProcess.execFileSync(process.env.COVE, args,
            { maxBuffer: indexBytes, cwd }).toString());
    }
    // The module imports of a file, from its index's `importstmt` lines: two on one line, one renamed with `as`.
    const mvMain = `${mv}/source/main.cove`;
    assert.deepStrictEqual(importsOf(mvStore.indexOf(checkTarget(mvMain)), mvMain), [
        { from: { line: 0, character: 7 }, to: { line: 0, character: 10 }, path: 'geo', aliased: false },
        { from: { line: 0, character: 19 }, to: { line: 0, character: 23 }, path: 'util', aliased: false },
        { from: { line: 2, character: 7 }, to: { line: 2, character: 17 }, path: 'util::text', aliased: true },
        { from: { line: 3, character: 7 }, to: { line: 3, character: 20 }, path: 'std::libc::io', aliased: false }]);
    require(`${process.env.EXT}/rename.js`).registerRename({ subscriptions: [] }, mvStore, mvCheck);
    registerModuleMoves({ subscriptions: [] }, mvStore, mvCheck);
    const src = `${mv}/source`;
    const mvAt = (file, line, column) => [{ uri: { fsPath: file }, getText: () => fs.readFileSync(file, 'utf8') },
        { line: line - 1, character: column - 1 }];
    const shownEdit = e => `${path.basename(e.file, '.cove')} ${e.at[0] + 1}:${e.at[1] + 1}-${e.at[3] + 1} ${e.text}`;
    const explore = async pairs => {
        let waited;
        willRename({ files: pairs.map(([from, to]) => ({ oldUri: { fsPath: from }, newUri: { fsPath: to } })),
            waitUntil: promise => { waited = promise; } });
        const edit = await waited;
        return edit ? edit.replaced.map(shownEdit).sort() : edit;
    };
    const f2 = async (file, line, column, name) => {
        const edit = await renamer.provideRenameEdits(...mvAt(file, line, column), name);
        const renamed = edit.renamed.map(pair => pair.map(each => path.relative(src, each)).join(' ')).sort();
        return [renamed, edit.renamed.length ? await explore(edit.renamed) : edit.replaced.map(shownEdit).sort()];
    };
    const refusal = async run => {
        try {
            await run();
            return 'not refused';
        } catch (error) {
            return error.message;
        }
    };
    const geoFiles = ['geo.cove', 'geo.aarch64.cove', 'geo.x86_64.cove', 'geo_test.cove'];
    for (const [at, name, files, edits] of [
        [[`${src}/main.cove`, 17, 24], 'geometry', geoFiles.map(f => `${f} ${f.replace('geo', 'geometry')}`),
            ['main 1:8-11 geometry', 'main 17:24-27 geometry', 'text 1:8-11 geometry', 'text 2:8-11 geometry',
                'text 3:10-13 geometry', 'text 6:12-15 geometry', 'geo_test 1:8-11 geometry',
                'geo_test 6:17-20 geometry']],
        // the second import of a line
        [[`${src}/main.cove`, 1, 20], 'tools', ['util.cove tools.cove'], ['main 1:20-24 tools', 'main 17:40-44 tools']],
        [[`${src}/main.cove`, 3, 14], 'fmt::text', ['util/text.cove fmt/text.cove'], ['main 3:8-18 fmt::text']],
        // imported with `as`, so neither `words::` nor main's `calc::` changes or clashes
        [[`${src}/main.cove`, 3, 14], 'calc', ['util/text.cove util/calc.cove'], ['main 3:8-18 util::calc']],
        [[`${src}/geo_test.cove`, 1, 8], 'shapes::geo', geoFiles.map(f => `${f} shapes/${f}`),
            ['main 1:8-11 shapes::geo', 'text 1:8-11 shapes::geo', 'text 2:8-11 shapes::geo',
                'geo_test 1:8-11 shapes::geo']],
        [[`${src}/main.cove`, 17, 54], 'w', [], ['main 3:22-27 w', 'main 17:54-59 w']],
        [[`${src}/main.cove`, 17, 24], 'geo', [], []],
    ]) {
        assert.deepStrictEqual(await f2(...at, name), [[...files].sort(), [...edits].sort()], `${at[1]}:${at[2]} ${name}`);
    }
    const prepared = await renamer.prepareRename(...mvAt(`${src}/main.cove`, 17, 24));
    assert.deepStrictEqual([prepared.range.at, prepared.placeholder], [[16, 23, 16, 26], 'geo']);
    for (const [at, name, ...texts] of [
        [[`${src}/main.cove`, 17, 24], 'calc', 'main.cove:17:70', 'would name the module'],
        [[`${src}/main.cove`, 17, 24], 'io', "'io' names another module"],
        [[`${src}/main.cove`, 17, 24], 'util', 'source/util.cove exists already'],
        [[`${src}/main.cove`, 17, 24], 'std::geo', 'reserved'],
        [[`${src}/main.cove`, 17, 24], 'main', 'entry'],
        [[`${src}/main.cove`, 17, 24], 'tools_test', '_test'],
        [[`${src}/main.cove`, 17, 24], '2x', 'is not an identifier'],
        [[`${src}/main.cove`, 17, 24], 'int', 'is a keyword'],
        [[`${src}/main.cove`, 17, 24], 'a__b', "'__'"],
        [[`${src}/main.cove`, 17, 24], 'a::2x', "'2x' is not an identifier"],
        [[`${shadow}/source/main.cove`, 5, 21], 'extra', 'a.cove:1', 'already names a module'],
    ]) {
        const message = await refusal(() => renamer.provideRenameEdits(...mvAt(...at), name));
        texts.forEach(text => assert.ok(message.includes(text), `${at[1]}:${at[2]} to ${name}: ${message}`));
    }
    for (const [at, text] of [
        [[`${src}/geo_test.cove`, 2, 8], 'entry'],
        [[`${src}/main.cove`, 4, 19], 'declared outside this project'],
        [[`${src}/main.cove`, 4, 8], "does not know what 'std' names"],
        [[`${loose2}/a.cove`, 4, 12], 'needs a project'],
    ]) {
        const message = await refusal(() => renamer.prepareRename(...mvAt(...at)));
        assert.ok(message.includes(text), `${at[0]} ${at[1]}:${at[2]}: ${message}`);
    }
    for (const [from, to, edits, warning] of [
        [`${src}/util`, `${src}/tools`, ['main 3:8-18 tools::text'], ''],
        [`${src}/util.cove`, `${src}/lib.cove`, ['main 1:20-24 lib', 'main 17:40-44 lib'], ''],
        [`${src}/geo.cove`, `${src}/g.cove`, undefined, "still holds module 'geo'"],
        [`${src}/util.cove`, `${src}/io.cove`, undefined, "'io' names another module"],
        [`${src}/util.cove`, `${src}/my-util.cove`, undefined, "'my-util' is not an identifier"],
        [`${src}/util.cove`, `${mv}/util.cove`, undefined, ''],
        [`${mv}/notes.txt`, `${mv}/todo.txt`, undefined, ''],
        [`${src}/geo.x86_64.cove`, `${src}/geo.riscv64.cove`, undefined, ''],
    ]) {
        const before = warnings.length;
        assert.deepStrictEqual(await explore([[from, to]]), edits && [...edits].sort(), `${from} to ${to}`);
        const added = warnings.slice(before);
        assert.ok(warning ? added.length === 1 && added[0].includes(warning) : added.length === 0,
            `${from} to ${to}: ${added}`);
    }
    // A module whose files move to two new modules, or a file renamed within its module while another moves, updates
    // nothing; in a workspace not trusted the handler runs no cove, though an unsaved main.cove the indexes lack would
    // otherwise be checked first, and says why.
    for (const [pairs, warning] of [
        [[[`${src}/geo.cove`, `${src}/a/geo.cove`], [`${src}/geo.x86_64.cove`, `${src}/b/geo.x86_64.cove`],
            [`${src}/geo.aarch64.cove`, `${src}/a/geo.aarch64.cove`]], "Module 'geo' would move to a::geo and b::geo"],
        [[[`${src}/geo.cove`, `${src}/g.cove`], [`${src}/geo.x86_64.cove`, `${src}/geo.riscv64.cove`],
            [`${src}/geo.aarch64.cove`, `${src}/g.aarch64.cove`]], "source/geo.x86_64.cove still holds module 'geo'"],
    ]) {
        const before = warnings.length;
        assert.strictEqual(await explore(pairs), undefined, warning);
        assert.ok(warnings.length === before + 1 && warnings.at(-1).includes(warning), warnings.at(-1));
    }
    vscode.workspace.textDocuments = [{ languageId: 'cove', isDirty: true,
        uri: { scheme: 'file', fsPath: `${src}/main.cove` }, getText: () => `// moved\n${fs.readFileSync(`${src}/main.cove`)}` }];
    vscode.workspace.isTrusted = false;
    const [spawnedBefore, warnedBefore] = [spawned.length, warnings.length];
    assert.strictEqual(await explore([[`${src}/util.cove`, `${src}/lib.cove`]]), undefined);
    assert.strictEqual(warnings.length, warnedBefore + 1);
    assert.match(warnings.at(-1), /^Imports were not updated: .*trusted/);
    assert.strictEqual(spawned.length, spawnedBefore);
    vscode.workspace.isTrusted = true;
    assert.deepStrictEqual(await explore([[`${src}/util.cove`, `${src}/lib.cove`]]), ['main 18:40-44 lib', 'main 2:20-24 lib']);
    assert.deepStrictEqual(spawned.slice(spawnedBefore), ['check --index --unsaved', 'check --tests --index --unsaved']);
    vscode.workspace.textDocuments = [];
    delete process.env.COVE_PATH;
    // With files.participants.timeout at 0 VS Code asks no extension before a move, which a warning after a move of a
    // Cove file or a folder says; a move of any other file, or with the setting left, warns nothing.
    const moved = to => ({ files: [{ oldUri: { fsPath: `${src}/x` }, newUri: { fsPath: to } }] });
    const warned = warnings.length;
    participantsTimeout = 0;
    [moved(`${src}/lib.cove`), moved(src), moved(`${mv}/cove.project`)].forEach(didRename);
    participantsTimeout = 60000;
    didRename(moved(`${src}/lib.cove`));
    assert.deepStrictEqual(warnings.slice(warned), Array(2).fill('Imports were not updated: files.participants.timeout ' +
        'is 0, so VS Code did not ask the Cove extension'));
}).then(async () => {
    // Change signature (signature.js): the box's list, read by the real cove, against the old one; then, against real
    // indexes of both builds of the project `sig`, the lines each change leaves, as `file line text` from 1, and the
    // dialog's lines, then the refusals by their messages, and the code action.
    const { readParameters, matchParameters, registerChangeSignature } = require(`${process.env.EXT}/signature.js`);
    const read = text => readParameters({ cwd: process.cwd(), args: ['check', '--index'] }, text);
    const sigKeywords = ['int', 'unsigned', 'const', 'char', 'struct', 'static', 'void', 'long'];
    // The change of the box's `value` against `old`: per parameter its old position and whether its type is new, or its
    // text and value; else the error.
    const matched = async (value, old, name = 'mix') => {
        const { change, error } = matchParameters(await read(value), await read(old), name, sigKeywords);
        return error || change.map(e => (e.old === undefined ? `${e.before}${e.name}${e.after} = ${e.value}`
            : `${e.old}${e.changed ? ` ${e.before}|${e.name}|${e.after}` : ''}`));
    };
    const mapped = 'const map::Map<int, Grid<int, long>> *m, int (*each)(map::Map<int, int> *m), int a[of(n < 4)]';
    for (const [value, old, change] of [
        ['int c, int a, int b', 'int a, int b, int c', ['2', '0', '1']],
        ['int a, int c', 'int a, int b, int c', ['0', '2']],
        ['int a, int b, int c, int d = 0', 'int a, int b, int c', ['0', '1', '2', 'int d = 0']],
        ['int a, int d = x == y', 'int a', ['0', 'int d = x == y']],
        ['long a, int b', 'int a, int b', ['0 long |a|', '1']],
        ['int  a,int b', 'int a, int b', ['0', '1']],
        ['int (*cb)(long), int (*rows)[4], int b[2]', 'int (*cb)(int x), int rows, int b[n]',
            ['0 int (*|cb|)(long)', '1 int (*|rows|)[4]', '2 int |b|[2]']],
        // A comment's or literal's comma, a digit separator, and the list of `void`.
        ["int a /* , b */, char c = ',', int d = 1'000", 'int a', ['0 int |a| /* , b */', "char c = ','",
            "int d = 1'000"]],
        ['void', 'int a', []],
        // The comma between a type's arguments splits nothing; after a default's `=` and in `[…]`, `<` compares.
        [`${mapped}, bool less = 1 < 2, int d = 3 > 2`, mapped, ['0', '1', '2', 'bool less = 1 < 2', 'int d = 3 > 2']],
        ['int count, int base = 10, ...args', 'int count, ...args', ['0', 'int base = 10']],
        ['int x, int b', 'int a, int b', "'int x' is not a parameter of 'mix': a new one needs the value calls pass, as " +
            "'int x = 0'; to rename one, use Rename Symbol (F2)."],
        ['int a, int a', 'int a, int b', "'a' appears twice."],
        ['int a = 1, int b', 'int a, int b', "'a' is a parameter already: only a new one takes '= value'."],
        ['int a, int d =', 'int a', "'int d' needs a value after '='."],
        ['int, int b', 'int a, int b', "'int' has no name."],
        ['int a[, int b', 'int a, int b', "expected ']' to close the array size, found ')'"],
        ['int a), (int b', 'int a, int b', 'The brackets do not match.'],
        ['int a // b', 'int a, int b', 'The brackets do not match.'],
        ['int a, int a__b = 0', 'int a', "A Cove name may not contain '__' (spec 3.6)."],
        ...['...args, int count', 'int count', 'int count, ...more'].map(changed => [changed, 'int count, ...args',
            changed.startsWith('...') ? "expected ')' to close the parameter list, found ','"
                : 'Variable arguments cannot be added, removed or moved.']),
    ]) {
        assert.deepStrictEqual(await matched(value, old), change, value);
    }

    const sig = `${process.cwd()}/sig`;
    fs.mkdirSync(`${sig}/source`, { recursive: true });
    fs.writeFileSync(`${sig}/cove.project`, '[project]\nname = "sig"\n');
    const sigGeo = ['trait Area {', '    int area(int scale) const;', '}', '', 'struct Point {', '    int x;', '    int y;',
        '}', '', 'impl Area for Point {', '    int area(int factor) const {', '        return self.x * self.y * factor;',
        '    }', '}', '', '// twice is defined below.', '', 'int twice(int v) {', '    return 2 * v;', '}', '',
        '[[export("mix")]] int mix(int a, int b, int c) {', '    return a * 100 + b * 10 + c;', '}', '', 'int first(int a, int b) {',
        '    return a;', '}', '', 'int sum(int count, ...args) {', '    return count;', '}', '',
        'int scaled<T: Area>(const T *shape, int by) {', '    return shape.area(by);', '}', '', 'int nameless(int) {', '    return 0;',
        '}', '', '', '', '[[export("geo_exported")]]', 'int exported(int v) {',
        '    return v;', '}', '', 'int none(void) {', '    return 1;', '}', '', 'int third(int a) {', '    return a;', '}',
        '', 'int uses() {', '    return none() + exported(1) + third(1);', '}', '', 'int wrapped(int v) {',
        '    return v;', '}', '', 'int retyped(int v) {', '    return v;', '}', '', 'int noted() {',
        '    return retyped(1 // one', '    );', '}', '', 'int defaulted(int a, int b = 2) {', '    return a + b;', '}', '',
        'int commented(int /* default=8 */ w) {', '    return w;', '}', '', 'int trailed(int w /* default=8 */) {',
        '    return w;', '}', '', 'int lined(int a, // one', '          int b) {', '    return a + b;', '}', '',
        'impl Point {', '    bool same(const Self *other, int k) const {', '        return self.x == other->x + k;', '    }',
        '}', '', 'bool uses_same(Point a, Point b) {', '    return a.same(&b, 2);', '}', '',
        'int pointed(int v) {', '    return v;', '}', '', 'bool has_pointed() {', '    return (void *)pointed != nullptr;', '}', ''];
    // `mix` has the C name it is spelled with, so the expansion of mix.h's MIX1 reaches it (spec 2.4); the word in the
    // `#ifdef mix` line, which cove does not read, is noted.
    fs.writeFileSync(`${sig}/source/mix.h`, '#define MIX1(x) mix(x, 0, 0)\n');
    const sigMain = ['import geo { Point, Area, twice as dbl, mix, first, sum, scaled };', 'import std::libc::io;', 'import c "mix.h";',
        '#ifdef mix', '#endif', 'int next(int *n) {', '    return ++*n;', '}', '', 'int main() {',
        '    Point p = { .x = 2, .y = 3 };', '    int n = 0;', '    int (*fp)(int) = dbl;',
        '    int t = dbl(1) + mix(1, mix(2, 3, 4), next(&n)) + MIX1(5) + first(n, next(&n));',
        '    t = t + p.area(2) + Area::area(&p, 3) + sum(2, 7, 8) + scaled<Point>(&p, 4);',
        '    io::printf("%d\\n", t + fp(1));', '    return 0;', '}', ''];
    fs.writeFileSync(`${sig}/source/geo.cove`, sigGeo.join('\n'));
    fs.writeFileSync(`${sig}/source/main.cove`, sigMain.join('\n'));
    fs.writeFileSync(`${sig}/source/geo_test.cove`, 'import geo;\nimport std::test;\nimport relay;\n\n' +
        '[[test]] void mixes() {\n    test::check(geo::mix(1, 2, 3) == 123);\n' +
        '    test::check(geo::mix(1, /* b */ .b = 2, .c = 3) == 123);\n}\n');
    // relay passes twice on: its export list's `twice` is no use to rewrite or note (spec 2.2).
    fs.writeFileSync(`${sig}/source/relay.cove`, 'import geo { twice };\nexport { twice };\n');
    vscode.workspace.textDocuments = [];
    const sigStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
    const { checkNow: sigCheck } = registerCheckOnSave({ subscriptions: [] }, sigStore);
    const sigIndex = args => childProcess.execFileSync(process.env.COVE, args,
        { maxBuffer: indexBytes, cwd: sig }).toString();
    sigStore.update(checkTarget(`${sig}/source/main.cove`), sigIndex(['check', '--index']));
    sigStore.update(checkTarget(`${sig}/source/geo_test.cove`), sigIndex(['check', '--tests', '--index']));
    registerChangeSignature({ subscriptions: [] }, sigStore, sigCheck);
    const sigDoc = name => {
        const fsPath = `${sig}/source/${name}.cove`;
        const open = vscode.workspace.textDocuments.find(d => d.uri.fsPath === fsPath);
        const text = open ? open.getText() : fs.readFileSync(fsPath, 'utf8');
        return { uri: { fsPath }, getText: () => text };
    };
    // The command at a place, from 1, as the palette runs it, the box answered with `box` and a dialog with `answer`,
    // the button when not given: the box's value, the dialogs, the errors and the lines the edit changes, as `file
    // line text`, with the edit.
    const changed = async (name, line, column, box, ...answer) => {
        const before = [boxes.length, dialogs.length, errors.length, appliedEdits.length];
        [boxAnswer, dialogAnswer] = [box, answer.length ? answer[0] : 'Change Signature'];
        vscode.window.activeTextEditor = { document: sigDoc(name),
            selection: { active: { line: line - 1, character: column - 1 } } };
        await commands['cove.changeSignature']();
        const edit = appliedEdits[before[3]];
        const texts = new Map();
        for (const e of edit ? [...edit.replaced].sort((a, b) => b.at[0] - a.at[0] || b.at[1] - a.at[1]) : []) {
            const lines = texts.get(e.file) ?? texts.set(e.file, fs.readFileSync(e.file, 'utf8').split('\n')).get(e.file);
            lines.splice(e.at[0], e.at[2] - e.at[0] + 1, ...(lines[e.at[0]].slice(0, e.at[1]) + e.text +
                lines[e.at[2]].slice(e.at[3])).split('\n'));
        }
        const lines = [...texts].flatMap(([file, now]) => {
            const was = fs.readFileSync(file, 'utf8').split('\n');
            return now.map((text, n) => (text === was[n] ? '' : `${path.basename(file, '.cove')} ${n + 1} ${text}`))
                .filter(Boolean);
        });
        return { shown: boxes[before[0]]?.value, dialogs: dialogs.slice(before[1]).map(d => d.detail),
            errors: errors.slice(before[2]), lines: lines.sort(), edit };
    };
    const tLine = '    int t = dbl(1) + mix(1, mix(2, 3, 4), next(&n)) + MIX1(5) + first(n, next(&n));';
    const t2Line = '    t = t + p.area(2) + Area::area(&p, 3) + sum(2, 7, 8) + scaled<Point>(&p, 4);';
    const areaLines = ['geo 11     int area(int factor, int bias) const {', 'geo 2     int area(int scale, int bias) const;',
        'geo 35     return shape.area(by, 0);',
        `main 15 ${t2Line.replace('p.area(2)', 'p.area(2, 0)').replace('Area::area(&p, 3)', 'Area::area(&p, 3, 0)')}`];
    for (const [at, shown, box, lines, notes] of [
        [['geo', 22, 23], 'int a, int b, int c', 'int c, int a, int b', ['geo 22 [[export("mix")]] int mix(int c, int a, int b) {',
            'geo_test 6     test::check(geo::mix(3, 1, 2) == 123);',
            'geo_test 7     test::check(geo::mix(.c = 3, .a = 1, /* b */ .b = 2) == 123);',
            `main 14 ${tLine.replace('mix(1, mix(2, 3, 4), next(&n))', 'mix(next(&n), 1, mix(4, 2, 3))')}`],
            ['source/main.cove:4:8: a preprocessor line, which cove does not read\n' +
                'source/geo.cove:22:23: exported to C with [[export]], so C callers keep the old parameters']],
        // A new parameter after a named argument is named too (spec 7.16).
        [['geo', 22, 23], 'int a, int b, int c', 'int a, int b, int c, int d = 0',
            ['geo 22 [[export("mix")]] int mix(int a, int b, int c, int d) {',
                'geo_test 6     test::check(geo::mix(1, 2, 3, 0) == 123);',
                'geo_test 7     test::check(geo::mix(1, /* b */ .b = 2, .c = 3, .d = 0) == 123);',
                `main 14 ${tLine.replace('mix(1, mix(2, 3, 4), next(&n))', 'mix(1, mix(2, 3, 4, 0), next(&n), 0)')}`],
            ['source/main.cove:4:8: a preprocessor line, which cove does not read\n' +
                'source/geo.cove:22:23: exported to C with [[export]], so C callers keep the old parameters']],
        [['geo', 101, 5], 'int v', 'int v, int k = 1', ['geo 101 int pointed(int v, int k) {'],
            ['source/geo.cove:106:20: a use that is not a call, such as a function pointer or a mock']],
        [['geo', 2, 9], 'int scale', 'int scale, int bias = 0', areaLines, []],
        [['geo', 11, 9], 'int scale', 'int scale, int bias = 0', areaLines, []],
        [['main', 15, 15], 'int scale', 'int scale, int bias = 0', areaLines, []],
        [['geo', 2, 9], 'int scale', 'long scale', ['geo 11     int area(long factor) const {',
            'geo 2     int area(long scale) const;'], []],
        [['main', 15, 45], 'int count, ...args', 'int count, int base = 10, ...args',
            ['geo 30 int sum(int count, int base, ...args) {', `main 15 ${t2Line.replace('sum(2, 7, 8)', 'sum(2, 10, 7, 8)')}`],
            []],
        [['geo', 26, 5], 'int a, int b', 'int a', ['geo 26 int first(int a) {',
            `main 14 ${tLine.replace('first(n, next(&n))', 'first(n)')}`],
            ["source/main.cove:14:74: removes the argument 'next(&n)', which may have side effects"]],
        // `(void)` is no parameters; a declaration with `[[export]]` on the line above is listed.
        [['geo', 49, 5], '', 'int k = 2', ['geo 49 int none(int k) {',
            'geo 58     return none(2) + exported(1) + third(1);'], []],
        [['geo', 45, 5], 'int v', 'int v, int w = 0', ['geo 45 int exported(int v, int w) {',
            'geo 58     return none() + exported(1, 0) + third(1);'],
            ['source/geo.cove:45:5: exported to C with [[export]], so C callers keep the old parameters']],
        // `Self` in an impl's list, at a kept parameter and at a new one.
        [['geo', 98, 14], 'const Self *other, int k', 'int k, const Self *other, const Self *third = nullptr',
            ['geo 92     bool same(int k, const Self *other, const Self *third) const {',
                'geo 98     return a.same(2, &b, nullptr);'], []],
        // A `=` in a parameter's comment is no default (spec 7.15).
        [['geo', 78, 5], 'int /* default=8 */ w', 'long w', ['geo 78 int commented(long w) {'], []],
        // A comment after the name is no part of it.
        [['geo', 82, 5], 'int w /* default=8 */', 'long w', ['geo 82 int trailed(long w) {'], []],
        // The box keeps a comment after the name, with its `=`.
        [['geo', 82, 5], 'int w /* default=8 */', 'long w /* default=8 */',
            ['geo 82 int trailed(long w /* default=8 */) {'], []],
        // A call holding a `//` comment that the change leaves as it is stays as it is in the checked text too.
        [['geo', 65, 5], 'int v', 'long v', ['geo 65 int retyped(long v) {'], []],
        [['geo', 34, 5], 'const T *shape, int by', 'const T *shape, int by, int off = 0',
            ['geo 34 int scaled<T: Area>(const T *shape, int by, int off) {',
                `main 15 ${t2Line.replace('scaled<Point>(&p, 4)', 'scaled<Point>(&p, 4, 0)')}`], []],
    ]) {
        const result = await changed(...at, box);
        assert.deepStrictEqual([result.shown, result.lines, result.dialogs, result.errors],
            [shown, [...lines].sort(), notes.length ? [notes.join('\n')] : [], []], `${at.join(' ')}: ${box}`);
    }
    assert.strictEqual(boxes.at(-1).title, "Change Signature of 'scaled'");
    assert.strictEqual(await boxes.at(-1).validateInput('const T *shape, int by, int off'),
        "'int off' is not a parameter of 'scaled': a new one needs the value calls pass, as 'int off = 0'; to rename " +
        'one, use Rename Symbol (F2).');
    assert.ok(!await boxes.at(-1).validateInput('int by, const T *shape'));
    const reordered = await changed('geo', 22, 23, 'int c, int a, int b');
    assert.strictEqual(reordered.edit.replaced.length, 4);
    assert.strictEqual(dialogs.at(-1).message, "Change the parameters of 'mix'? Check these places:");
    // Escape at the dialog or the box, or a box left as it was, applies nothing, and the last shows no dialog.
    for (const [box, answer, dialogCount] of [['int c, int a, int b', undefined, 1], [undefined, 'Change Signature', 0],
        ['int a, int b, int c', 'Change Signature', 0], ['int a,  int b, int c', 'Change Signature', 0]]) {
        const result = await changed('geo', 22, 23, box, answer);
        assert.deepStrictEqual([result.edit, result.dialogs.length, result.errors], [undefined, dialogCount, []],
            `${box} ${answer}`);
    }
    // A position the code action passes wins over the cursor.
    const [boxBefore, appliedBefore] = [boxes.length, appliedEdits.length];
    [boxAnswer, dialogAnswer] = ['int a', 'Change Signature'];
    await commands['cove.changeSignature']({ line: 25, character: 4 });
    assert.deepStrictEqual([boxes.length - boxBefore, appliedEdits.length - appliedBefore, boxes.at(-1).value],
        [1, 1, 'int a, int b']);
    for (const [at, box, text] of [
        [['geo', 22, 23], 'int a, int c', "'b' is still used at source/geo.cove:23:22"],
        [['main', 11, 11], 'int a', "'p' is not a function or method"],
        [['main', 16, 9], 'int a', 'declared outside this project'],
        [['geo_test', 6, 11], 'int a', 'declared outside this project'],
        [['main', 10, 5], '', 'entry point'],
        [['main', 4, 2], 'int a', 'Nothing cove indexed is here'],
        [['geo', 38, 5], 'int a', "Parameter 1 of 'nameless' has no name; name it first."],
        [['geo', 74, 5], 'int a', "'defaulted' has default arguments; change its signature by hand."],
        [['geo', 86, 5], 'int b, int a', 'The list at source/geo.cove:86:5 holds a // comment; change it by hand.'],
        // `int (*fp)(int) = dbl;` keeps the old type, which the function no longer converts to (spec 7.1).
        [['main', 14, 13], 'int v, int k = 1', /source\/main\.cove:13: cannot convert/],
        [['geo', 22, 23], 'int a, int b, int c, int d = 1 +', /source\/(main\.cove:14|geo_test\.cove:[67]):/],
    ]) {
        const result = await changed(...at, box);
        assert.strictEqual(result.edit, undefined, `${at.join(' ')}`);
        assert.strictEqual(result.errors.length, 1, `${at.join(' ')}: ${result.errors}`);
        if (typeof text === 'string') {
            assert.ok(result.errors[0].includes(text), `${at.join(' ')}: ${result.errors[0]}`);
        } else {
            assert.match(result.errors[0], text);
        }
    }
    // A list holding a `//` comment would comment out what follows once joined on one line: refused, in an unsaved
    // main.cove the indexes are checked against first.
    const commented = [...sigMain.slice(0, 13), '    int t = dbl(1) + mix(1, // one', '        2, 3) + first(n, next(&n));',
        ...sigMain.slice(14)].join('\n');
    vscode.workspace.textDocuments = [{ languageId: 'cove', isDirty: true,
        uri: { scheme: 'file', fsPath: `${sig}/source/main.cove` }, getText: () => commented }];
    const refusedComment = await changed('geo', 22, 23, 'int c, int a, int b');
    assert.deepStrictEqual([refusedComment.edit, refusedComment.errors.length], [undefined, 1]);
    assert.match(refusedComment.errors[0], /^The list at source\/main\.cove:14:22 holds a \/\/ comment/);
    vscode.workspace.textDocuments = [];
    await sigCheck(checkTarget(`${sig}/source/main.cove`));
    // Text typed in geo.cove while the box is open: the edits, from the text before, are refused before cove checks
    // them, which a cove that leaves a mark when it checks would show, and before the dialog.
    const marking = `${process.cwd()}/marking-cove`;
    fs.writeFileSync(marking, `#!/bin/sh\n[ "$2" = --extract ] || touch "${process.cwd()}/cove-ran"\n` +
        'exec "$COVE" "$@"\n', { mode: 0o755 });
    const typed = await changed('geo', 22, 23, () => {
        vscode.workspace.textDocuments = [{ languageId: 'cove', isDirty: true,
            uri: { scheme: 'file', fsPath: `${sig}/source/geo.cove` }, getText: () => `// typed\n${sigGeo.join('\n')}` }];
        covePath = marking;
        return 'int c, int a, int b';
    });
    covePath = process.env.COVE;
    vscode.workspace.textDocuments = [];
    assert.deepStrictEqual([typed.edit, typed.errors, typed.dialogs, fs.existsSync('cove-ran')], [undefined,
        ['The text changed while cove read it: try again.'], [], false]);
    // A cove older than the extension, which cannot read the list: refused, with no box.
    covePath = `${process.cwd()}/old-cove`;
    const older = await changed('main', 14, 13, 'int v, int k = 1');
    covePath = process.env.COVE;
    assert.deepStrictEqual([older.edit, older.shown, older.errors], [undefined, undefined,
        ['cove is older than this extension']]);
    // A cove that reads the lists and cannot check the changed text: the same edits, each to confirm.
    const reading = `${process.cwd()}/reading-cove`;
    fs.writeFileSync(reading, '#!/bin/sh\n[ "$2" = --extract ] || exit 2\nexec "$COVE" "$@"\n', { mode: 0o755 });
    covePath = reading;
    const unchecked = await changed('main', 14, 13, 'int v, int k = 1');
    covePath = process.env.COVE;
    assert.deepStrictEqual(unchecked.lines, ['geo 18 int twice(int v, int k) {',
        `main 14 ${tLine.replace('dbl(1)', 'dbl(1, 1)')}`]);
    assert.ok(unchecked.edit.replaced.every(e => e.meta?.needsConfirmation && e.meta.label.startsWith('Not checked by cove')));
    // The code action, on a function or method of the project only.
    const actions = (name, line, column) => refactorer.provideCodeActions(sigDoc(name),
        new vscode.Range(line - 1, column - 1, line - 1, column - 1));
    const [action] = actions('geo', 22, 23);
    assert.deepStrictEqual([action.title, action.kind, action.command.command, action.command.arguments],
        ["Change signature of 'mix'…", 'refactor.rewrite', 'cove.changeSignature', [{ line: 21, character: 22 }]]);
    assert.deepStrictEqual([actions('main', 16, 9), actions('main', 11, 11)], [[], []]);
    // A project whose check fails, by a call of `third` with an argument too many: the extension refuses a change of
    // `third`, naming the call; removing an argument that stores, as `n <<= 1`, reads a volatile object or holds a
    // macro is noted, by the effects of the index's `item` lines.
    const sigx = `${process.cwd()}/sigx`;
    const sigxFile = `${sigx}/source/main.cove`;
    fs.mkdirSync(`${sigx}/source`, { recursive: true });
    fs.writeFileSync(`${sigx}/cove.project`, '[project]\nname = "sigx"\n');
    fs.writeFileSync(`${sigx}/source/sigx.h`, '#define BAD(x) (x)->nope\n#define VREAD (*(volatile int *)16)\n' +
        '#define SEVEN 7\n');
    fs.writeFileSync(sigxFile, ['import c "sigx.h";', 'int third(int a) { return a; }', '// BAD, VREAD and SEVEN are',
        '// sigx.h\'s.', 'int first(int a, int b) {', '    return a;', '}', '', 'int main() {', '    volatile int v = 1;', '    int n = 1;',
        '    int t = first(1, v) + first(2, n <<= 1);',
        '    t = t + first(3, VREAD) + first(4, sizeof(n)) + first(5, (int)n) + first(6, SEVEN) + first(7, BAD(n));', '    return t + third(1, 2);', '}',
        ''].join('\n'));
    await sigCheck(checkTarget(sigxFile));
    const sigxChange = async (line, column, box) => {
        const before = [dialogs.length, errors.length];
        [boxAnswer, dialogAnswer] = [box, undefined];
        vscode.window.activeTextEditor = { document: { uri: { fsPath: sigxFile }, getText: () => fs.readFileSync(sigxFile,
            'utf8') }, selection: { active: { line: line - 1, character: column - 1 } } };
        await commands['cove.changeSignature']();
        return [dialogs.slice(before[0]).map(d => d.detail), errors.slice(before[1])];
    };
    assert.deepStrictEqual(await sigxChange(2, 5, 'int a, int b = 0'), [[],
        ["The call at source/main.cove:14:16 passes 2 arguments, where 'third' takes 1."]]);
    // A macro is noted by its expansion as libclang reads it, one C rejects as one whose effects cove cannot tell;
    // `sizeof`, a cast and a constant macro change nothing.
    assert.deepStrictEqual(await sigxChange(5, 5, 'int a'), [["source/main.cove:12:22: removes the argument 'v', which " +
        "may have side effects\nsource/main.cove:12:36: removes the argument 'n <<= 1', which may have side effects\n" +
        "source/main.cove:13:22: removes the argument 'VREAD', which may have side effects\n" +
        "source/main.cove:13:99: removes the argument 'BAD(n)', which holds a macro whose effects cove cannot tell, so " +
        'it may have side effects'], []]);
}).then(async () => {
    // Extract variable (extract.js): the code action on a selection; then, against the real cove and the project `ext`
    // of test_extract.sh, the edit of a whole expression and the rename box after it, and the refusals of the check of
    // the edited text, of the query and of a workspace not trusted.
    const { registerExtract } = require(`${process.env.EXT}/extract.js`);
    registerExtract({ subscriptions: [] });
    const ext = `${process.cwd()}/ext`;
    fs.mkdirSync(`${ext}/source`, { recursive: true });
    fs.writeFileSync(`${ext}/cove.project`, '[project]\nname = "ext"\n');
    fs.writeFileSync(`${ext}/source/main.cove`, String.raw`import std::libc::io;
import std::string { Str };

int spare = 0;

struct Point {
    int x;
    int y;
}

impl Point {
    int area() const {
        int w = self.x;
        int h = self.y;
        return w * h;
    }

    void grow(int by) {
        self.x += by;
        self.y += by;
    } // end grow
}

size_t width(Str s) {
    return s.len;
}

T first<T>(T a, T b) {
    return a;
}

int twice(int v) {
    return 2 * v;
}

int main() {
    Point p = { 2, 3 };
    int total = 0;
    char buf[16];
    for (int i = 0; i < 3; i++) {
        total += p.x * i;
        if (total > 4) {
            break;
        }
    }
    if (total > 100)
        total = p.y * 2;
    p.grow(1);
    io::snprintf(buf, sizeof buf, "%d", total);
    [[inline]] int t = twice(2);
    io::printf("%s %d\n", buf, p.area() + (int)width("ab") + first<int>(t, 0));
    return total > 0 && p.y > 1 ? 0 : (int)sizeof(p.x * 2);
} // end main
`);
    // An open document of main.cove, whose text the edits change as VS Code's would.
    const extDoc = { languageId: 'cove', isDirty: false, version: 1,
        uri: { scheme: 'file', fsPath: `${ext}/source/main.cove` } };
    extDoc.text = fs.readFileSync(extDoc.uri.fsPath, 'utf8');
    extDoc.getText = () => extDoc.text;
    extDoc.positionAt = offset => {
        const before = extDoc.text.slice(0, offset).split('\n');
        return { line: before.length - 1, character: before.at(-1).length };
    };
    extDoc.offsetAt = position => extDoc.text.split('\n').slice(0, position.line)
        .reduce((at, line) => at + line.length + 1, position.character);
    const applyEdit = vscode.workspace.applyEdit;
    vscode.workspace.applyEdit = edit => {
        for (const e of [...edit.replaced].reverse()) {
            const at = [extDoc.offsetAt({ line: e.at[0], character: e.at[1] }),
                extDoc.offsetAt({ line: e.at[2], character: e.at[3] })];
            extDoc.text = extDoc.text.slice(0, at[0]) + e.text + extDoc.text.slice(at[1]);
        }
        return applyEdit(edit);
    };
    vscode.workspace.textDocuments = [extDoc];
    // Extract the selection of `selected`, from 1, as the code action's command runs it, with the editor showing the
    // document: the edit applied, if any, the errors shown and the commands run since.
    const extract = async selected => {
        const before = [errors.length, appliedEdits.length, executed.length];
        const start = extDoc.text.indexOf(selected);
        const range = new vscode.Range(extDoc.positionAt(start), extDoc.positionAt(start + selected.length));
        const [action] = extractor.provideCodeActions(extDoc, range);
        vscode.window.activeTextEditor = { document: extDoc, selection: null };
        await commands[action.command.command](...action.command.arguments);
        return { edit: appliedEdits[before[1]], errors: errors.slice(before[0]), executed: executed.slice(before[2]) };
    };
    const original = extDoc.text;
    const offered = extractor.provideCodeActions(extDoc, new vscode.Range(2, 4, 2, 7));
    assert.deepStrictEqual(offered.map(action => [action.title, action.kind, action.command.command]), [
        ['Extract variable', 'refactor.extract.variable', 'cove.extractVariable'],
        ['Extract function', 'refactor.extract.function', 'cove.extractFunction']]);
    assert.deepStrictEqual(extractor.provideCodeActions(extDoc, new vscode.Range(2, 4, 2, 4)), []);
    // One edit from the statement to the selection's end, then the rename box on the new name where the selection was.
    const line = original.split('\n').findIndex(text => text.includes('total += p.x * i'));
    const made = await extract('p.x * i');
    assert.deepStrictEqual([made.errors, made.edit.replaced.map(e => [e.at, e.text])], [[],
        [[[line, 8, line, 24], 'auto value = p.x * i;\n        total += value']]]);
    assert.deepStrictEqual([made.executed, { ...vscode.window.activeTextEditor.selection.active }],
        [[['editor.action.rename']], { line: line + 1, character: 17 }]);
    // An `[[inline]]` statement: refused by the query, before the check of the edited text could find it left with
    // no Cove call to inline.
    extDoc.text = original;
    const inlined = await extract('twice(2)');
    assert.deepStrictEqual([inlined.edit, inlined.errors], [undefined, ["The statement is marked '[[inline]]': " +
        'extracting from it could change which calls are inlined (spec 7.5).']]);
    // The query's refusal, and a workspace not trusted, where no cove runs.
    const literal = await extract('"ab"');
    assert.deepStrictEqual([literal.edit, literal.errors],
        [undefined, ['This string literal becomes a Str only where it is written (spec 7.7).']]);
    // Text typed while the edited text is checked: the edit, from the text before, is refused.
    const mark = spawned.length;
    const { getText } = extDoc;
    extDoc.getText = (...range) => `${spawned.length > mark + 1 ? ' ' : ''}${getText.apply(extDoc, range)}`;
    const typed = await extract('p.x * i');
    extDoc.getText = getText;
    assert.deepStrictEqual([typed.edit, typed.errors], [undefined, ['The text changed while cove read it: try again.']]);
    vscode.workspace.isTrusted = false;
    const spawns = spawned.length;
    const untrusted = await extract('p.x * i');
    vscode.workspace.isTrusted = true;
    assert.deepStrictEqual([untrusted.edit, untrusted.errors.length, spawned.length], [undefined, 1, spawns]);
    assert.match(untrusted.errors[0], /trusted/);
    // Extract function (extract.js): the loop selected from the start of its line to the end of the line of its `}`
    // becomes a call, and a `static void` function after main's `}` holds it, its locals by pointer; then the rename
    // box on the call's name. The query's refusal, and a selection that ends inside a statement.
    // Run Extract function on the text from `from` to `to`, each found from 1, as the code action's command does.
    const outline = async (from, to) => {
        const before = [errors.length, appliedEdits.length, executed.length];
        const start = extDoc.text.indexOf(from);
        const range = new vscode.Range(extDoc.positionAt(start), extDoc.positionAt(extDoc.text.indexOf(to) + to.length));
        const action = extractor.provideCodeActions(extDoc, range)[1];
        vscode.window.activeTextEditor = { document: extDoc, selection: null };
        await commands[action.command.command](...action.command.arguments);
        return { edit: appliedEdits[before[1]], errors: errors.slice(before[0]), executed: executed.slice(before[2]) };
    };
    extDoc.text = original;
    const loop = original.split('\n').findIndex(text => text.includes('for (int i = 0'));
    const lifted = await outline('    for (int i', '            break;\n        }\n    }');
    assert.deepStrictEqual([lifted.errors, lifted.executed], [[], [['editor.action.rename']]]);
    assert.ok(extDoc.text.includes('    char buf[16];\n    helper(&p, &total);\n    if (total > 100)'), extDoc.text);
    assert.ok(extDoc.text.endsWith(`} // end main

static void helper(Point *p, int *total) {
    for (int i = 0; i < 3; i++) {
        (*total) += (*p).x * i;
        if ((*total) > 4) {
            break;
        }
    }
}
`), extDoc.text);
    assert.deepStrictEqual({ ...vscode.window.activeTextEditor.selection.active }, { line: loop, character: 4 });
    extDoc.text = original;
    const method = await outline('self.x += by;', 'self.y += by;');
    assert.deepStrictEqual([method.edit, method.errors], [undefined, ['Extracting a function from an impl is not '
        + 'supported yet: Cove has no private impl members (spec 9).']]);
    const partial = await outline('p.grow(1);', 'io::snprintf(buf');
    assert.deepStrictEqual([partial.edit, partial.errors], [undefined, ['Select whole statements of one block.']]);
    // A parameter declared as an array of arrays is a pointer to an array, so by pointer it is `int (**m)[2]`; the
    // extracted program builds with tests/run.sh's strict C flags and runs as before.
    const fill = 'void fill(int m[][2], int n) {\n    for (int i = 0; i < n; i++) {\n        m[i][0] = i;\n' +
        '        m = m + 0;\n    }\n}\n\nint main() {\n    int a[3][2] = {};\n    fill(a, 3);\n    return a[2][0] - 2;\n}\n';
    fs.writeFileSync(extDoc.uri.fsPath, fill);
    extDoc.text = fill;
    const pointed = await outline('m[i][0] = i;', 'm = m + 0;');
    fs.writeFileSync(extDoc.uri.fsPath, original);
    assert.deepStrictEqual(pointed.errors, []);
    assert.ok(extDoc.text.includes('        helper(&m, i);\n') && extDoc.text.includes('}\n\nstatic void helper(int ' +
        '(**m)[2], int i) {\n    (*m)[i][0] = i;\n    (*m) = (*m) + 0;\n}\n\nint main'), extDoc.text);
    fs.mkdirSync('extracted');
    fs.writeFileSync('extracted/fill.cove', extDoc.text);
    const strict = ['-pedantic-errors', '-Werror', '-Wall', '-Wextra', '-Wstrict-prototypes', '-Wmissing-prototypes',
        '-Wmissing-declarations', '-Wold-style-definition', '-Wredundant-decls', '-Wcast-qual', '-Wwrite-strings',
        '-Wundef', '-Wformat=2'].flatMap(flag => ['--cflag', flag]);
    const built = childProcess.spawnSync(process.env.COVE, ['run', ...strict, 'extracted/fill.cove'], { cwd: '.' });
    assert.strictEqual(built.status, 0, built.stderr.toString());
    // Variables the statements declare and later code uses: three come back through a destructuring, the rename box on
    // the call's name there; one with a function pointer's declarator; and one that a call in the statements gets the
    // address of, which a notification after the edit names. The program builds and runs as before. In VS Code, by
    // hand: the rename box opens on the name after `=`, and the notification leaves it open.
    const returning = ['import std::list { List };', '', 'int add(int a, int b) {', '    return a + b;', '}', '',
        'int main() {', '    int base = 3;', '    int w = base * 2;', '    const int h = w + 1;', '    int pad = h - w;',
        '    int (*cmp)(int, int) = add;', '    List<int> xs = {};', '    (void)xs.push(1);',
        '    return cmp(w * h, pad) + (int)xs.len();', '}', ''].join('\n');
    fs.writeFileSync(extDoc.uri.fsPath, returning);
    extDoc.text = returning;
    const told = infos.length;
    const three = await outline('int w = base * 2;', 'int pad = h - w;');
    assert.deepStrictEqual([three.errors, three.executed, infos.length], [[], [['editor.action.rename']], told]);
    assert.ok(extDoc.text.includes('    int base = 3;\n    int w, const int h, int pad = helper(base);\n'), extDoc.text);
    assert.ok(extDoc.text.endsWith(`}

static (int, int, int) helper(int base) {
    int w = base * 2;
    const int h = w + 1;
    int pad = h - w;
    return w, h, pad;
}
`), extDoc.text);
    assert.deepStrictEqual({ ...vscode.window.activeTextEditor.selection.active }, { line: 8, character: 34 });
    // The query checks the text of the file, which the next extraction starts from.
    fs.writeFileSync(extDoc.uri.fsPath, extDoc.text);
    const pointer = await outline('int (*cmp)', ' = add;');
    assert.deepStrictEqual([pointer.errors, infos.length], [[], told]);
    assert.ok(extDoc.text.includes('    int (*cmp)(int, int) = helper2();\n') &&
        extDoc.text.includes('\n\nstatic int (*helper2())(int, int) {\n    int (*cmp)(int, int) = add;\n    return cmp;\n}\n'),
        extDoc.text);
    fs.writeFileSync(extDoc.uri.fsPath, extDoc.text);
    const listed = await outline('List<int> xs', '(void)xs.push(1);');
    assert.deepStrictEqual([listed.errors, infos.slice(told)], [[], ['The new function returns copies. If a call in it '
        + "keeps the address of 'xs', that address is invalid once the function returns."]]);
    assert.ok(extDoc.text.includes('    List<int> xs = helper3();\n') && extDoc.text.includes('static List<int> helper3() {'),
        extDoc.text);
    fs.writeFileSync(extDoc.uri.fsPath, original);
    const statuses = [returning, extDoc.text].map((text, i) => {
        fs.writeFileSync(`extracted/returning${i}.cove`, text);
        const run = childProcess.spawnSync(process.env.COVE, ['run', ...strict, `extracted/returning${i}.cove`]);
        return [run.status, run.stderr.toString()];
    });
    assert.deepStrictEqual(statuses, [[44, ''], [44, '']]);
    // Declarations that start the selection and cannot move stay before the call, with the comments up to the first
    // statement that moves, and only the statements after them become the function's body.
    const staying = ['import std::list { List };', '', 'int main() {', '    char buf[4] = "abc"; // the text',
        '    // its bytes', '    List<int> xs = {};', '    for (char *c = buf; *c != 0; c++) {',
        '        (void)xs.push(*c);', '    }', '    return (int)xs.len();', '}', ''].join('\n');
    fs.writeFileSync(extDoc.uri.fsPath, staying);
    extDoc.text = staying;
    const stayed = await outline('char buf', '(void)xs.push(*c);\n    }');
    assert.deepStrictEqual([stayed.errors, stayed.executed], [[], [['editor.action.rename']]]);
    assert.strictEqual(extDoc.text, `import std::list { List };

int main() {
    char buf[4] = "abc"; // the text
    // its bytes
    List<int> xs = helper(&buf);
    return (int)xs.len();
}

static List<int> helper(char (*buf)[4]) {
    List<int> xs = {};
    for (char *c = (*buf); *c != 0; c++) {
        (void)xs.push(*c);
    }
    return xs;
}
`);
    assert.deepStrictEqual({ ...vscode.window.activeTextEditor.selection.active }, { line: 5, character: 19 });
    fs.writeFileSync(extDoc.uri.fsPath, original);
    const stayStatuses = [staying, extDoc.text].map((text, i) => {
        fs.writeFileSync(`extracted/staying${i}.cove`, text);
        const run = childProcess.spawnSync(process.env.COVE, ['run', ...strict, `extracted/staying${i}.cove`]);
        return [run.status, run.stderr.toString()];
    });
    assert.deepStrictEqual(stayStatuses, [[3, ''], [3, '']]);
    // An array length that names a constant of the function is its number in the new function's parameter.
    const sized = ['int main() {', '    constexpr int N = 4;', '    char buf[N] = {};',
        '    for (int i = 0; i < N; i++) {', '        buf[i] = (char)(i + 1);', '    }',
        '    return buf[3] + (int)sizeof buf;', '}', ''].join('\n');
    fs.writeFileSync(extDoc.uri.fsPath, sized);
    extDoc.text = sized;
    const counted = await outline('for (int i', '(char)(i + 1);\n    }');
    assert.deepStrictEqual([counted.errors, counted.executed], [[], [['editor.action.rename']]]);
    assert.strictEqual(extDoc.text, `int main() {
    constexpr int N = 4;
    char buf[N] = {};
    helper(N, &buf);
    return buf[3] + (int)sizeof buf;
}

static void helper(const int N, char (*buf)[4]) {
    for (int i = 0; i < N; i++) {
        (*buf)[i] = (char)(i + 1);
    }
}
`);
    fs.writeFileSync(extDoc.uri.fsPath, original);
    const sizedStatuses = [sized, extDoc.text].map((text, i) => {
        fs.writeFileSync(`extracted/sized${i}.cove`, text);
        const run = childProcess.spawnSync(process.env.COVE, ['run', ...strict, `extracted/sized${i}.cove`]);
        return [run.status, run.stderr.toString()];
    });
    assert.deepStrictEqual(sizedStatuses, [[8, ''], [8, '']]);
    // Inline variable (extract.js), from a real index of the project: offered on a local variable's name, at its
    // declaration and its uses, and nowhere else; then the edits its command makes, without a rename box.
    extDoc.text = original;
    require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] }).update(checkTarget(extDoc.uri.fsPath),
        childProcess.execFileSync(process.env.COVE, ['check', '--index'], { maxBuffer: indexBytes, cwd: ext }).toString());
    // The action offered at the first `selected`, from 1, `skip` characters in.
    const offer = (selected, skip = 0) => inliner.provideCodeActions(extDoc,
        new vscode.Range(...Array(2).fill(extDoc.positionAt(extDoc.text.indexOf(selected) + skip))));
    assert.deepStrictEqual(['w = self', 'w * h', 'h;', 'spare', 'by)', 'twice', 'area', ' int w', 'self.x']
        .map(at => offer(at).map(action => [action.title, action.kind, action.command.command]).flat()),
        [...Array(3).fill(['Inline variable', 'refactor.inline', 'cove.inlineVariable']), ...Array(6).fill([])]);
    // Inline the variable at `selected` in `text`, checked under the name of main.cove, by the action's command.
    const inline = async (selected, text = extDoc.text) => {
        const before = [errors.length, appliedEdits.length, executed.length];
        fs.writeFileSync(extDoc.uri.fsPath, text);
        extDoc.text = text;
        vscode.window.activeTextEditor = { document: extDoc, selection: null };
        await commands['cove.inlineVariable'](extDoc.uri, extDoc.positionAt(text.indexOf(selected)));
        return [errors.slice(before[0]), appliedEdits.length - before[1], executed.length - before[2]];
    };
    assert.deepStrictEqual(await inline('w * h'), [[], 1, 0]);
    assert.strictEqual(extDoc.text, original.replace('        int w = self.x;\n', '').replace('w * h', 'self.x * h'));
    // What shares the declaration's line stays, and its blanks at an end of the line go; text before it that is no
    // ASCII moves cove's offsets, which count bytes.
    const lines = body => `int main() {\n    int n = 3; // \u00e9\u{1F600}\n${body}    return n;\n}\n`;
    for (const [body, left] of [
        ['    int x = n; // note\n    n = x;\n', '    // note\n    n = n;\n'],
        ['    int x = n; n = x;\n', '    n = n;\n'],
        ['    n += 1; int x = n;\n    n = x;\n', '    n += 1;\n    n = n;\n'],
        ['    int x = n +\n        1;\n    n = x * 2;\n', '    n = (n +\n        1) * 2;\n'],
    ]) {
        assert.deepStrictEqual([await inline('x = n', lines(body)), extDoc.text], [[[], 1, 0], lines(left)]);
    }
    // The query's refusal, the check's of the edited text, and a workspace not trusted, where no cove runs.
    assert.deepStrictEqual(await inline('x = n', lines('    int x = n;\n    x += 1;\n')),
        [["'x' is assigned again on line 4."], 0, 0]);
    const [decided, ...unchanged] = await inline('l = 7', 'T max<T>(T a, T b) {\n    (void)b;\n    return a;\n}\n\n' +
        'int main() {\n    long l = 7;\n    return (int)max(l, 2);\n}\n');
    assert.deepStrictEqual(unchanged, [0, 0]);
    assert.match(decided[0], /main\.cove:7: .*'T'/);
    vscode.workspace.isTrusted = false;
    const quiet = spawned.length;
    assert.deepStrictEqual([await inline('w * h', original), spawned.length], [[['This refactoring runs cove, which waits '
        + 'until the workspace is trusted.'], 0, 0], quiet]);
    vscode.workspace.isTrusted = true;
    // Programs whose variables are inlined one after another build with the strict flags and print what they printed.
    const programs = [
        [['scaled = ', 'low = ', 'big = '], `import std::libc::io;

struct Reading {
    int value;
    unsigned level : 3;
}

int main() {
    Reading r = { 21, 2 };
    int scaled = r.value * 2;
    unsigned low = r.level;
    bool big = scaled > 40;
    if (big && low - 3 > 0) {
        io::printf("%d\\n", scaled);
    }
    return 0;
}
`],
        [['last = ', 'text = '], `import std::libc::io;
import std::list { List };

int main() {
    List<int> xs = {};
    (void)xs.push(4);
    size_t last = xs.len();
    const char *text = "n = %zu\\n";
    io::printf("%zu %zu\\n", last, sizeof text);
    return 0;
}
`],
        [['half = ', 'limit = ', 'turn = '], `import std::libc::io;

int main() {
    int n = 7;
    double half = n / 2;
    int limit = n - 4;
    for (int i = 0; i < limit; i++) {
        int turn = i * 2;
        io::printf("%g %d\\n", half / 2, -turn);
    }
    return 0;
}
`]];
    const outputs = [];
    for (const [i, [names, text]] of programs.entries()) {
        extDoc.text = text;
        for (const name of names) {
            assert.deepStrictEqual(await inline(name), [[], 1, 0]);
        }
        outputs.push([text, extDoc.text].map((version, part) => {
            fs.writeFileSync(`extracted/inlined${i}${part}.cove`, version);
            const run = childProcess.spawnSync(process.env.COVE, ['run', ...strict, `extracted/inlined${i}${part}.cove`]);
            return [run.status, run.stdout.toString(), run.stderr.toString()];
        }));
    }
    fs.writeFileSync(extDoc.uri.fsPath, original);
    outputs.forEach(([before, after]) => assert.deepStrictEqual(after, before));
    assert.deepStrictEqual(outputs.map(([before]) => before),
        [[0, '42\n', ''], [0, '1 8\n', ''], [0, '1.5 0\n1.5 -2\n1.5 -4\n', '']]);
    vscode.workspace.applyEdit = applyEdit;
    vscode.workspace.textDocuments = [];
}).then(async () => {
    // Import lists, against real checks of the project `lists`: inside an import's `{ }`, the names the list can name,
    // what `m::name` reaches without statics outside a test file, `_` names of another file, `__` names and the names
    // the list holds, `*` while it holds none, each inserted bare; nothing after `as`. For a module the stored index
    // does not load, from one check of the text with the list taken out, kept until the next index, none untrusted.
    // A list that gets no names holds one item, kind Issue, that says why as its detail and inserts nothing.
    const { listAt } = require(`${process.env.EXT}/completion.js`);
    const lists = `${process.cwd()}/lists`;
    fs.mkdirSync(`${lists}/source/shapes`, { recursive: true });
    fs.writeFileSync(`${lists}/cove.project`, '[project]\nname = "lists"\n');
    fs.writeFileSync(`${lists}/source/geo.cove`, 'struct Point {\n    int x;\n}\n\nint area(int w) {\n    return w;\n}\n');
    fs.writeFileSync(`${lists}/source/shapes.h`, '#define SHAPES_MAX 8\nint __low(void);\n');
    fs.writeFileSync(`${lists}/source/shapes.cove`, ['import c "shapes.h" { __low };', 'import shapes::extra;',
        'export shapes::extra;', 'export c "shapes.h";', '', 'struct Circle {', '    int r;', '}', '', 'int area(int w) {', '    return w;', '}', '',
        'static int hidden;', 'int _private;', ''].join('\n'));
    fs.writeFileSync(`${lists}/source/shapes/extra.cove`, 'int make(void) {\n    return 1;\n}\n');
    // A module only the test build loads, as its test file imports it.
    fs.writeFileSync(`${lists}/source/helper.cove`, 'int one(void) {\n    return 1;\n}\n');
    fs.writeFileSync(`${lists}/source/helper_test.cove`, 'import helper;\nimport std::test;\n' +
        'import fixtures_test;\n\n[[test]] void ones() {\n    test::check(helper::one() == 1);\n}\n');
    // A helper module for tests, a test file without tests, which helper_test.cove imports (spec 7.8).
    fs.writeFileSync(`${lists}/source/fixtures_test.cove`, 'int seven(void) {\n    return 7;\n}\n');
    const listsFile = `${lists}/source/main.cove`;
    const listsSaved = ['import geo;', '', 'int main() {', '    return 0;', '}', ''];
    fs.writeFileSync(listsFile, listsSaved.join('\n'));
    vscode.workspace.textDocuments = [];
    const listsStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
    listsStore.update(checkTarget(listsFile), childProcess.execFileSync(process.env.COVE, ['check', '--index'],
        { maxBuffer: indexBytes, cwd: lists }).toString());
    listsStore.update(checkTarget(`${lists}/source/helper_test.cove`), childProcess.execFileSync(process.env.COVE,
        ['check', '--tests', '--index'], { maxBuffer: indexBytes, cwd: lists }).toString());
    // The document with `lines` from line 2 on in place of line 2 (or of line 1 with `first`), `‸` the cursor.
    const listDoc = (lines, first = false) => {
        const typed = lines.map(text => text.replace('‸', ''));
        const all = first ? [...typed, ...listsSaved.slice(1)] : [listsSaved[0], ...typed, ...listsSaved.slice(2)];
        const cursor = lines.findIndex(text => text.includes('‸'));
        const at = { line: (first ? 0 : 1) + cursor, character: lines[cursor].indexOf('‸') };
        return { document: { uri: { fsPath: listsFile }, getText: () => all.join('\n'), lineAt: n => ({ text: all[n] }) },
            at };
    };
    const listItems = async (lines, first) => {
        const { document, at } = listDoc(lines, first);
        return (await completer.provideCompletionItems(document, at)) ?? [];
    };
    const listLabels = async (lines, first) => (await listItems(lines, first)).map(i => i.label).sort();
    const reasonOf = items => (items.length === 1 && items[0].kind === 'Issue' ? items[0].detail : null);
    const listReason = async (lines, first) => reasonOf(await listItems(lines, first));
    assert.deepStrictEqual(await listLabels(['import shapes { ‸ }']), ['*', 'Circle', 'SHAPES_MAX', 'area', 'make']);
    assert.deepStrictEqual(await listLabels(['import shapes { area, ‸ }']), ['Circle', 'SHAPES_MAX', 'make']);
    assert.deepStrictEqual(await listLabels(['import shapes { ‸ , area }']), ['Circle', 'SHAPES_MAX', 'make']);
    assert.deepStrictEqual(await listLabels(['import shapes { area as ‸ }']), []);
    assert.deepStrictEqual(await listLabels(['import shapes {', '    area,', '    ‸', '}']),
        ['Circle', 'SHAPES_MAX', 'make']);
    const chosen = new Map((await listItems(['import shapes { ‸ }'])).map(i => [i.label, i]));
    assert.deepStrictEqual([chosen.get('area').insertText, chosen.get('Circle').insertText, chosen.get('area').detail],
        ['area', 'Circle', 'int area(int w)']);
    covePath = `${process.cwd()}/no-such-cove`;
    assert.deepStrictEqual(await listLabels(['import shapes { ‸ }']), ['*', 'Circle', 'SHAPES_MAX', 'area', 'make']);
    assert.deepStrictEqual(await listLabels(['import geo { ‸ }'], true), ['*', 'Point', 'area']);
    covePath = process.env.COVE;
    assert.ok((await listReason(['import nothing { ‸ }'])).startsWith("main.cove:2: cannot find module 'nothing'"));
    const nothing = await listItems(['import nothing { ‸ }']);
    const nothingAt = listDoc(['import nothing { ‸ }']).at;
    const [{ label, insertText, range }] = nothing;
    assert.deepStrictEqual([label, insertText.value, range.start, range.end],
        ["Cove cannot list the names of 'nothing'", '', nothingAt, nothingAt]);
    // A file no build loads: its imports are never loaded, so its list gets no names, not even `*`, and says why.
    const looseLines = ['import shapes {  }', ''];
    const looseDoc = { uri: { fsPath: `${lists}/source/loose.cove` }, getText: () => looseLines.join('\n'),
        lineAt: n => ({ text: looseLines[n] }) };
    assert.strictEqual(reasonOf(await completer.provideCompletionItems(looseDoc, { line: 0, character: 16 })),
        'no build loads loose.cove, so no check reads its imports');
    // A file only the test build loads: the extra check is the test build's, whose index answers.
    const helperLines = ['import shapes {  }', '', 'int one(void) {', '    return 1;', '}', ''];
    const helperDoc = { uri: { fsPath: `${lists}/source/helper.cove` }, getText: () => helperLines.join('\n'),
        lineAt: n => ({ text: helperLines[n] }) };
    const helperItems = await completer.provideCompletionItems(helperDoc, { line: 0, character: 16 });
    assert.deepStrictEqual(helperItems.map(i => i.label).sort(), ['*', 'Circle', 'SHAPES_MAX', 'area', 'make']);
    // A new index drops the kept check: none runs untrusted, and a trusted one runs again. A check that printed no
    // index, as when cove cannot start, is not kept, so the next Ctrl+Space checks again. The extra check runs for each
    // build of the file in turn, its own first, until one loads the document.
    listsStore.update(checkTarget(listsFile), childProcess.execFileSync(process.env.COVE, ['check', '--index'],
        { maxBuffer: indexBytes, cwd: lists }).toString());
    vscode.workspace.isTrusted = false;
    const listSpawns = spawned.length;
    assert.strictEqual(await listReason(['import shapes { ‸ }']), 'Cove runs no check until the workspace is trusted');
    vscode.workspace.isTrusted = true;
    assert.strictEqual(spawned.length, listSpawns);
    covePath = `${process.cwd()}/no-such-cove`;
    assert.ok((await listReason(['import shapes { ‸ }'])).includes('ENOENT'));
    assert.strictEqual(spawned.length, listSpawns + 2);
    covePath = process.env.COVE;
    // An error elsewhere in the text stops the extra check of the program before its index: its first error is the
    // reason, and that check is not kept; the test build's, whose index does not hold main.cove, is.
    assert.strictEqual(await listReason(['import shapes { ‸ }', 'int x = ;']),
        "main.cove:3: expected an expression, found ';'");
    assert.strictEqual(spawned.length, listSpawns + 4);
    assert.strictEqual(await listReason(['import shapes { ‸ }', 'int x = ;']),
        "main.cove:3: expected an expression, found ';'");
    assert.strictEqual(spawned.length, listSpawns + 5);
    // An error that stops nothing before the one that stops the check, a `__` name: the reason is the stopping one.
    assert.strictEqual(await listReason(['import shapes { ‸ }', 'int a__b;', 'int x = ;']),
        "main.cove:4: expected an expression, found ';'");
    assert.strictEqual(spawned.length, listSpawns + 6);
    // An unclosed list ends at the cursor's line, not at the `}` of main's body below it.
    assert.deepStrictEqual(await listLabels(['import shapes { ‸']), ['*', 'Circle', 'SHAPES_MAX', 'area', 'make']);
    assert.strictEqual(spawned.length, listSpawns + 7);
    // With cove.checkOnSave off no check runs, the extra one neither, and the list says so.
    checkOnSave = false;
    assert.strictEqual(await listReason(['import shapes { ‸ }']), 'cove.checkOnSave is off, so no check runs');
    assert.strictEqual(spawned.length, listSpawns + 7);
    checkOnSave = true;
    // With no index for the file's builds, the extra check still runs and answers. A file only the test build loads,
    // while only the program's index is stored, gets its names for a module neither index loads from the test build's
    // extra check, after the program's, which leaves the file out.
    const nolists = `${process.cwd()}/nolists`;
    fs.mkdirSync(`${nolists}/source`, { recursive: true });
    fs.writeFileSync(`${nolists}/cove.project`, '[project]\nname = "nolists"\n');
    fs.writeFileSync(`${nolists}/source/main.cove`, 'import shapes;\n\nint main() {\n    return 0;\n}\n');
    fs.writeFileSync(`${nolists}/source/shapes.cove`, 'int area(int w) {\n    return w;\n}\n');
    fs.writeFileSync(`${nolists}/source/extra.cove`, 'int make(void) {\n    return 1;\n}\n');
    fs.writeFileSync(`${nolists}/source/helper.cove`, 'int one(void) {\n    return 1;\n}\n');
    fs.writeFileSync(`${nolists}/source/helper_test.cove`, 'import helper;\nimport std::test;\n\n' +
        '[[test]] void ones() {\n    test::check(helper::one() == 1);\n}\n');
    const nolistsItems = async (name, lines) => {
        const doc = { uri: { fsPath: `${nolists}/source/${name}` }, getText: () => lines.join('\n'),
            lineAt: n => ({ text: lines[n] }) };
        const items = await completer.provideCompletionItems(doc, { line: 0, character: 16 });
        return items.map(i => i.label).sort();
    };
    assert.deepStrictEqual(await nolistsItems('main.cove', ['import shapes {  }', '', 'int main() {', '    return 0;',
        '}', '']), ['*', 'area']);
    assert.strictEqual(spawned.length, listSpawns + 8);
    listsStore.update(checkTarget(`${nolists}/source/main.cove`), childProcess.execFileSync(process.env.COVE,
        ['check', '--index'], { maxBuffer: indexBytes, cwd: nolists }).toString());
    assert.deepStrictEqual(await nolistsItems('helper.cove', ['import extra {  }', '', 'int one(void) {',
        '    return 1;', '}', '']), ['*', 'make']);
    assert.strictEqual(spawned.length, listSpawns + 10);
    // The program's extra check, kept, leaves helper.cove out; the test build's stops at an error in its test file,
    // which is the reason, as that build may load helper.cove.
    const nolistsTest = `${nolists}/source/helper_test.cove`;
    const nolistsTestText = fs.readFileSync(nolistsTest, 'utf8');
    fs.writeFileSync(nolistsTest, `${nolistsTestText}int x = ;\n`);
    const helperReason = async () => {
        const lines = ['import extra {  }', '', 'int one(void) {', '    return 1;', '}', ''];
        const doc = { uri: { fsPath: `${nolists}/source/helper.cove` }, getText: () => lines.join('\n'),
            lineAt: n => ({ text: lines[n] }) };
        return reasonOf(await completer.provideCompletionItems(doc, { line: 0, character: 16 }));
    };
    assert.strictEqual(await helperReason(), "helper_test.cove:7: expected an expression, found ';'");
    assert.strictEqual(spawned.length, listSpawns + 11);
    fs.writeFileSync(nolistsTest, nolistsTestText);
    // A loaded test helper module, which its importable line marks as a test file, gets its names from the index.
    const fixturesLines = ['import helper;', 'import std::test;', 'import fixtures_test {  }', '',
        '[[test]] void ones() {', '    test::check(helper::one() == 1);', '}', ''];
    const fixturesDoc = { uri: { fsPath: `${lists}/source/helper_test.cove` }, getText: () => fixturesLines.join('\n'),
        lineAt: n => ({ text: fixturesLines[n] }) };
    const fixturesItems = await completer.provideCompletionItems(fixturesDoc, { line: 2, character: 23 });
    assert.deepStrictEqual(fixturesItems.map(i => i.label).sort(), ['*', 'seven']);
    assert.strictEqual(spawned.length, listSpawns + 11);
    // A list in a block comment, which listAt reads as text: the extra check loads the document but not the module.
    assert.strictEqual(await listReason(['/*', 'import shapes::extra { ‸ }', '*/']),
        "the check of main.cove does not load 'shapes::extra'");
    assert.strictEqual(spawned.length, listSpawns + 12);
    // listAt: the statement without its list, where it ends, and none outside a list.
    const listOf = (lines, first) => {
        const { document, at } = listDoc(lines, first);
        return listAt(document, at);
    };
    assert.strictEqual(listOf(['import shapes { ‸ }']).statement, 'import shapes;');
    assert.strictEqual(listOf(['export { ‸ }']), null);
    assert.strictEqual(listOf(['import shapes {', '    area,', '    ‸', '}']).end, 4);
    assert.strictEqual(listOf(['import shapes { ‸']).end, 1);
    assert.strictEqual(listOf(['import std::io;‸']), null);
    assert.strictEqual(listOf(['int f() {', '    ‸', '}']), null);
}).then(async () => {
    // Format Document (format.js), against the real cove: the unsaved text formatted as one edit of the changed middle,
    // no edit for formatted text, a file alone, a warning, and the messages of a workspace not trusted and of a syntax
    // error.
    const { registerFormatting } = require(`${process.env.EXT}/format.js`);
    registerFormatting({ subscriptions: [] });
    const fmtp = `${process.cwd()}/fmtp`;
    fs.mkdirSync(`${fmtp}/source`, { recursive: true });
    fs.writeFileSync(`${fmtp}/cove.project`, '[project]\nname = "fmtp"\n');
    const formatted = 'int main(void) {\n    int x = 1 + 2;\n\n    if (x) {\n        return x;\n    }\n\n    return 0;\n}\n';
    fs.writeFileSync(`${fmtp}/source/main.cove`, formatted);
    const fmtDoc = (file, text) => ({ uri: { fsPath: file }, version: 1, getText: () => text, positionAt: at => {
        const lines = text.slice(0, at).split('\n');
        return { line: lines.length - 1, character: lines[lines.length - 1].length };
    } });
    const offsetOf = (text, { line, character }) =>
        text.split('\n').slice(0, line).reduce((sum, part) => sum + part.length + 1, 0) + character;
    const formatOf = async (file, text) => {
        const errorsBefore = errors.length;
        const edits = await formatter.provideDocumentFormattingEdits(fmtDoc(file, text));
        const result = edits.reduce((t, { range, newText }) =>
            t.slice(0, offsetOf(t, range.start)) + newText + t.slice(offsetOf(t, range.end)), text);
        return { edits, result, errors: errors.splice(errorsBefore) };
    };
    // The unsaved text, not the file's: one edit, from the first change to the last, which leaves the rest alone.
    const fmtFile = `${fmtp}/source/main.cove`;
    const messy = 'int main(void) {\n    int x = 1+2;\n\n    if (x)\n        return x;\n    return 0;\n}\n';
    const messyRun = await formatOf(fmtFile, messy);
    assert.deepStrictEqual([messyRun.result, messyRun.edits.length, messyRun.errors], [formatted, 1, []]);
    assert.deepStrictEqual([messyRun.edits[0].range.start, messyRun.edits[0].range.end],
        [{ line: 1, character: 13 }, { line: 4, character: 17 }]);
    assert.strictEqual(spawned[spawned.length - 1], `fmt --print ${fmtFile} --unsaved`);
    assert.strictEqual(fs.readFileSync(fmtFile, 'utf8'), formatted);
    // Formatted text gets no edit, and a file alone is formatted by itself, in its directory.
    assert.deepStrictEqual((await formatOf(fmtFile, formatted)).edits, []);
    const fmtLoose = `${process.cwd()}/fmt_loose.cove`;
    fs.writeFileSync(fmtLoose, 'int one(void) {\nreturn 1;\n}\n');
    const looseRun = await formatOf(fmtLoose, 'int one(void) {\nreturn 1;\n}\n');
    assert.deepStrictEqual([looseRun.result, spawned[spawned.length - 1]],
        ['int one(void) {\n    return 1;\n}\n', `fmt --print ${fmtLoose} fmt_loose.cove --unsaved`]);
    // A warning about the file, which comes with status 0, shows beside the edit; one about another module does not.
    fs.writeFileSync(`${fmtp}/source/other.cove`, '[[export("c_s")]] struct S {\n    int a;\n};\n');
    const warningsBefore = warnings.length;
    const unbracedText = 'int main(void) {\n    if (1)\n#if 1\n        return 1;\n#endif\n    return 0;\n}\n';
    const unbraced = await formatOf(fmtFile, unbracedText);
    assert.deepStrictEqual([unbraced.edits, unbraced.errors, warnings.slice(warningsBefore)], [[], [],
        ['source/main.cove:2:10: warning: cove fmt adds no braces around this body, as preprocessor lines stand ' +
            'inside it; add them in every branch by hand']]);
    fs.unlinkSync(`${fmtp}/source/other.cove`);
    // A syntax error shows cove's first error line; a workspace not trusted runs no cove.
    const broken = await formatOf(fmtFile, 'int main(void) {\n    int x = ;\n}\n');
    assert.deepStrictEqual([broken.edits, broken.errors],
        [[], ["source/main.cove:2:13: error: expected an expression, found ';'"]]);
    vscode.workspace.isTrusted = false;
    const fmtSpawns = spawned.length;
    const untrusted = await formatOf(fmtFile, messy);
    vscode.workspace.isTrusted = true;
    assert.deepStrictEqual([untrusted.edits, untrusted.errors, spawned.length],
        [[], ['Format Document runs cove, which waits until the workspace is trusted.'], fmtSpawns]);

    // Organize Imports and Sort Imports (imports.js), against the real cove and the index of the saved text: the
    // document's text after the action's one edit, the number of its edits and the error shown.
    const sortOf = async (title, head, value, { tail = '', trusted = true, now = text => text } = {}) => {
        const saved = `${head}\n\nint main() {\n    return ${value};\n}\n${tail}`;
        const text = now(saved);
        fs.writeFileSync(unusedFile, saved);
        unusedStore.update(checkTarget(unusedFile), uimpPrinted());
        const document = { ...fmtDoc(unusedFile, text), languageId: 'cove', offsetAt: at => offsetOf(text, at) };
        document.uri.scheme = 'file';
        vscode.workspace.textDocuments = [document];
        const [errorsBefore, runsBefore] = [errors.length, spawned.length];
        const action = organizer.provideCodeActions(document, new vscode.Range(0, 0, 0, 0), { diagnostics: [] })
            .find(each => each.title === title);
        assert.strictEqual(spawned.length, runsBefore); // offering the action runs no cove
        vscode.workspace.isTrusted = trusted;
        const edits = (await organizer.resolveCodeAction(action)).edit.set;
        vscode.workspace.isTrusted = true;
        vscode.workspace.textDocuments = [];
        assert.strictEqual(spawned.length, runsBefore + (trusted ? 1 : 0));
        const result = edits.reduce((t, { range, newText }) =>
            t.slice(0, offsetOf(t, range.start)) + newText + t.slice(offsetOf(t, range.end)), text);
        return [result.split('\n\nint main')[0], edits.length, ...errors.splice(errorsBefore)];
    };
    const mixed = 'import util { two, one };\n// for geo\nimport geo;\nimport text;';
    const uses = 'text::text_size() + one()';
    const sortedMixed = '// for geo\nimport geo;\nimport text;\nimport util { one, two };';
    assert.deepStrictEqual(await sortOf('Organize imports', mixed, uses), ['import text;\nimport util { one };', 1]);
    assert.strictEqual(spawned.at(-1), `fmt --print ${unusedFile} --only-imports --unsaved`);
    assert.deepStrictEqual(await sortOf('Sort imports', mixed, uses), [sortedMixed, 1]);
    // The text in the editor, not the saved one the index is of.
    assert.deepStrictEqual(await sortOf('Organize imports', mixed, uses, { now: text => `// new\n${text}int x;\n` }),
        ['// new\n\nimport text;\nimport util { one };', 1]);
    // With an error below the imports, nothing is known to be unused, so Organize Imports only sorts.
    for (const tail of ['int wrong = missing;\n', 'int wrong = ;\n']) {
        assert.deepStrictEqual(await sortOf('Organize imports', mixed, uses, { tail }), [sortedMixed, 1]);
        assert.deepStrictEqual(await sortOf('Sort imports', mixed, uses, { tail }), [sortedMixed, 1]);
    }
    for (const title of ['Organize imports', 'Sort imports']) {
        // A module that is not found, sorted imports of which none is unused, and a workspace that is not trusted.
        const [head, count, message] = await sortOf(title, `import nope;\n${mixed}`, uses);
        assert.deepStrictEqual([head, count], [`import nope;\n${mixed}`, 0]);
        assert.match(message, /^source\/main\.cove:1:1: error: cannot find module 'nope'/);
        assert.deepStrictEqual(await sortOf(title, 'import text;\nimport util;', uses),
            ['import text;\nimport util;', 0]);
        assert.deepStrictEqual(await sortOf(title, mixed, uses, { trusted: false }),
            [mixed, 0, `${title} runs cove, which waits until the workspace is trusted.`]);
    }
    // The palette's command applies the one action of its kind. In VS Code itself, by hand: Shift+Alt+O organizes at
    // once, without a menu.
    commands['cove.sortImports']();
    assert.deepStrictEqual(executed.at(-1), ['editor.action.codeAction', { kind: 'source.sortImports', apply: 'first' }]);
}).then(async () => {
    // Names the file does not import, against real answers of `cove check --names`: an item per name and module, with
    // the edit of the import. From three letters on the names that hold the text, before that those that start with
    // it, in an incomplete list; none in scope already, and none where completion offers no names in scope. VS Code
    // matches and scores the items itself; the order among equal scores is sortText's. In VS Code itself, by hand:
    // `print` and Ctrl+Space shows `printf` first, and choosing it writes the import.
    const { unimportedItems } = require(`${process.env.EXT}/unimported.js`);
    const store = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
    const dir = `${process.cwd()}/unimported`;
    const file = `${dir}/main.cove`;
    fs.mkdirSync(dir);
    // The list and the edited text for `typed` in a body whose other lines are `body`, below the import lines `head`.
    const offer = async (typed, { head = '', body = '    int n = 1;\n', after = '', change = text => text } = {}) => {
        const saved = `${head}int main() {\n${body}    return 0;\n}\n`;
        fs.writeFileSync(file, saved);
        store.update(checkTarget(file), childProcess.spawnSync(process.env.COVE, ['check', '--index', 'main.cove'],
            { maxBuffer: indexBytes, cwd: dir }).stdout.toString());
        let text = saved.replace('    return 0;', `${typed}${after}\n    return 0;`);
        const document = { uri: { scheme: 'file', fsPath: file }, languageId: 'cove', isDirty: true,
            getText: () => text, lineAt: n => ({ text: text.split('\n')[n] }),
            offsetAt: at => text.split('\n').slice(0, at.line).reduce((sum, line) => sum + line.length + 1, at.character),
            positionAt: offset => {
                const lines = text.slice(0, offset).split('\n');
                return { line: lines.length - 1, character: lines.at(-1).length };
            } };
        vscode.workspace.textDocuments = [document];
        const position = { line: text.slice(0, text.indexOf(`${typed}${after}\n    return 0;`)).split('\n').length - 1,
            character: typed.length };
        const asked = text;
        const run = unimportedItems(document, position);
        text = change(text);
        let list = await run;

        if (text !== asked) {
            vscode.workspace.textDocuments = [];

            return { list };
        }

        // The first reading takes longer than a request waits for: an empty list that VS Code asks again.
        while (list?.isIncomplete && list.items.length === 0) {
            list = await unimportedItems(document, position);
        }

        vscode.workspace.textDocuments = [];
        const of = (name, module) => list.items.find(i => i.filterText === name && i.label.description === module);
        const names = new Set(list?.items.map(i => i.filterText));

        return { list, of, names };
    };
    const edit = item => item.additionalTextEdits.map(e => [e.at.line, e.at.character, e.newText]);
    const plain = await offer('    print');
    const printf = plain.of('printf', 'std::io');
    assert.deepStrictEqual([printf.label, inserted(printf), edit(printf), plain.list.isIncomplete], [
        { label: 'printf', description: 'std::io' }, 'printf($0)', [[0, 0, 'import std::io { printf };\n\n']], false]);
    assert.ok(['fprintf', 'snprintf', 'printf'].every(name => plain.names.has(name)) && !plain.names.has('puts'));
    const sorted = [...plain.list.items].sort((a, b) => (a.sortText < b.sortText ? -1 : 1)).map(i => i.filterText);
    assert.ok(sorted.indexOf('printf') < sorted.indexOf('fprintf') && sorted.indexOf('fprintf') < sorted.indexOf('snprintf'));
    assert.ok((await offer('    PRINT')).names.has('fprintf'));
    const listing = await offer('    print', { head: 'import std::io { File };\n\n' });
    assert.deepStrictEqual(edit(listing.of('printf', 'std::io')), [[0, 21, ', printf']]);
    const whole = await offer('    print', { head: '// \u00e9\nimport std::io;\n\n' });
    assert.deepStrictEqual([inserted(whole.of('printf', 'std::io')), edit(whole.of('printf', 'std::io'))],
        ['io::printf($0)', []]);
    assert.deepStrictEqual(edit(whole.of('fprintf', 'std::libc::io')),
        [[1, 0, 'import std::libc::io as libc_io { fprintf };\n']]);
    const short = await offer('    pr');
    assert.deepStrictEqual([short.names.has('printf'), short.names.has('fprintf'), short.list.isIncomplete],
        [true, false, true]);
    for (const typed of ['    ', '    x.print', '    io::print', 'import print', '    12print', '    struct Lis']) {
        assert.strictEqual((await offer(typed)).list, undefined, typed);
    }
    assert.ok(!(await offer('    print', { body: '    int printf = 1;\n' })).names.has('printf'));
    const generic = await offer('    Lis');
    assert.strictEqual(inserted(generic.of('List', 'std::list')), 'List<${1:T}> $0');
    assert.strictEqual(inserted((await offer('    Lis', { after: ' x' })).of('List', 'std::list')), 'List<${1:T}>$0');
    // Another change than of the typed word while cove ran, as of the imports, whose names and edits may differ now.
    // No text is one of an earlier row, whose run, if it took longer than a request waits, would answer for it.
    for (const [head, now] of [['// a\n\n', '// ab\n\n'], ['import std::io;\n\n', ''], ['', 'import std::os;\n\n']]) {
        const { list } = await offer('    print', { head, change: text => now + text.slice(head.length) });
        assert.deepStrictEqual([list.items, list.isIncomplete], [[], true], now);
    }
    // A module that cannot be read costs only its own names, and no message.
    const said = warnings.length + errors.length;
    fs.writeFileSync(`${dir}/shapes.cove`, 'int printed(\n');
    const beside = await offer('    print');
    assert.deepStrictEqual([[...beside.names], warnings.length + errors.length], [[...plain.names], said]);
    fs.writeFileSync(`${dir}/shapes.cove`, 'int printed(int a) {\n    return a;\n}\n');
    assert.deepStrictEqual(edit((await offer('    print')).of('printed', 'shapes')), [[0, 0, 'import shapes { printed };\n\n']]);
    // Without trust no cove runs.
    vscode.workspace.isTrusted = false;
    const runs = spawned.length;
    assert.deepStrictEqual([(await offer('    print')).list, spawned.length], [undefined, runs]);
    vscode.workspace.isTrusted = true;
}).then(async () => {
    // Writing a name with or without its module (qualify.js), with real checks: `¦` marks each cursor, the action there
    // gives the title, and the command the text or the refusal. In VS Code itself, by hand: the light bulb and Ctrl+. on
    // `io::printf` offer "Write 'io::printf' as 'printf'", which lists it and drops each `io::`, and one Ctrl+Z undoes
    // both.
    const { registerQualify } = require(`${process.env.EXT}/qualify.js`);
    const dir = `${process.cwd()}/qualify`;
    const file = `${dir}/source/main.cove`;
    const other = `${dir}/source/main_test.cove`;
    fs.mkdirSync(`${dir}/source`, { recursive: true });
    fs.writeFileSync(`${dir}/cove.project`, '[project]\nname = "qualify"\n');
    fs.writeFileSync(`${dir}/source/geo.cove`, ['struct Point {\n    int x;\n}', 'struct Side {\n    int w;\n}',
        'struct Box<T> {\n    T v;\n}', 'impl Point {\n    static Point make(int x) {\n        return (Point){ .x = x };\n    }\n}',
        'int size() {\n    return 1;\n}', 'int remove(int n) {\n    return n;\n}', 'int count = 2;\n'].join('\n\n'));
    fs.writeFileSync(`${dir}/source/other.cove`, 'int size() {\n    return 2;\n}\n');
    fs.writeFileSync(`${dir}/source/mid.cove`, 'import geo;\nexport geo;\n');
    fs.writeFileSync(file, 'int main() {\n    return 0;\n}\n'); // the rows' texts are unsaved
    const store = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
    const { checkNow } = registerCheckOnSave({ subscriptions: [] }, store);
    registerQualify({ subscriptions: [] }, store, checkNow);
    const open = (name, text) => {
        const document = { languageId: 'cove', isDirty: true, uri: { scheme: 'file', fsPath: name }, getText: () => text };
        vscode.workspace.textDocuments = [document];
        vscode.window.activeTextEditor = { document };
        return document;
    };
    const placesOf = marked => marked.split('¦').slice(0, -1).reduce(({ before, places }, part) => ({
        before: before + part, places: [...places, { line: (before + part).split('\n').length - 1,
            character: (before + part).split('\n').at(-1).length }] }), { before: '', places: [] }).places;
    const titleAt = (document, at) => qualifier.provideCodeActions(document, new vscode.Range(at, at)).map(a => a.title);
    // The text after the command at `at`, or its refusal.
    const run = async (text, at) => {
        const [edits, said] = [appliedEdits.length, errors.length];
        await commands['cove.requalify'](at);
        const [edit] = appliedEdits.slice(edits);
        const starts = text.split('\n').map((_, n, lines) => lines.slice(0, n).reduce((sum, l) => sum + l.length + 1, 0));
        assert.strictEqual(appliedEdits.length - edits + errors.length - said, 1);
        return !edit ? errors.at(-1) : edit.replaced.map(e => [starts[e.at[0]] + e.at[1], starts[e.at[2]] + e.at[3], e.text])
            .sort((a, b) => b[0] - a[0]).reduce((t, [from, to, put]) => t.slice(0, from) + put + t.slice(to), text);
    };
    const body = (...lines) => `int main() {\n${lines.map(line => `    ${line}\n`).join('')}    return 0;\n}\n`;
    const bare = "Write 'geo::size' as 'size'";
    const qualified = "Write 'size' as 'geo::size'";
    const clash = line => `main.cove:${line}: 'size' would name another declaration.`;
    const unread = line => `main.cove:${line}: a preprocessor line or one that an #if skips, which cove does not read, ` +
        "holds 'size'.";
    const points = (list, a, b) => `import geo { ${list} };\n\nstruct Ends {\n    compose ${a} from;\n    ${b} to;\n}\n\n` +
        `impl ${a} {\n    int twice() const {\n        return 2 * self.x;\n    }\n}\n\n` +
        `struct ${a} *held;\n\nint uses(geo::Box<${a}> *box) {\n    ${a} p = ${a}::make((int)sizeof(${a}));\n\n` +
        `    return ((${a} *)&p)->x + box.v.x;\n}\n\n`;
    const rows = [
        [bare, `import geo;\n\n${body('int a = "é😀"[0] + ¦geo::¦size() + geo::si¦ze();')}`,
            `import geo { size };\n\n${body('int a = "é😀"[0] + size() + size();')}`],
        ["Write 'g::size' as 'size'", `import geo as g;\n\n${body('g::size¦();')}`,
            `import geo as g { size };\n\n${body('size();')}`],
        ["Write 'geo::Point' as 'Point'", points('Side', '¦geo::¦Point', 'geo::Point') + body(),
            points('Side, Point', 'Point', 'Point') + body()],
        ["Write 'Point' as 'geo::Point'", points('Side, Point', '¦Point', 'Point') + body(),
            points('Side', 'geo::Point', 'geo::Point') + body()],
        ["Write 'geo::size' as 'gs'", `import geo { size as gs };\n\n${body('geo::¦size();')}`,
            `import geo { size as gs };\n\n${body('gs();')}`],
        ["Write 'gs' as 'geo::size'", `import geo {size as gs};\n\n${body('¦gs();')}`,
            `import geo;\n\n${body('geo::size();')}`],
        ["Write 'gs' as 'geo::size'", `import geo { size, size as gs };\n\n${body('¦gs();', 'size();')}`,
            `import geo { size };\n\n${body('geo::size();', 'size();')}`],
        [qualified, `import geo {count,size};\n\n${body('¦size();')}`, `import geo {count};\n\n${body('geo::size();')}`],
        // A `::` with a line break or a comment beside it stays as written, and its name offers no action.
        [qualified, `import geo { size };\n\n${body('¦size();', 'geo::', 'size();', 'geo /* a */ ::size();')}`,
            `import geo;\n\n${body('geo::size();', 'geo::', 'size();', 'geo /* a */ ::size();')}`],
        [undefined, `import geo { size };\n\n${body('¦geo::', '¦size();', 'geo /* a */ ::¦size();')}`],
        [bare, `import geo { * };\n\n${body('geo::¦size();')}`, `import geo { * };\n\n${body('size();')}`],
        [qualified, `import geo {\n    count,\n    size,\n    Side,\n};\n\nint got = 1;\n\n${body('got = ¦size();')}`,
            `import geo {\n    count,\n    Side,\n};\n\nint got = 1;\n\n${body('got = geo::size();')}`],
        [qualified, `import geo { size };\nexport { size };\n\n${body('¦size();')}`,
            `import geo;\nexport { geo::size };\n\n${body('geo::size();')}`],
        [bare, `import geo;\nexport { geo::size };\n\n${body('geo::¦size();')}`,
            `import geo { size };\nexport { geo::size };\n\n${body('size();')}`],
        [bare, `import geo;\nimport mid;\n\n${body('mid::size();', 'geo::¦size();')}`,
            `import geo { size };\nimport mid;\n\n${body('mid::size();', 'size();')}`],
        [bare, `import geo;\n\n${body('const char *s = "geo::size"; // geo::size', 'geo::¦size();', 'geo /* a */ ::size();',
            '(void)s;')}`, `import geo { size };\n\n${body('const char *s = "geo::size"; // geo::size', 'size();',
            'geo /* a */ ::size();', '(void)s;')}`],
        [bare, `import geo;\n\n${body('geo::¦size();', '#ifdef NOPE', 'geo::size();', '#endif')}`,
            `import geo { size };\n\n${body('size();', '#ifdef NOPE', 'geo::size();', '#endif')}`],
        [bare, `import geo;\n\n${body('geo::¦size();', '#ifdef NOPE', 'int size = 1;', '#endif')}`, unread(6)],
        [qualified, `import geo { size };\n\n${body('¦size();', '#ifdef NOPE', 'size();', '#endif')}`, unread(6)],
        // What a name would mean elsewhere in the file.
        [bare, `import geo;\n\n${body('int size = 1;', 'int a = geo::¦size() + size;')}`, clash(5)],
        [bare, `import geo;\n\n${body('int size = ¦geo::size();')}`, clash(4)],
        ["Write 'geo::remove' as 'remove'", `import geo;\nimport std::libc::io;\n\n${body('(void)remove("x");',
            'geo::¦remove(1);')}`, "main.cove:5: 'remove' would name another declaration."],
        [bare, `import geo;\nimport other { * };\n\n${body('size();', 'geo::¦size();')}`, clash(5)],
        [bare, `import geo;\n\nint size() {\n    return 3;\n}\n\n${body('geo::¦size();')}`,
            /^In the changed text, source\/main\.cove:\d+: imported name 'size' clashes with /],
        [bare, `import geo;\n\nint f(int size) {\n    return size;\n}\n\n${body('geo::¦size();')}`,
            `import geo { size };\n\nint f(int size) {\n    return size;\n}\n\n${body('size();')}`],
        // No action: a C name of the list that the file hides, a local, a keyword, a name of the import statement, an
        // unlisted name and a function of the type.
        [undefined, `import std::libc::io { remove };\n\nint remove(int x) {\n    return x;\n}\n\n${body('re¦move(8);')}`],
        [undefined, `import g¦eo { si¦ze, Point };\n\n${body('int a = size();', 're¦turn ¦a;', 'Point::ma¦ke(1);')}`],
        [undefined, `import geo { * };\n\n${body('¦size();')}`]];

    for (const [title, marked, expected] of rows) {
        const text = marked.replaceAll('¦', '');
        const document = open(file, text);
        await checkNow(checkTarget(file));
        assert.ok(store.isCurrent(checkTarget(file), file), marked);

        for (const at of placesOf(marked)) {
            assert.deepStrictEqual(titleAt(document, at), title ? [title] : [], marked);
            const result = title && await run(text, at);
            assert.ok(!title || (expected.test ? expected.test(result) : expected === result), `${marked}\n${result}`);
        }
    }

    // Text typed since the last check is checked first, and text typed while cove checks the change refuses it.
    const plain = `import geo;\n\n${body('geo::size();')}`;
    open(file, plain);
    await checkNow(checkTarget(file));
    open(file, `// typed\n${plain}`);
    assert.strictEqual(await run(`// typed\n${plain}`, { line: 4, character: 10 }),
        `// typed\nimport geo { size };\n\n${body('size();')}`);
    const count = spawned.length;
    vscode.workspace.textDocuments[0].getText = () => `// typed\n${spawned.length > count ? '\n' : ''}${plain}`;
    assert.strictEqual(await run('', { line: 4, character: 10 }),
        'The text changed while cove read it: try again.');
    assert.strictEqual(spawned.length, count + 1);

    // A clash in a file that only the test build reads, and a cove that cannot check the changed text.
    fs.writeFileSync(file, body());
    const tested = `import geo;\nimport std::test;\n\n[[test]] void sizes() {\n    int size = 1;\n` +
        '    test::check(geo::size() == size);\n}\n';
    fs.writeFileSync(other, tested);
    open(other, tested);
    assert.strictEqual(await run(tested, { line: 5, character: 21 }),
        "main_test.cove:6: 'size' would name another declaration.");
    covePath = `${process.cwd()}/old-cove`;
    assert.strictEqual(await run(tested, { line: 5, character: 21 }), 'cove is older than this extension');
    covePath = process.env.COVE;
    const free = tested.replace('int size = 1;', 'int one = 1;').replace('== size', '== one');
    fs.writeFileSync(file, 'import nowhere;\n'); // the program, which has had no index
    require(`${process.env.EXT}/index.js`).indexes.clear();
    open(other, free);
    assert.match(await run(free, { line: 5, character: 21 }), /^In the changed text, source\/main\.cove:1: .*nowhere/);
    vscode.workspace.textDocuments = [];
}).then(async () => {
    // Parameter hints (hints.js): `|` marks the cursor in a statement, then the signature, the part highlighted and that
    // parameter's documentation, from a real index; null for no popup. Each statement is a function's body, so that one
    // check reads them all. In VS Code itself, by hand: type `memcpy(buf, src, 4);` key by key, where the highlight
    // moves with each `,` and the popup closes after `)`; the arrow keys move the highlight back at once; a function
    // chosen in completion opens the popup; and `f(1, 2, ` highlights nothing.
    const { registerParameterHints } = require(`${process.env.EXT}/hints.js`);
    const { registerIndex } = require(`${process.env.EXT}/index.js`);
    const { registerCompletion } = require(`${process.env.EXT}/completion.js`);
    const dir = `${process.cwd()}/hints`;
    const file = `${dir}/source/main.cove`;
    fs.mkdirSync(`${dir}/source`, { recursive: true });
    fs.writeFileSync(`${dir}/cove.project`, '[project]\nname = "hints"\n');
    fs.writeFileSync(`${dir}/source/own.h`, 'int own(int alpha, char *beta);\n#define MAC(a, b) ((a) + (b))\n' +
        'int each(int (*__visit)(int, char *), void *__state);\nint logs(const char *__f, ...);\nint none(void);\n' +
        'int twice(int x);\nint vlogs(const char *__f, __builtin_va_list __v);\nint sum(int n, int a[n]);\n');
    const head = `import std::string { String };
import std::io;
import std::libc::string as cstr;
import std::libc::io as cio;
import c "assert.h";
import c "own.h";

/**
 * Visits.
 *
 * Parameters:
 * - \`$visit\`: what to call
 * - \`state\`: what it gets
 */
[[doc(each)]];

/**
 * Logs.
 *
 * Parameters:
 * - \`format\`: the text
 * - \`...\`: the values
 */
[[doc(logs, vlogs)]];

/**
 * Sums.
 *
 * Parameters:
 * - \`count\`: how many
 * - \`all\`: the numbers
 */
[[doc(sum)]];

/** Documents no parameter. */
[[doc(none, twice, MAC)]];

/**
 * Scales.
 *
 * Parameters:
 * - \`a\`: how much
 *   to scale by
 * - \`b\`: what to add
 */
int f(int a, int b = 2) { return a * b; }

trait Tr {
    /**
     * Measures.
     *
     * Parameters:
     * - \`a\`: the start
     * - \`b\`: the end
     */
    int m(int a, int b);
}

struct P { int x; }

impl P {
    /**
     * A point.
     *
     * Parameters:
     * - \`x\`: the column
     * - \`y\`: the row
     */
    static P make(int x, int y = 0) { return (P){ .x = x + y }; }
}

impl Tr for P {
    int m(int from, int to) { return from + to; }
}

/**
 * The same.
 *
 * Parameters:
 * - \`v\`: the value
 * - \`n\`: how often
 */
T id<T>(T v, int n) { return v; }

/**
 * Many.
 *
 * Parameters:
 * - \`a\`: the first
 * - \`...args\`: the others
 */
int wide(int a, ...args) { return a; }

int between(int lo, // low
            int hi) { return lo + hi; }
int link(const char *s = "http://x  y", int n = 0) { return n; }
`;
    const f = 'int f(int a, int b = 2)';
    const a = '`a`: how much\nto scale by';
    const b = '`b`: what to add';
    const m = 'int m(int from, int to)';
    const from = part => `From \`Tr::m\`:\n\n${part}`;
    const memcpy = 'void *memcpy(void *restrict dest, const void *restrict src, size_t n)';
    const each = 'int each(int (*$visit)(int, char *), void *state)';
    const logs = 'int logs(const char *format, ...)';
    const rows = [
        ['f(|)', f, 'int a', a], ['f(1,|)', f, 'int b = 2', b], ['f(1, |)', f, 'int b = 2', b],
        ['f(.b = |)', f, 'int b = 2', b], ['f(1|, 2)', f, 'int a', a], ['f(1, .|)', f, '', ''],
        ['f(1, 2, |)', f, '', ''], ['f(.a = 1, |)', f, '', ''],
        ['if (f(1, |)) {}', f, 'int b = 2', b], ['for (int i = f(|); i < 1; i++) {}', f, 'int a', a],
        ['return f(1, |)', f, 'int b = 2', b], ['int got = f(|)', f, 'int a', a],
        ['P::make(|)', 'static P make(int x, int y = 0)', 'int x', '`x`: the column'],
        ['P::make(1, |)', 'static P make(int x, int y = 0)', 'int y = 0', '`y`: the row'],
        ['P::make(1, .y = |)', 'static P make(int x, int y = 0)', 'int y = 0', '`y`: the row'],
        ['p.m(|)', m, 'int from', from('`a`: the start')], ['p.m(1, |)', m, 'int to', from('`b`: the end')],
        ['p.m(1, .b = |)', m, 'int to', from('`b`: the end')],
        ['Tr::m(|)', null], ['Tr::m(&p, |)', m, 'int from', from('`a`: the start')], ['Tr::m(|&p, 1)', m, '', ''],
        ['Tr::m(&p, .b = |)', m, 'int to', from('`b`: the end')],
        ['t.m(|)', 'int m(int a, int b)', 'int a', '`a`: the start'],
        ['t.m(1, |)', 'int m(int a, int b)', 'int b', '`b`: the end'],
        ['id(|)', 'T id<T>(T v, int n)', 'T v', '`v`: the value'],
        ['id(1, |)', 'T id<T>(T v, int n)', 'int n', '`n`: how often'],
        ['id<int>(1, |)', 'T id<T>(T v, int n)', 'int n', '`n`: how often'],
        ['wide(|)', 'int wide(int a, ...args)', 'int a', '`a`: the first'],
        ['wide(1, 2, 3|)', 'int wide(int a, ...args)', '...args', '`...args`: the others'],
        ['wide(1, 2, 3, |)', 'int wide(int a, ...args)', '...args', '`...args`: the others'],
        ['memcpy(|)', memcpy, 'void *restrict dest', /^`dest`: /],
        ['memcpy(buf, |)', memcpy, 'const void *restrict src', /^`src`: /], ['memcpy(buf, .n = |)', memcpy, '', ''],
        ['memcpy(b|uf, buf, 1)', memcpy, 'void *restrict dest', /^`dest`: /],
        // A C function's declaration from its types, each parameter named by the item at its position.
        ['each(|)', each, 'int (*$visit)(int, char *)', '`$visit`: what to call'],
        ['each(nullptr, |)', each, 'void *state', '`state`: what it gets'],
        ['logs(|)', logs, 'const char *format', '`format`: the text'],
        ['logs("", 1, |)', logs, '...', '`...`: the values'], ['none(|)', 'int none(void)', '', ''],
        // By types, where the items are not one per parameter, `...` for `...`, or a type names a parameter.
        ['twice(|)', 'int twice(int)', 'int', ''],
        ['vlogs(|)', /^int vlogs\(const char \*, /, 'const char *', ''], ['sum(1, |)', 'int sum(int, int *)', 'int *', ''],
        ['own(|)', 'int own(int, char *)', 'int', ''], ['own(1, |)', 'int own(int, char *)', 'char *', ''],
        ['cio::printf(|)', 'int printf(const char *, ...)', 'const char *', ''],
        ['cio::printf("", 1, |)', 'int printf(const char *, ...)', '...', ''],
        ['fp(|)', 'int fp(int, float)', 'int', ''], ['(*fp)(1, |)', 'int fp(int, float)', 'float', ''],
        ['MAC(|)', null], ['MAC(1, |)', null], ['nosuch(|)', null], ['nosuch(1, |)', null],
        ['|f(1, 2)', null], ['f|(1, 2)', null], ['f(1, 2)|', null], ['f(1, 2|)', f, 'int b = 2', b],
        ['assert(f(1, |))', f, 'int b = 2', b], ['f(f(1), |)', f, 'int b = 2', b], ['f(f(|))', f, 'int a', a],
        ['f(\n    1,\n    |2)', f, 'int b = 2', b],
        ['f(1 + |)', f, 'int a', a], ['f(1, buf[|])', f, 'int b = 2', b], ['f(1,|', f, 'int b = 2', b],
        ['f(|', f, 'int a', a], ['f(a ? 1|)', null],
        // UTF-16 places.
        ['const char *s = "é😀"; f(1, |)', f, 'int b = 2', b],
        ['between(1, |)', 'int between(int lo, int hi)', 'int hi', ''],
        ['link(|)', 'int link(const char *s = "http://x  y", int n = 0)', 'const char *s = "http://x  y"', ''],
    ];
    const cursors = [];
    let text = head;

    for (const [n, [statement]] of rows.entries()) {
        const before = `${text}void row_${n}<T: Tr>(P p, T t, char *buf, int (*fp)(int, float)) {\n    ${
            statement.split('|')[0]}`;
        cursors.push({ line: before.split('\n').length - 1, character: before.split('\n').at(-1).length });
        text = `${before}${statement.split('|')[1]}${statement.includes('{}') ? '' : ';'}\n}\n`;
    }

    text += 'int main() { return 0; }\n';
    fs.writeFileSync(file, 'int main() { return 0; }\n');
    const store = registerIndex({ subscriptions: [] });
    const { checkNow, settle } = registerCheckOnSave({ subscriptions: [] }, store);
    store.useSettle(settle);
    registerParameterHints({ subscriptions: [] });
    registerCompletion({ subscriptions: [] });
    assert.deepStrictEqual(hinterMeta, { triggerCharacters: ['(', ','], retriggerCharacters: [')'] });
    const { TriggerCharacter, ContentChange } = vscode.SignatureHelpTriggerKind;
    // The document with `now` as its text, unsaved, after an edit.
    const type = now => {
        const lines = now.split('\n');
        const document = { languageId: 'cove', isDirty: true, uri: { scheme: 'file', fsPath: file }, getText: () => now,
            lineAt: line => ({ text: lines[line] }) };
        vscode.workspace.textDocuments = [document];
        changes({ document, contentChanges: [{}] });
        return document;
    };
    const ask = (document, at, triggerKind, token = {}) => hinter.provideSignatureHelp(document, at, token, { triggerKind });
    // What a popup shows: its signature, the highlighted part and the documentation, of the active parameter alone.
    const popup = help => {
        if (!help) {
            return null;
        }

        const [{ label, parameters }] = help.signatures;
        const active = parameters[help.activeParameter];
        assert.ok(parameters.every(p => p === active || !p.documentation), label);
        return [label, active ? label.slice(...active.label) : '', active?.documentation?.value ?? ''];
    };
    const document = type(text);

    for (const [n, [statement, label, highlighted, doc]] of rows.entries()) {
        const shown = popup(await ask(document, cursors[n], TriggerCharacter));

        if (label instanceof RegExp) {
            assert.match(shown?.[0] ?? '', label, statement);
            assert.deepStrictEqual(shown.slice(1), [highlighted, doc], statement);
            continue;
        }

        if (doc instanceof RegExp) {
            assert.match(shown?.[2] ?? '', doc, statement);
        }

        assert.deepStrictEqual(shown?.slice(0, doc instanceof RegExp ? 2 : 3) ?? null,
            label && [label, highlighted, ...(doc instanceof RegExp ? [] : [doc])], statement);
    }

    // Hover on the same calls' names shows the same declaration, else the header's line.
    for (const [statement, declaration] of [['memcpy(', `${memcpy};`], ['each(', `${each};`], ['logs(', `${logs};`],
        ['none(', 'int none(void);'], ['twice(', 'int twice(int x);'],
        ['vlogs(', 'int vlogs(const char *__f, __builtin_va_list __v);'], ['sum(', 'int sum(int n, int a[n]);'],
        ['own(', 'int own(int alpha, char *beta);'], ['MAC(', '#define MAC(a, b) ((a) + (b))']]) {
        const line = text.split('\n').findIndex(each => each.startsWith(`    ${statement}`));
        const shown = await hoverer.provideHover(document, { line, character: 5 });
        assert.strictEqual(shown.contents.value.split('```')[1], `c\n${declaration}\n`, statement);
    }

    // A std method's parameter has the text its doc comment gives.
    const std = `${head}int main() {\n    String s = {};\n    s.append("(");\n`;
    const stdAt = { line: std.split('\n').length - 2, character: '    s.append("('.length };
    const [stdLabel, , stdDoc] = popup(await ask(type(`${std}    return 0;\n}\n`), stdAt, TriggerCharacter));
    assert.match(stdLabel, /\bappend\(Str /);
    assert.match(stdDoc, /^`\w+`: /);

    // How many checks a request costs: one for a typed `(` or `,`, in place of the one due after the change, one for
    // several quick keys, and none at another argument of a text already checked.
    const body = statement => `${head}int main() {\n    ${statement}\n    return 0;\n}\n`;
    const line = head.split('\n').length;
    const pause = ms => new Promise(resolve => setTimeout(resolve, ms));
    let count = spawned.length;
    const called = type(body('f();'));
    assert.deepStrictEqual(popup(await ask(called, { line, character: 6 }, TriggerCharacter)), [f, 'int a', a]);
    await pause(CHECK_DELAY_MS + 100); // past the pause after which the check due would have run
    assert.strictEqual(spawned.length, count + 1);

    const answers = [];

    for (const typed of ['f(1);', 'f(12);', 'f(123);']) {
        answers.push(ask(type(body(typed)), { line, character: 7 }, ContentChange, { isCancellationRequested: typed !== 'f(123);' }));
        await pause(100); // quicker than the pause after which a check runs
    }

    assert.strictEqual(spawned.length, count + 1); // the check waits for the pause
    assert.deepStrictEqual((await Promise.all(answers)).map(popup), [null, null, [f, 'int a', a]]);
    assert.strictEqual(spawned.length, count + 2);

    const two = type(body('f(1, 2);'));
    await ask(two, { line, character: 10 }, TriggerCharacter);
    count = spawned.length;
    assert.deepStrictEqual(popup(await ask(two, { line, character: 7 }, ContentChange)), [f, 'int a', a]);
    assert.strictEqual(spawned.length, count);

    // While a body does not parse, the index is an earlier text's, and no popup opens.
    assert.strictEqual(await ask(type(body('f(1, 2); int x = 1 y;')), { line, character: 7 }, TriggerCharacter), null);

    // After `.` at an argument's start, completion's items show the parameters' texts.
    const items = await completer.provideCompletionItems(type(body('f(1, .);')), { line, character: 10 });
    assert.deepStrictEqual(items.map(i => [i.label, i.detail, completer.resolveCompletionItem(i).documentation?.value]),
        [['b', 'int', b]]);
    store.useSettle(null);
    vscode.workspace.textDocuments = [];
}).then(async () => {
    // Go to definition and hover's links in the examples of doc comments (examples.js), with the real cove, which reads
    // std through a link, as this repository's does. In VS Code itself, by hand: Ctrl+click on names in the example of
    // `Quat::rotate_all`; hover `rotate_all`, `memcpy` and a function of a project, where the example's names have code
    // colours, dark and light, and open their declarations; and a hover without an example looks as before.
    const { registerExamples } = require(`${process.env.EXT}/examples.js`);
    const dir = `${process.cwd()}/docex`;
    const [shapes, more, alone] = [`${dir}/source/shapes.cove`, `${dir}/source/more_test.cove`, `${dir}/alone.cove`];
    const std = fs.realpathSync(`${process.env.EXT}/../../lib/std`);
    fs.mkdirSync(`${dir}/source`, { recursive: true });
    fs.mkdirSync(`${dir}/home`);
    fs.symlinkSync(std, `${dir}/home/std`);
    process.env.COVE_HOME = `${dir}/home`;
    fs.writeFileSync(`${dir}/cove.project`, '[project]\nname = "docex"\n\n[build]\ncflags = ["-DLIMIT=4"]\n');
    const shapesText = `/**
 * Twice \`x\`, not twice.
 *
 * Example:
 *
 * \`\`\`cove
 * import shapes;
 * import c "assert.h";
 *
 * int four = shapes::twice(2);    // twice as much
 * assert(four == LIMIT);
 * const char *said = "é twice"; int six = shapes::twice(3);
 * \`\`\`
 *
 * \`\`\`c
 * int plain = twice(4);
 * \`\`\`
 */
int twice(int x) {
    return 2 * x;
}

// \`\`\`cove
// import shapes;
//
// int main() {
//     return shapes::halved(2);
// }
// \`\`\`
int halved(int x) {
    return x / 2;
}

/**
 * \`\`\`cove
 * int broken = twice(;
 * \`\`\`
 *
 * \`\`\`cove
 * int unclosed = 1;
 */
int thrice(int x) {
    return 3 * twice(x);
}

/**
 * \`\`\`cove
 * int next = 5 + LIMIT;
 * int after = next;
 * \`\`\`
 */
int last;

/**
 * \`\`\`cove
 * int a = 1;
 * int b = 2;
 * bool c = true;
 *
 * void f() {
 *     bool less = a < b && c != "<b>" && &a != nullptr;
 * }
 * \`\`\`
 */
int marked(void);

int bare;

/**
 * \`\`\`cove
 * import nosuch;
 *
 * int lost = nosuch::f();
 * int after_lost = lost;
 * \`\`\`
 */
int stray(void);

trait Sized {
    /**
     * \`\`\`cove
     * int inherited = 2;
     * int twice_it = inherited;
     * \`\`\`
     */
    int size() const;
}

struct One {
    int one;
}

impl Sized for One {
    /**
     * \`\`\`cove
     * int own = 1;
     * int own_too = own;
     * \`\`\`
     */
    int size() const { return 1; }
}

/**
 * The same.
 *
 * Type parameters:
 * - \`T\`: any type
 *
 * Example:
 * \`\`\`cove
 * int v = 1;
 * int w = v;
 * \`\`\`
 */
T same<T>(T v) { return v; }

/**
 * \`\`\`cove
 * int a = 1;
 * int b = a;
 * \`\`\`
 *
 * \`\`\`cove
 *
 * int c = 1;
 * int d = c;
 * \`\`\`
 *
 * The end of the text, a sentence after it.
 */
int pair(void);
`;
    fs.writeFileSync(shapes, shapesText);
    // A test file is checked as the program too, not as the test build.
    fs.writeFileSync(more, 'import shapes;\n\n/**\n * ```cove\n * import shapes;\n *\n * int two = shapes::twice(1);\n * ```\n */\nint one;\n');
    fs.writeFileSync(alone, '/**\n * ```cove\n * int two = 2;\n * int four = two + two;\n * ```\n */\nint one;\n');
    vscode.workspace.textDocuments = [];
    const [olderDefiner, olderChanges, olderSaved, olderClosed] = [definer, changes, saved, closed];
    const docStore = require(`${process.env.EXT}/index.js`).registerIndex({ subscriptions: [] });
    const { checkNow: checkDocs } = registerCheckOnSave({ subscriptions: [] }, docStore);
    [definer, changes, saved, closed] = [olderDefiner, olderChanges, olderSaved, olderClosed];
    registerExamples({ subscriptions: [] }, docStore);
    const [provider, change, save, configure, close] = [definer, changes, saved, configured, closed];
    [definer, changes, saved, closed] = [olderDefiner, olderChanges, olderSaved, olderClosed];

    const open = (file, text = fs.readFileSync(file, 'utf8')) => ({ languageId: 'cove', isDirty: true,
        uri: { scheme: 'file', fsPath: file }, getText: () => text });
    // The answer for `name` on the first line of `document` holding `line`, as `[file, the target's line]`; null for none.
    const ask = async (document, line, name) => {
        const lines = document.getText().split('\n');
        const n = lines.findIndex(each => each.includes(line));
        assert.ok(n >= 0, line);
        const character = lines[n].indexOf(line) + line.lastIndexOf(name) + 1;
        const found = await provider.provideDefinition(document, { line: n, character });

        return found && [found.uri.fsPath, found.range.start];
    };
    // What a hover at `name` on the first line of `document` holding `line` shows, its parts as a list.
    const hoverOn = (document, line, name) => {
        const lines = document.getText().split('\n');
        const n = lines.findIndex(each => each.includes(line));
        assert.ok(n >= 0, line);

        return hoverer.provideHover(document, { line: n, character: lines[n].indexOf(line) + line.indexOf(name) });
    };
    const partsOf = hover => [hover.contents].flat();
    const readBack = html => html.replace(/<[^>]*>/g, '').replace(/&#(\d+);/g, (_, code) => String.fromCharCode(code));
    // Each example's declaration, whose hover shows it: by the example's line, the line and the name to hover.
    const documented = new Map([['int four = shapes::twice(2)', ['int twice(int x) {', 'twice']],
        ['assert(four', ['int twice(int x) {', 'twice']], ['int four = shapes', ['int twice(int x) {', 'twice']],
        ['four == LIMIT', ['int twice(int x) {', 'twice']], ['int six = shapes::twice(3)', ['int twice(int x) {', 'twice']],
        ['return shapes::halved(2)', ['int halved(', 'halved']], ['int broken = twice', ['int thrice(', 'thrice']],
        ['int after = next', ['int last', 'last']], ['shapes::twice(1)', ['int one', 'one']],
        ['two + two', ['int one', 'one']], ['half_turn.rotate_all(rim', ['rotate_all(Slice<const Vec3f>', 'rotate_all']],
        ['* memcpy(&gain', ['int copied = memcpy(', 'memcpy']], ['int failed = netdb::getaddrinfo_a(GAI_WAIT', ['int queued = getaddrinfo_a(', 'getaddrinfo_a']],
        ['test::mock(time, noon)', ['void mock(...)', 'mock']]]);
    // The place the link of `name` on that line of its declaration's hover goes to, as `ask` gives it; null for none.
    const linkOf = async (document, line, name) => {
        const [at, hovered] = documented.get(line);
        const uses = at.startsWith('int copied') || at.startsWith('int queued') ? open(user) : document;
        const hover = await hoverOn(uses, at, hovered);
        assert.ok(hover, at);
        const [html] = partsOf(hover).filter(part => part.supportHtml)
            .filter(part => readBack(part.value).includes(line.replace(/^\* /, '')));
        const shown = html?.value.split('\n').find(each => readBack(each).includes(line.replace(/^\* /, '')));
        const found = [...shown?.matchAll(/<a href="([^"]*)" title="([^"]*)">(<span style="[^"]*">[^<]*<\/span>)<\/a>/g) ?? []]
            .findLast(([, , , text]) => readBack(text) === name);

        if (!found) {
            return null;
        }

        const [, uri, title, text] = found;
        const [, file, row, column] = /^file:\/\/(.*)#(\d+)%2C(\d+)$/.exec(uri);
        assert.ok(html.value.includes(`[](${uri})`), uri); // which VS Code turns into the remote machine's
        assert.strictEqual(title, `${vscode.workspace.asRelativePath(decodeURI(file))}:${row}`);
        assert.match(text, /^<span style="color:var\(--vscode(-[a-zA-Z0-9]+)+\);">/); // the sanitizer's one form

        return [decodeURI(file), { line: row - 1, character: column - 1 }];
    };
    const user = `${dir}/user/source/main.cove`;
    fs.mkdirSync(`${dir}/user/source`, { recursive: true });
    fs.writeFileSync(`${dir}/user/cove.project`, '[project]\nname = "user"\n\n[build]\ncflags = ["-D_GNU_SOURCE"]\n');
    fs.writeFileSync(`${dir}/user/source/pair.h`, '#define LEFT 1\n#define RIGHT 2\n');
    fs.writeFileSync(user, `import std::libc::string;
import std::posix::netdb;
import c "pair.h";

/**
 * \`LEFT\`: a side.
 *
 * Example:
 * \`\`\`cove
 * int left = 1;
 *
 * int l = left;
 * \`\`\`
 *
 * \`RIGHT\`: the other.
 *
 * Example:
 * \`\`\`cove
 * int right = 2;
 *
 * int r = right;
 * \`\`\`
 */
[[doc(LEFT, RIGHT)]];

int main() {
    char to[2] = {};
    int copied = memcpy(to, "a", 2) != nullptr;
    int queued = getaddrinfo_a(GAI_NOWAIT, nullptr, 0, nullptr);

    return copied - queued - 1 + LEFT - RIGHT;
}
`);
    const indexed = [shapes, alone, user, `${std}/math.cove`, `${std}/test.cove`];

    for (const target of [...indexed.map(checkTarget), targetsOf(more).find(each => each.args.includes('--tests'))]) {
        await checkDocs(target);
        assert.ok(docStore.indexOf(target)?.size, target.args.join(' '));
    }

    const rows = [
        [shapes, 'int four = shapes::twice(2)', 'twice', shapes, /^int ¦twice\(int x\) \{/],
        [shapes, 'assert(four', 'four', shapes, /^ \* int ¦four = /],
        [shapes, 'assert(four', 'assert', 'assert.h', /define\s+¦assert\(/],
        [shapes, 'int four = shapes', 'shapes', shapes, /^¦\/\*\*$/],
        [shapes, 'four == LIMIT', 'LIMIT', null],
        [shapes, 'int six = shapes::twice(3)', 'twice', shapes, /^int ¦twice\(int x\) \{/],
        [shapes, 'return shapes::halved(2)', 'halved', shapes, /^int ¦halved\(/],
        [shapes, 'int broken = twice', 'twice', null],
        [shapes, 'int after = next', 'next', shapes, /^ \* int ¦next = /], // after a fence its comment leaves open
        [more, 'shapes::twice(1)', 'twice', shapes, /^int ¦twice\(int x\) \{/],
        [alone, 'two + two', 'two', alone, /^ \* int ¦two = 2;/],
        [`${std}/math.cove`, 'half_turn.rotate_all(rim', 'rotate_all', `${std}/math.cove`,
            /^ {4}inline void ¦rotate_all\(Slice<const Vec3f>/],
        [`${std}/libc/string.cove`, '* memcpy(&gain', 'memcpy', 'string.h', /¦memcpy \(/],
        [`${std}/posix/netdb.cove`, 'int failed = netdb::getaddrinfo_a(GAI_WAIT', 'getaddrinfo_a', 'netdb.h', /¦getaddrinfo_a \(/],
        [`${std}/test.cove`, 'test::mock(time, noon)', 'noon', `${std}/test.cove`, /^ \* static time_t ¦noon\(/],
    ];

    for (const [file, line, name, to, declaration] of rows) {
        const got = await ask(open(file), line, name);
        assert.deepStrictEqual(await linkOf(open(file), line, name), got, `the link of ${name} in: ${line}`);

        if (!to) {
            assert.strictEqual(got, null, line);
            continue;
        }

        assert.ok(got, line);
        const [target, at] = got;
        assert.strictEqual(to.includes('/') ? target : path.basename(target), to, line);
        const written = fs.readFileSync(target, 'utf8').split('\n')[at.line];
        assert.match(`${written.slice(0, at.character)}¦${written.slice(at.character)}`, declaration, line);
    }

    // The parts together hold the text a hover without links has, less the fence's own lines; only the example is HTML.
    {
        // The parts of a hover, after it is found to show the text and code of the hover without links.
        const sameText = async (document, line, name) => {
            const linked = partsOf(await hoverOn(document, line, name));
            checkOnSave = false;
            const { contents: plain } = await hoverOn(document, line, name);
            checkOnSave = true;
            assert.ok(!Array.isArray(plain) && !plain.supportHtml);
            // Empty lines between two examples are no part, and the line end after <pre> is not shown (HTML).
            const code = html => readBack(html.replace(/\n\n(\[\]\([^)]*\))+$/, '').replace(/^<pre>\n/, ''));
            const joined = text => text.replace(/```\n+(?=```cove)/g, '```');
            assert.strictEqual(joined(linked.map(part => (part.supportHtml ? `\`\`\`cove\n${code(part.value)}\n\`\`\``
                : part.value)).join('')), joined(plain.value));

            return linked;
        };
        const linked = await sameText(open(shapes), 'int twice(int x) {', 'twice');
        assert.deepStrictEqual(linked.map(part => Boolean(part.supportHtml)), [false, true, false]);
        assert.match(linked[1].value, /<span style="color:var\(--vscode-charts-green\);">\/\/ twice as much<\/span>/);
        assert.match(linked[1].value, /<span style="color:var\(--vscode-debugTokenExpression-string\);">&#34;é twice&#34;<\/span>/);
        assert.match(linked[1].value, /<span style="color:var\(--vscode-debugTokenExpression-boolean\);">import<\/span>/);
        assert.match(linked[1].value, /<span style="color:var\(--vscode-debugTokenExpression-number\);">2<\/span>/);

        // Of a group's examples, the hovered name's alone is there, with its links, and the link to the whole comment.
        const [, right, whole] = await sameText(open(user), 'LEFT - RIGHT', 'RIGHT');
        assert.match(right.value, /<a href="[^"]*#19%2C8"[^>]*><span [^>]*>right<\/span><\/a>/);
        assert.ok(!right.value.includes('left'));
        assert.match(whole.value, /^\s*\*\[The whole comment\]\(file:[^)]*#5%2C1\) documents other names too\.\*$/);

        // Two names' examples may be equal: links go into the example they belong to, also when a hidden one comes
        // first or a shown one has none, its place gone or not to be told, once the file was edited since the check.
        // The link to the whole comment follows lines added too.
        const twins = `${dir}/twins.cove`;
        const example = name => ['Example:', '```cove', `int ${name} = 1;`, `int next = ${name};`, '```', ''];
        const twinsText = ['import c "pair.h";', '', '/**', ...['`LEFT`: a side.', '', ...example('same'),
            '`RIGHT`: the other.', '', ...example('other'), 'For both.', '', '```cove', 'int same = 1;',
            'int next = same;', '```', '', '`TOP`: a third.', '', ...example('same'), 'See: pair.h.']
            .map(line => ` * ${line}`.trimEnd()), ' */', '[[doc(LEFT, RIGHT, TOP)]];', '', 'int main() {',
            '    return LEFT - RIGHT - TOP;', '}', ''];
        fs.writeFileSync(`${dir}/pair.h`, '#define LEFT 1\n#define RIGHT 2\n#define TOP 3\n');
        fs.writeFileSync(twins, twinsText.join('\n'));
        await checkDocs(checkTarget(twins));
        // The examples of a hover that have links, each its number in the hover and its line, and the comment's line.
        const linksOf = async (document, name) => {
            const parts = partsOf(await hoverOn(document, 'LEFT - RIGHT - TOP', name));
            const whole = /\[The whole comment\]\([^)]*#(\d+)%2C1\)/.exec(parts.at(-1).value)[1];
            const examplesIn = part => (part.supportHtml ? 1 : part.value.split('```cove').length - 1);
            const before = n => parts.slice(0, n).reduce((sum, part) => sum + examplesIn(part), 0);

            return [...parts.flatMap((part, n) => (part.supportHtml
                ? [[before(n), Number(/#(\d+)%2C\d+" title/.exec(part.value)[1])]] : [])), Number(whole)];
        };
        const inserted = (at, ...lines) => twinsText.toSpliced(at, 0, ...lines);
        const own = twinsText.indexOf(' * int next = same;');
        const words = name => line => (line.startsWith(` * \`${name}\``) ? `${line} More.` : line);

        // The text now, and per name the examples with links: the number in the hover and that in the comment.
        for (const [now, shown] of [
            [twinsText, { LEFT: [[0, 0], [1, 2]], RIGHT: [[0, 1], [1, 2]], TOP: [[0, 2], [1, 3]] }],
            [inserted(1, '', ''), { LEFT: [[0, 0], [1, 2]], RIGHT: [[0, 1], [1, 2]], TOP: [[0, 2], [1, 3]] }],
            [twinsText.map(words('LEFT')).map(words('TOP')),
                { LEFT: [[0, 0], [1, 2]], RIGHT: [[0, 1], [1, 2]], TOP: [[0, 2], [1, 3]] }],
            [inserted(3, ...example('same').map(line => ` * ${line}`.trimEnd())),
                { LEFT: [[0, 1], [1, 3]], RIGHT: [[0, 2], [1, 3]], TOP: [[0, 3], [1, 4]] }],
            [twinsText.with(own, ' * int next = same + 1;'), { LEFT: [[1, 2]], TOP: [[0, 2], [1, 3]] }],
            [twinsText.toSpliced(own - 3, 6), { LEFT: [[1, 1]], TOP: [[0, 1], [1, 2]] }],
        ]) {
            const document = open(twins, now.join('\n'));
            vscode.workspace.textDocuments = now === twinsText ? [] : [document];
            const starts = now.flatMap((line, n) => (/^ \* int (same|other) = 1;$/.test(line) ? n + 1 : []));

            for (const [name, examples] of Object.entries(shown)) {
                assert.deepStrictEqual(await linksOf(document, name),
                    [...examples.map(([at, n]) => [at, starts[n]]), now.indexOf('/**') + 1],
                    `${name} in: ${now.join('\n')}`);
            }
        }

        vscode.workspace.textDocuments = [];

        // Of two equal examples each has its own links, however its fence starts; one whose fence stays open has none.
        const fences = `${dir}/fences.cove`;
        const fenced = opening => [`\`\`\`${opening}`, 'int same = 1;', 'int next = same;'];
        const fencesText = ['import c "pair.h";', '', ...[['LEFT', fenced('cove'), fenced('cove title'), '```'],
            ['RIGHT', fenced('cove title'), fenced('cove'), '```'], ['TOP', fenced('cove'), fenced('cove'), '']]
            .flatMap(([name, one, two, end]) => ['/**', ...['A side. See: pair.h.', '', ...one, '```', '', ...two, end]
                .map(line => ` * ${line}`.trimEnd()), ' */', `[[doc(${name})]];`, '']), 'int main() {',
            '    return LEFT - RIGHT - TOP;', '}', ''];
        fs.writeFileSync(fences, fencesText.join('\n'));
        await checkDocs(checkTarget(fences));
        const sames = fencesText.flatMap((line, n) => (line === ' * int same = 1;' ? n + 1 : []));

        const placed = { LEFT: sames.slice(0, 2), RIGHT: sames.slice(2, 4), TOP: [sames[4]] };

        for (const [name, expected] of Object.entries(placed)) {
            const parts = partsOf(await hoverOn(open(fences), 'LEFT - RIGHT - TOP', name));
            assert.deepStrictEqual(parts.filter(part => part.supportHtml)
                .map(part => Number(/#(\d+)%2C\d+" title/.exec(part.value)[1])), expected, name);
            assert.strictEqual(parts.map(part => part.value).join('').split('See: pair.h.').length, 2, name);
        }

        // A `cove` fence's line inside a hidden `~~~` fence, which this extension does not know, is no example's.
        const tildes = `${dir}/tildes.cove`;
        fs.writeFileSync(tildes, `import c "pair.h";

// \`LEFT\`: a.
// ~~~
// \`\`\`cove
// int same = 1;
// ~~~
//
// \`RIGHT\`: b.
//
// See: pair.h.
[[doc(LEFT, RIGHT, TOP)]];

int main() {
    return LEFT - RIGHT - TOP;
}
`);
        await checkDocs(checkTarget(tildes));
        const besideTildes = partsOf(await hoverOn(open(tildes), 'LEFT - RIGHT - TOP', 'RIGHT'));
        assert.match(besideTildes[0].value, /`RIGHT`: b\./);

        // Characters of HTML show as written, and an example of another file is found from a use.
        const marked = partsOf(await hoverOn(open(shapes), 'int marked(', 'marked'));
        assert.ok(readBack(marked[1].value).includes('bool less = a < b && c != "<b>" && &a != nullptr;'));
        assert.ok(!/<(?!\/?(?:pre|span|a)\b)/.test(marked[1].value));

        // An index older than the file, whose comment has its examples elsewhere, once more, in another order or edited:
        // the text stays the index's, and the examples whose place now can be told have their links.
        const [, first, second] = /( \* ```cove\n \* int a = 1;\n \* int b = a;\n \* ```\n) \*\n( \* ```cove\n \*\n \* int c = [^]*?```\n)/
            .exec(shapesText);
        const pair = `${first} *\n${second}`;

        for (const [now, links, above = ''] of [[pair, 2, '\n'], [`${first} *\n${pair}`, 2], [`${pair} *\n${second}`, 2],
            [`${second} *\n${first}`, 1], [pair.replace('int d = c', 'int d = c + 1'), 1], [first, 1]]) {
            const edited = open(shapes, `${above}${shapesText.replace(pair, now)}`);
            vscode.workspace.textDocuments = [edited];
            change({ document: edited, contentChanges: [{}] });
            const parts = await sameText(edited, 'int pair(', 'pair');
            assert.strictEqual(parts.filter(part => part.supportHtml).length, links, now);
        }

        vscode.workspace.textDocuments = [];
        change({ document: open(shapes), contentChanges: [] });

        // An example without an index, and hovers without one: a single Markdown, for the latter not by a promise.
        assert.ok(!Array.isArray((await hoverOn(open(shapes), 'int stray(', 'stray')).contents));
        assert.ok(!(hoverOn(open(shapes), 'int twice(int x) {', 'x)') instanceof Promise));
        assert.ok(!(hoverOn(open(shapes), 'int bare;', 'bare') instanceof Promise));
        assert.ok(hoverOn(open(shapes), 'int twice(int x) {', 'twice') instanceof Promise);

        // A check that takes longer than the wait: the plain hover after a second, and the next has the links.
        const late = `${dir}/late-cove`;
        fs.writeFileSync(late, `#!/bin/sh\nsleep 1.5\nexec "${process.env.COVE}" "$@"\n`, { mode: 0o755 });
        covePath = late;
        change({ document: open(shapes), contentChanges: [] });
        const asked = Date.now();
        assert.ok(!Array.isArray((await hoverOn(open(shapes), 'int twice(int x) {', 'twice')).contents));
        assert.ok(Date.now() - asked < 1400);
        await ask(open(shapes), 'int four = shapes::twice(2)', 'twice');
        assert.strictEqual(partsOf(await hoverOn(open(shapes), 'int twice(int x) {', 'twice')).length, 3);
        covePath = process.env.COVE;
        change({ document: open(shapes), contentChanges: [] });

        // A trait impl's function shows the trait's comment too, and both examples have their links; a type parameter
        // shows single items and never an example.
        const both = partsOf(await hoverOn(open(shapes), 'int size() const { return 1; }', 'size'));
        assert.deepStrictEqual(both.map(part => Boolean(part.supportHtml)), [false, true, false, true]);
        assert.match(both[2].value, /From `Sized::size`:/);
        assert.ok(readBack(both[1].value).includes('int own = 1') && readBack(both[3].value).includes('int inherited = 2'));
        assert.ok(!(hoverOn(open(shapes), 'T same<T>(T v)', 'T>') instanceof Promise));
    }

    // Nothing at a comment, a string, a number or a keyword; outside a cove fence, no check starts either.
    const document = open(shapes);

    for (const [line, text] of [['// twice as much', 'twice'], ['"é twice"', 'twice'], ['twice(2)', '2'],
        ['* import shapes', 'import']]) {
        assert.strictEqual(await ask(document, line, text), null, line);
    }

    change({ document, contentChanges: [] });
    let count = spawned.length;

    for (const [line, text] of [['```cove', 'cove'], ['Twice `x`, not twice', 'twice'], ['plain = twice', 'twice'],
        ['return 2 * x', 'x'], ['int thrice(', 'thrice']]) {
        assert.strictEqual(await ask(document, line, text), null, line);
    }

    assert.strictEqual(spawned.length, count);

    // One example is checked once, as a file and as a body, until a document or a setting changes.
    const twice = () => ask(document, 'int four = shapes::twice(2)', 'twice');
    await Promise.all([twice(), ask(document, 'assert(four', 'four')]);
    await twice();
    assert.strictEqual(spawned.length, count + 2);
    assert.ok(spawned.slice(count).every(args => args === 'check --index --entry source/cove_doc_example.cove --unsaved'));

    for (const forget of [change, save, configure, close]) {
        count = spawned.length;
        forget({ document, contentChanges: [] });
        assert.ok(await twice());
        assert.strictEqual(spawned.length, count + 2);
    }

    // An unsaved line above the declaration moves the example and its target.
    const [, before] = await twice();
    const moved = open(shapes, `\n${shapesText}`);
    vscode.workspace.textDocuments = [moved];
    change({ document: moved, contentChanges: [{}] });
    const [, after] = await ask(moved, 'int four = shapes::twice(2)', 'twice');
    assert.deepStrictEqual([after.line, after.character], [before.line + 1, before.character]);
    vscode.workspace.textDocuments = [];

    // Also in a file of std, which cove names through its link: the target is a place of the open file, its column too,
    // from the text sent; and a target in another unsaved file of std is a place of that file.
    // The same where the editor names the files through a link of its own.
    fs.symlinkSync(std, `${dir}/linked`);
    for (const [asked, edited, line, name, declaration, root = std] of [
        ['math', 'math', 'half_turn.rotate_all(rim', 'rotate_all', 'inline void rotate_all(Slice<const Vec3f>',
            `${dir}/linked`],
        ['math', 'math', 'half_turn.rotate_all(rim', 'rotate_all', 'inline void rotate_all(Slice<const Vec3f>'],
        ['ops', 'string', 'String typed, string::Error e = String::from(', 'from', ' from(']]) {
        const [from, to] = [`${root}/${asked}.cove`, `${root}/${edited}.cove`];

        for (const added of [1, 2, 3, 4]) {
            const lines = `${'\n'.repeat(added)}${fs.readFileSync(to, 'utf8')}`;
            const unsaved = open(to, lines);
            vscode.workspace.textDocuments = [unsaved];
            change({ document: unsaved, contentChanges: [{}] });
            const [file, at] = await ask(from === to ? unsaved : open(from), line, name);

            assert.strictEqual(file, to);
            assert.ok(lines.split('\n')[at.line].slice(at.character).startsWith(name), `${added} lines added`);
            assert.ok(lines.split('\n')[at.line].includes(declaration));
        }
    }

    // A diagnostic in such a file has its column, and its fixes their offsets, from the text sent.
    const sentText = '\n\n\n    int wrong = x;\n';
    const [wrong] = parseDiagnostics(dir, 'home/std/string.cove:4:17: error: no x\nfix\tOne\t0\t0\tz\n',
        new Map([[`${std}/string.cove`, sentText]])).get(`${dir}/home/std/string.cove`);
    assert.deepStrictEqual([wrong.range.at, wrong.text], [[3, 16, 3, 17], sentText]);
    vscode.workspace.textDocuments = [];
    change({ document, contentChanges: [] });

    // A target's file that changes on disk with no event of the editor: the kept answer no longer holds.
    const askedFrom = open(more);
    const inShapes = async () => (await ask(askedFrom, 'shapes::twice(1)', 'twice'))[1].line;
    const unchanged = await inShapes();
    fs.writeFileSync(shapes, `\n\n${shapesText}`);
    assert.strictEqual(await inShapes(), unchanged + 2);
    fs.writeFileSync(shapes, shapesText);
    assert.strictEqual(await inShapes(), unchanged);

    // No check where the extension may start none, and no message from a cove that rejects --entry or cannot start.
    count = spawned.length;
    checkOnSave = false;
    assert.strictEqual(await twice(), null);
    checkOnSave = true;
    vscode.workspace.isTrusted = false;
    assert.strictEqual(await twice(), null);
    vscode.workspace.isTrusted = true;
    assert.strictEqual(spawned.length, count);
    const told = warnings.length;

    for (const cove of [`${process.cwd()}/old-cove`, `${process.cwd()}/no-cove`]) {
        covePath = cove;
        configure();
        assert.strictEqual(await twice(), null);
    }

    assert.strictEqual(warnings.length, told);
    covePath = process.env.COVE;
    delete process.env.COVE_HOME;
    docStore.useLinks(null);
}).catch(error => {
    console.error(error);
    process.exit(1);
});
END
fi

# The debugger scripts and the profile converter parse as Python 3.9, their stated minimum, and the debugger scripts
# evaluate no annotation at load, where 3.9 cannot read `str | None`.
python3 - "$ext/debugger/cove_gdb.py" "$ext/debugger/cove_lldb.py" "$repo/tools/perf2cpuprofile.py" <<'END'
import ast, sys
for path in sys.argv[1:]:
    text = open(path).read()
    ast.parse(text, path, feature_version=(3, 9))
    assert path.endswith("perf2cpuprofile.py") or "from __future__ import annotations" in text.splitlines(), path
END

# The values of std's types and the Cove names of frames, through the debugger scripts. Each part needs its debugger.
cat >printers.cove <<'END'
import std::string { Str, String };
import std::list { List, SmallList, Cap4 };
import std::error { Error };

struct Point {
    int x;
    int y;
}

impl Point {
    int sum() const {
        return self.x + self.y;
    }
}

// A struct named `ret`: a List of it ends in `__ret` as a method's results struct does, yet is a List.
struct ret {
    int a;
}

int twice(int x) {
    return x * 2;
}

int main() {
    Str view = "hello";
    String small = {};
    String big = {};
    List<int> numbers = {};
    SmallList<int, Cap4> few = {};
    SmallList<int, Cap4> many = {};
    Error ok = {};
    Error bad = { 2, 1 };
    Point p = { 3, 4 };
    List<ret> rets = {};
    ret five = { 5 };

    (void)rets.push(five);
    (void)small.append("short");
    (void)big.append("a string that is too long to stay inline");

    for (int i = 0; i < 6; i++) {
        (void)numbers.push(i * 10);
        (void)many.push(i);
    }

    (void)few.push(7);
    (void)many.push(60);
    int last, bool popped = many.pop();
    [[inline]] int doubled = twice(rets.at(0).a);

    return p.sum() + (int)view.len + ok.code + bad.code + last + popped + doubled - 85;
}
END
"$COVE" build printers.cove -o printers

# A C program's own `a__b` is no Cove name: with no names file, its frame keeps the C name.
printf 'int a__b(void) { return 0; }\nint main(void) { return a__b(); }\n' >plain.c
cc -g -O0 plain.c -o plain

if command -v gdb >/dev/null; then
    # Frames by the names file: a generic copy with its type arguments, then an [[inline]] copy, then a method.
    gdb -batch -nx -ex 'set debuginfod enabled off' -ex "source $ext/debugger/cove_gdb.py" \
        -ex 'break std__list__List__push__int' -ex 'break printers__twice__always_inline__' -ex 'break printers__Point__sum' \
        -ex run -ex 'bt 1' -ex 'delete 1' -ex continue -ex 'bt 1' -ex continue -ex 'bt 2' -ex up -ex 'p view' \
        -ex 'p small' -ex 'p big' -ex 'p numbers' -ex 'p few' -ex 'p many' -ex 'p ok' -ex 'p bad' -ex 'p rets' \
        -ex 'info locals' ./printers >gdb.out 2>&1
    grep -q '^#0  std::list::List<int>::push (' gdb.out
    grep -q '^#0  printers::twice (' gdb.out
    grep -q '^#0  printers::Point::sum (' gdb.out
    grep -qF '= len 1, cap 4 = {{a = 5}}' gdb.out
    grep -qF '= "hello" (len 5)' gdb.out
    grep -qF '= "short" (len 5, inline)' gdb.out
    grep -qF '= "a string that is too long to stay inline" (len 40, cap ' gdb.out
    grep -qF '= len 6, cap 8 = {0, 10, 20, 30, 40, 50}' gdb.out
    grep -qF '= len 1, cap 4, inline = {7}' gdb.out
    grep -qF '= len 6, cap 8 = {0, 1, 2, 3, 4, 5}' gdb.out
    grep -qF '= success' gdb.out
    grep -qF '= code 2, domain ERRNO' gdb.out
    grep -qF '__ = {_0 = 60, _1 = true}' gdb.out    # pop's results struct, not a List
    gdb -batch -nx -ex 'set debuginfod enabled off' -ex "source $ext/debugger/cove_gdb.py" -ex 'break a__b' -ex run \
        -ex 'bt 1' ./plain >plain.out 2>&1
    grep -q '^#0  a__b (' plain.out
fi

if command -v lldb >/dev/null; then
    PYTHONDONTWRITEBYTECODE=1 lldb -b -o "command script import $ext/debugger/cove_lldb.py" -o 'b printers__Point__sum' -o run -o 'frame select 1' \
        -o 'frame variable' ./printers >lldb.out 2>&1
    grep -qF 'view = "hello" (len 5)' lldb.out
    grep -qF 'small = "short" (len 5, inline)' lldb.out
    grep -qF 'big = "a string that is too long to stay inline" (len 40, cap ' lldb.out
    grep -qF 'numbers = len 6, cap 8 {' lldb.out
    grep -qF 'few = len 1, cap 4, inline {' lldb.out
    grep -qF '[5] = 50' lldb.out
    grep -qF 'ok = success' lldb.out
    grep -qF 'bad = code 2, domain ERRNO' lldb.out
    grep -qF '_0 = 60' lldb.out
    grep -qF 'rets = len 1, cap 4 {' lldb.out
fi
