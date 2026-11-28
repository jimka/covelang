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
const Module = require('module');
const load = Module._load;
const warnings = [];
let saved = null; // the save handler check.js registers
let checked = null; // a promise of the end of the last check started
const spawned = []; // the arguments of each check started
const vscode = {
    DiagnosticSeverity: { Error: 0, Warning: 1, Information: 2 },
    Range: class { constructor(...at) { this.at = at; } },
    Diagnostic: class { constructor(range, message, severity) { Object.assign(this, { range, message, severity }); } },
    SemanticTokensLegend: class {},
    EventEmitter: class {
        constructor() { this.listeners = []; this.event = listener => this.listeners.push(listener); }
        fire() { this.listeners.forEach(listener => listener()); }
    },
    Uri: { file: fsPath => ({ fsPath }) },
    languages: {
        createDiagnosticCollection: () => ({ set() {}, delete() {}, dispose() {} }),
        registerDefinitionProvider() {},
        registerHoverProvider() {},
        registerReferenceProvider() {},
        registerDocumentSymbolProvider() {},
        registerDocumentSemanticTokensProvider() {},
    },
    window: { showWarningMessage: message => warnings.push(message) },
    workspace: {
        isTrusted: true,
        getConfiguration: () => ({ get: key => ({ checkOnSave: true, path: process.env.COVE })[key] }),
        onDidSaveTextDocument: handler => { saved = handler; },
        onDidOpenTextDocument() {},
        onDidGrantWorkspaceTrust() {},
        textDocuments: [],
    },
};
const spawn = (...args) => {
    const child = childProcess.spawn(...args);
    spawned.push(args[1].join(' '));
    checked = new Promise(resolve => child.on('close', () => setImmediate(resolve)));
    return child;
};
Module._load = (request, ...rest) =>
    request === 'vscode' ? vscode : request === 'child_process' ? { ...childProcess, spawn } : load(request, ...rest);
const { registerCheckOnSave, checkTarget, parseDiagnostics } = require(`${process.env.EXT}/check.js`);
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

// A failure with no located diagnostic warns once, not at every save, until its text changes or a check succeeds: in
// a library with neither source/main.cove nor a test file, cove has nothing to check. Each check hands its stdout, the
// index, to index.js's store.
const indexed = [];
(async () => {
    const store = { has: () => false, update: (target, text) => indexed.push(text), onDidChange() {} };
    registerCheckOnSave({ subscriptions: [] }, store);
    const document = file => ({ languageId: 'cove', uri: { scheme: 'file', fsPath: file } });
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
    assert.match(indexed[2], /^top\tsource\/twice_test\.cove\t3\t15\t7\tfunction\t/m);
    fs.rmSync(`${lib}/source/twice_test.cove`);
    await save(`${lib}/source/twice.cove`);
    assert.strictEqual(warnings.length, 2);

    // A project's program and its test build share the project's slot, so a check of one may hold it when a file of
    // the other opens, or a save of the other may replace it: each still gets its index without a save of its own.
    const { registerIndex } = require(`${process.env.EXT}/index.js`);
    const both = [1, 2].map(n => `${process.cwd()}/both${n}`);
    vscode.workspace.textDocuments = [document(`${both[0]}/source/main.cove`), document(`${both[0]}/source/main_test.cove`)];
    let index = registerIndex({ subscriptions: [] });
    registerCheckOnSave({ subscriptions: [] }, index);
    await checked;
    await checked;
    assert.deepStrictEqual(spawned.slice(-2), ['check --index', 'check --tests --index']);
    assert.ok(index.has(checkTarget(`${both[0]}/source/main.cove`)) && index.has(checkTarget(`${both[0]}/source/main_test.cove`)));
    vscode.workspace.textDocuments = [document(`${both[1]}/source/main.cove`)];
    index = registerIndex({ subscriptions: [] });
    registerCheckOnSave({ subscriptions: [] }, index);
    saved(document(`${both[1]}/source/main_test.cove`));
    await checked;
    await checked;
    assert.deepStrictEqual(spawned.slice(-3), ['check --index', 'check --tests --index', 'check --index']);
    assert.ok(index.has(checkTarget(`${both[1]}/source/main.cove`)));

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
})().catch(error => {
    console.error(error);
    process.exit(1);
});

