# Module names

A namespace of their own, looked up only before `::`, where a module wins; a bare name never names a module.

## Decisions

Module names have a namespace of their own and are looked up only before `::`, where a module wins over a type or trait of the same name; a bare name never refers to a module, and one that only a module has is left to the C compiler (spec 2.5). A module name and a selectively imported name may match (`import a::b { b };`), but selectively imported names still clash with the module's own declarations.
