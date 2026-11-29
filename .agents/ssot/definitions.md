# Definitions

Struct, union, enum, impl and trait definitions end at `}`; no declarators after a named struct body; statements still need `;`.

## Decisions

Struct/union/enum/impl/trait definitions end at `}`; declarators after a named struct body are rejected. Statements still need `;`.
