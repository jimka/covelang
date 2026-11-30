# Preprocessor

Preprocessor lines pass through uninterpreted; known gaps only.

## Known gaps

- Preprocessor lines are passed through to the module's `.c` and read by libclang with the module's C file, but the frontend does not apply them to Cove code: a type definition that uses a macro no `import c` header defines (an array size, say) fails to compile from `cove_types.h`, and Cove declarations inside lines an `#if` skips still count, as do the diagnostics of their bodies, such as must-use; the names on skipped lines are asked of the C compiler at their place, which skips them too, and the calls there are not checked (spec 2.4, until unseen-c-types).