const { parseIndex, lineMapping, declarationOf } = require(`${process.env.EXT}/index.js`);
const index = parseIndex(proj, 'decl\tsource/main.cove\t2\t9\t2\tvariable\tsource/main.cove\t2\t9\t\n' +
    'use\tsource/main.cove\t2\t14\t1\tvariable\t\t0\t0\t\nshorter\tline\n');
const records = index.get(`${proj}/source/main.cove`).records;
assert.deepStrictEqual(records.map(r => [r.role, r.line, r.start, r.end, r.kind]), [['decl', 1, 8, 9, 'variable'], ['use', 1, 12, 13, 'variable']]);
assert.deepStrictEqual(records[0].target, { file: `${proj}/source/main.cove`, line: 1, character: 8 });
assert.strictEqual(records[1].target, null);
const moved = lineMapping(['a', 'b', 'c', 'd'], ['a', 'x', 'y', 'c', 'd']);
assert.deepStrictEqual([0, 1, 2, 3].map(moved.toCurrent), [0, -1, 3, 4]);
assert.deepStrictEqual([0, 1, 2, 3, 4].map(moved.toSaved), [0, -1, -1, 2, 3]);
assert.strictEqual(declarationOf(['    struct Point {'], 0), 'struct Point');
const { membersAt, moduleNames } = require(`${process.env.EXT}/completion.js`);
fs.writeFileSync(`${proj}/source/shapes.cove`, 'struct Base {\n    int id;\n}\n\nstatic int hidden;\n');
fs.writeFileSync(`${proj}/source/use.cove`, 'import shapes;\n\nvoid f(const Circle *c) {\n}\n');
const shapes = parseIndex(proj, [
    'use\tsource/use.cove\t1\t8\t6\tnamespace\tsource/shapes.cove\t1\t1\t',
    'decl\tsource/use.cove\t3\t22\t1\tparameter\tsource/use.cove\t3\t22\tconst struct Circle *',
    'top\tsource/shapes.cove\t1\t8\t4\tstruct\tsource/shapes.cove\t1\t8\t',
    'top\tsource/shapes.cove\t5\t12\t6\tvariable\tsource/shapes.cove\t5\t12\t',
    'member\tstruct Base\tid\tproperty\tsource/shapes.cove\t2\t9\tint',
    'member\tstruct Base\tident\tmethod\tsource/shapes.cove\t9\t9\tint (const struct Base *)',
    'member\tstruct Base\thidden\tmethod\tsource/hidden.cove\t4\t9\tint (const struct Base *)',
    'member\tstruct Base\tpassed\tmethod\tsource/passed.cove\t4\t9\tint (const struct Base *)',
    'member\tstruct Circle\tbase\tcomposed\tsource/shapes.cove\t12\t18\tstruct Base',
    'member\tstruct Circle\tr\tproperty\tsource/shapes.cove\t13\t9\tint',
    'scope\tsource/use.cove\tsource/use.cove',
    'scope\tsource/use.cove\tsource/shapes.cove',
    'scope\tsource/use.cove\tsource/passed.cove',
].join('\n'));
const file = `${proj}/source/use.cove`;
const use = shapes.get(file);
const typed = text => {
    const current = [...use.lines.slice(0, 3), text, ...use.lines.slice(3)];
    const members = membersAt({ index: shapes, entry: use, mapping: lineMapping(use.lines, current) }, file, 3, text);
    return members && [...members.keys()].sort();
};
assert.deepStrictEqual(typed('    c.'), ['base', 'id', 'ident', 'passed', 'r']);
assert.deepStrictEqual(typed('    f(c.base.i'), ['id', 'ident', 'passed']);
assert.strictEqual(typed('    c.base.ident().'), null);
assert.strictEqual(typed('    d.'), null);
fs.writeFileSync(`${proj}/source/app.cove`, 'import lib;\n');
const libs = parseIndex(proj, [
    'use\tsource/app.cove\t1\t8\t3\tnamespace\tsource/lib.cove\t1\t1\t',
    'passes\tsource/lib.cove\tsource/whole.cove',
    'passes\tsource/whole.cove\tsource/deeper.cove',
    'export\tsource/deeper.cove\tdeep_c\tfunction\tsource/deep.h\t1\t5\t0',
    'export\tsource/deeper.cove\tdeeper_fn\tfunction\tsource/deeper.cove\t3\t5\t0',
    'export\tsource/lib.cove\tLIB_LIMIT\tmacro\tsource/lib.h\t4\t9\t0',
    'export\tsource/lib.cove\t__listed\tfunction\tsource/lib.h\t3\t5\t0',
    'export\tsource/lib.cove\thelper\tfunction\tsource/lib.cove\t10\t12\t1',
    'export\tsource/lib.cove\tkept\tfunction\tsource/part.cove\t1\t5\t0',
    'export\tsource/lib.cove\town\tfunction\tsource/lib.cove\t6\t5\t0',
    'export\tsource/lib.cove\t_helper\tfunction\tsource/lib.cove\t14\t5\t0',
    'export\tsource/lib.cove\twhole_helper\tnone\t\t0\t0\t0',
    'export\tsource/part.cove\tdropped\tfunction\tsource/part.cove\t5\t5\t0',
    'export\tsource/whole.cove\twhole_fn\tfunction\tsource/whole.cove\t3\t5\t0',
    'export\tsource/whole.cove\twhole_helper\tfunction\tsource/whole.cove\t7\t12\t1',
].join('\n'));
const app = `${proj}/source/app.cove`;
const inApp = { index: libs, entry: libs.get(app), mapping: lineMapping(libs.get(app).lines, libs.get(app).lines) };
const reached = ['LIB_LIMIT', '__listed', 'deep_c', 'deeper_fn', 'kept', 'own', 'whole_fn'];
assert.deepStrictEqual([...moduleNames(inApp, app, 'lib').keys()].sort(), reached);
libs.tests.add(app);
assert.deepStrictEqual([...moduleNames(inApp, app, 'lib').keys()].sort(), [...reached, 'helper'].sort());
assert.strictEqual(moduleNames(inApp, app, 'other').size, 0);
// Against a real index: a call's struct result, an array's element, `?.`, promotion one depth at a time (Outer's
// depth-1 `deep` is a long, not Base's depth-2 int), a `_` field of another file hidden, and an impl on `int` offered
// for an `int` only, not for an array.
const chain = `${process.cwd()}/chain`;
fs.mkdirSync(`${chain}/source`, { recursive: true });
fs.writeFileSync(`${chain}/cove.project`, '[project]\nname = "chain"\n');
fs.writeFileSync(`${chain}/source/kit.cove`, ['struct View {\n    int len;\n}\n', 'struct Text {\n    int n;\n}\n',
    'impl Text {\n    View view() const {\n        return (View){ self.n };\n    }\n}\n',
    'struct Item {\n    int weight;\n    int _hidden;\n}\n', 'struct Base {\n    int deep;\n}\n',
    'struct Mid {\n    compose Base b;\n}\n', 'struct D {\n    long deep;\n}\n',
    'struct Outer {\n    compose Mid c;\n    compose D d;\n}\n',
    'impl int {\n    int doubled() const {\n        return 2 * *self;\n    }\n}\n'].join('\n'));
