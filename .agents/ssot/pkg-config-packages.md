# pkg-config packages

`import c "h" pkg "p";`; flags from `[pkg.<name>]`, else from pkg-config.

## Decisions

pkg-config packages (spec 2.4, [pkg-config.md](../../plans/implemented/pkg-config.md)): `import c "png.h" pkg "libpng";` is its own clause after `link`, and a package takes the place a `link` library would have in the link order. Its flags come from a `[pkg.<name>]` table in `cove.project` (keys `cflags` and `ldflags`), which replaces pkg-config for that package, else from pkg-config, run once with `--cflags` and once with `--libs` per package per run; `$PKG_CONFIG` picks the tool.

## Plan choices

From the driver-process-facts plan (2026-12-02), not the user's and open to change: pkg-config runs through `run_captured`, its stderr shown whatever its status and its stdout split into flags as a POSIX shell splits words (`split_command`), so an escaped space stays in its flag; `$PKG_CONFIG` is split the same way.
