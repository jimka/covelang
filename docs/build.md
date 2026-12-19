# Building Cove Programs

`cove` builds either a project or a single file. A project is a directory with a `cove.project` file and its sources in `source/`; a single file is a file named on the command line, normally a `.cove` file, together with the modules it imports.

The reference has these pages:

- [Projects and packages](build/projects.md)
    - [Creating a project](build/projects.md#creating-a-project)
    - [Layout](build/projects.md#layout)
    - [Finding modules](build/projects.md#finding-modules)
    - [cove.project](build/projects.md#coveproject)
    - [Packages](build/projects.md#packages)
- [The command line](build/commands.md)
    - [Commands](build/commands.md#commands)
    - [Scripts](build/commands.md#scripts)
    - [Watching](build/commands.md#watching)
    - [Checking](build/commands.md#checking)
    - [Formatting](build/commands.md#formatting)
- [Editor index and extract query](build/editor-index.md)
    - [The editor index](build/editor-index.md#the-editor-index)
    - [The extract query](build/editor-index.md#the-extract-query)
- [Queries](build/queries.md)
    - [For AI agents](build/queries.md#for-ai-agents)
- [Tests and benchmarks](build/testing.md)
    - [Testing](build/testing.md#testing)
    - [Benchmarks](build/testing.md#benchmarks)
- [Compiling](build/compiling.md)
    - [Instruction sets](build/compiling.md#instruction-sets)
    - [The compile commands](build/compiling.md#the-compile-commands)
    - [Incremental builds](build/compiling.md#incremental-builds)
    - [The C header cache](build/compiling.md#the-c-header-cache)
- [Container images](build/container-images.md)
