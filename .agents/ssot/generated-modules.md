# Generated modules

`import generate <generator> <module path>;` imports a module that a generator writes at build time from a schema found by module search, such as `import generate proto api::v1::bench;` for `source/api/v1/bench.proto`. Decided, not implemented, not in the spec yet.

## Decisions

User decisions (2026-12-22, [research/protobuf.md](../../research/protobuf.md), its follow-up discussion):

- The `.cove` file that uses generated code declares the generation, as `import c … link` declares a library: the build-time dependency stands where it is used, and a single file or script can use it. A section of `cove.project` was the alternative.
- The line names the schema, not the tool, so replacing a tool (protoc by a parser of Cove's own) changes no user code.
- The schema is named by a module path, not a string: it is found as a `.cove` file would be (source root, `COVE_PATH`, the system directory), and the generated module's name follows from its place, so binding, `as`, import lists, unused-import warnings and `cove deps` work as for any import. A schema's file name must then be a valid module segment. The schema's own namespace (a `.proto` file's `package`) does not name the module.
- The word `generate` stays: it tells the reader that a tool runs at build time, and it leaves an open slot for generators that a project registers itself, a name mapped to a command, which the user wants to keep as an option.
- The generation runs as a build step, not as files checked in.

## Open

- How a project registers a generator, and how the build checks that a generator's tool is installed, as `pkg` checks a package.
- Incremental builds, the editor index and `cove check` on generated modules.
- The first generator is `proto` ([protobuf.md](protobuf.md)). Its plugin, `protoc-gen-cove`, is done: a module's name follows from its file's path, what a module needs to choose stands in the `.proto` file, and the plugin takes no parameter, so the import line needs none.
