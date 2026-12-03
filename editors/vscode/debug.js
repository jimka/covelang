// Part of Cove, under the Apache License v2.0 with LLVM Exceptions.
// See https://github.com/jimka/covelang/blob/main/LICENSE for license information.
// SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception

// Debugging: Cove needs no debug adapter of its own, since #line makes gdb and LLDB stop on Cove lines. This file adds
// the debugger scripts in debugger/ to the C/C++ extension's and CodeLLDB's launches.
'use strict';

const path = require('path');
const vscode = require('vscode');

/**
 * Load debugger/cove_gdb.py into every launch of the C/C++ extension with gdb (type `cppdbg`), and
 * debugger/cove_lldb.py into every CodeLLDB launch (type `lldb`), while the extension is active.
 *
 * @param context - the extension's context, which also gives the scripts' directory.
 */
function registerDebugSetup(context) {
    const gdbScript = path.join(context.extensionPath, 'debugger', 'cove_gdb.py');
    const lldbScript = path.join(context.extensionPath, 'debugger', 'cove_lldb.py');

    context.subscriptions.push(
        vscode.debug.registerDebugConfigurationProvider('cppdbg', {
            resolveDebugConfiguration: (_folder, config) => withGdbScript(config, gdbScript),
        }),
        vscode.debug.registerDebugConfigurationProvider('lldb', {
            resolveDebugConfiguration: (_folder, config) => withLldbScript(config, lldbScript),
        }),
    );
}

/**
 * A cppdbg launch configuration that also turns on gdb's pretty-printers and frame filters and loads the gdb script.
 * A gdb that cannot load the script, one built without Python for instance, stops the launch with its own message,
 * where an ignored failure would look like a program without a names file. An empty configuration, which asks the
 * C/C++ extension to make one, and one for another debugger stay as they are.
 *
 * @param config - the launch configuration.
 * @param script - the absolute path of cove_gdb.py.
 * @returns the configuration, changed in place.
 */
function withGdbScript(config, script) {
    if (!config.type || (config.MIMode ?? 'gdb') !== 'gdb') {
        return config;
    }

    config.setupCommands = [
        ...(config.setupCommands ?? []),
        { text: '-enable-pretty-printing', ignoreFailures: true },
        { text: '-enable-frame-filters', ignoreFailures: true },
        { text: `-interpreter-exec console "source ${script}"`, ignoreFailures: false },
    ];

    return config;
}

/**
 * A CodeLLDB launch configuration that also loads the LLDB script; an empty configuration stays as it is.
 *
 * @param config - the launch configuration.
 * @param script - the absolute path of cove_lldb.py.
 * @returns the configuration, changed in place.
 */
function withLldbScript(config, script) {
    if (!config.type) {
        return config;
    }

    config.initCommands = [...(config.initCommands ?? []), `command script import "${script}"`];

    return config;
}

module.exports = { registerDebugSetup };