fs.writeFileSync(`${chain}/source/main.cove`, 'import kit { Text, Item, Outer };\n\nint main() {\n    Text t = {};\n' +
    '    Item arr[4] = {};\n    Outer o = {};\n    Text *pt = &t;\n\n    return 0;\n}\n');
const real = parseIndex(chain, childProcess.execFileSync(process.env.COVE, ['check', '--index'], { cwd: chain }).toString());
const mainFile = `${chain}/source/main.cove`;
const at = text => {
    const entry = real.get(mainFile);
    const current = [...entry.lines.slice(0, 7), text, ...entry.lines.slice(7)];
    return membersAt({ index: real, entry, mapping: lineMapping(entry.lines, current) }, mainFile, 7, text);
};
const names = text => at(text) && [...at(text).keys()].sort();
assert.deepStrictEqual(names('    t.view().'), ['len']);
assert.deepStrictEqual(names('    pt?.view().'), ['len']);
assert.deepStrictEqual(names('    arr[t.n].'), ['weight']);
assert.deepStrictEqual(names('    o.'), ['b', 'c', 'd', 'deep']);
assert.strictEqual(at('    o.').get('deep').type, 'long');
assert.deepStrictEqual(names('    t.n.'), ['doubled']);
assert.strictEqual(at('    arr.'), null);
END
fi

