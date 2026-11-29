# Preprocessor

Preprocessor lines pass through uninterpreted; known gaps only.

## Known gaps

- Preprocessor lines are passed through to the module's `.c` without being interpreted, so a type definition that uses a macro no `import c` header defines (an array size, say) fails to compile from `cove_types.h`, and `#if` around declarations is ignored by the frontend.
