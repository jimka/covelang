// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// The Cove extension's entry point (docs/editors.md). Each feature lives in a file of its own and registers itself
// here; the extension needs no package beyond VS Code's API and Node's own modules.
'use strict';

const { registerCheckOnSave } = require('./check');
const { registerCompletion } = require('./completion');
const { registerDebugSetup } = require('./debug');
const { registerExamples } = require('./examples');
const { registerExtract } = require('./extract');
const { registerFixes } = require('./fixes');
const { registerFormatting } = require('./format');
const { registerUnusedImports } = require('./imports');
const { registerParameterHints } = require('./hints');
const { registerIndex } = require('./index');
const { registerModuleMoves } = require('./module');
const { registerNavigation } = require('./navigation');
const { registerQualify } = require('./qualify');
const { registerRename } = require('./rename');
const { registerChangeSignature } = require('./signature');
const { registerSkipped } = require('./skipped');
const { registerUnimported } = require('./unimported');

/**
 * Start every feature. VS Code disposes what they register, through `context`, when the extension stops.
 *
 * @param context - the extension's context.
 */
function activate(context) {
    const index = registerIndex(context);
    const { checkNow, settle } = registerCheckOnSave(context, index);
    index.useSettle(settle);
    registerExamples(context, index);
    registerRename(context, index, checkNow);
    registerExtract(context);
    registerFixes(context);
    registerFormatting(context);
    registerChangeSignature(context, index, checkNow);
    registerQualify(context, index, checkNow);
    registerModuleMoves(context, index, checkNow);
    registerUnusedImports(context, index);
    registerSkipped(context, index);
    registerCompletion(context);
    registerUnimported(context);
    registerParameterHints(context);
    registerNavigation(context, index, checkNow);
    registerDebugSetup(context);
}

module.exports = { activate };