# The values of std's types and the Cove names of frames, through the debugger scripts. Each part needs its debugger.
cat >printers.cove <<'END'
import std::string { Str, String };
import std::vec { Vec, SmallVec, Cap4 };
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

int main() {
    Str view = "hello";
    String small = {};
    String big = {};
    Vec<int> numbers = {};
    SmallVec<int, Cap4> few = {};
    SmallVec<int, Cap4> many = {};
    Error ok = {};
    Error bad = { 2, 1 };
    Point p = { 3, 4 };

    (void)small.append("short");
    (void)big.append("a string that is too long to stay inline");

    for (int i = 0; i < 6; i++) {
        (void)numbers.push(i * 10);
        (void)many.push(i);
    }

    (void)few.push(7);
    (void)many.push(60);
    int last, bool popped = many.pop();

    return p.sum() + (int)view.len + ok.code + bad.code + last + popped - 75;
}
END
"$COVE" build printers.cove -o printers

if command -v gdb >/dev/null; then
    gdb -batch -nx -ex 'set debuginfod enabled off' -ex "source $ext/debugger/cove_gdb.py" -ex 'break printers__Point__sum' \
        -ex run -ex 'bt 2' -ex up -ex 'p view' -ex 'p small' -ex 'p big' -ex 'p numbers' -ex 'p few' -ex 'p many' \
        -ex 'p ok' -ex 'p bad' -ex 'info locals' ./printers >gdb.out 2>&1
    grep -q '^#0  printers::Point::sum (' gdb.out
    grep -qF '= "hello" (len 5)' gdb.out
    grep -qF '= "short" (len 5, inline)' gdb.out
    grep -qF '= "a string that is too long to stay inline" (len 40, cap ' gdb.out
    grep -qF '= len 6, cap 8 = {0, 10, 20, 30, 40, 50}' gdb.out
    grep -qF '= len 1, cap 0 = {7}' gdb.out
    grep -qF '= len 6, cap 8 = {0, 1, 2, 3, 4, 5}' gdb.out
    grep -qF '= success' gdb.out
    grep -qF '= code 2, domain ERRNO' gdb.out
    grep -qF '__ = {_0 = 60, _1 = true}' gdb.out    # pop's results struct, not a Vec
fi

if command -v lldb >/dev/null; then
    PYTHONDONTWRITEBYTECODE=1 lldb -b -o "command script import $ext/debugger/cove_lldb.py" -o 'b printers__Point__sum' -o run -o 'frame select 1' \
        -o 'frame variable' ./printers >lldb.out 2>&1
    grep -qF 'view = "hello" (len 5)' lldb.out
    grep -qF 'small = "short" (len 5, inline)' lldb.out
    grep -qF 'big = "a string that is too long to stay inline" (len 40, cap ' lldb.out
    grep -qF 'numbers = len 6, cap 8 {' lldb.out
    grep -qF 'few = len 1, cap 0 {' lldb.out
    grep -qF '[5] = 50' lldb.out
    grep -qF 'ok = success' lldb.out
    grep -qF 'bad = code 2, domain ERRNO' lldb.out
    grep -qF '_0 = 60' lldb.out
fi
