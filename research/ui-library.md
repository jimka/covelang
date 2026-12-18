# A UI library for Cove: layers, immediate mode, and what std and the language need

Date: 2026-12-18. Scope: how Cove should get a UI library for games, tools and desktop applications, and which parts belong in `std` and which in `ext::`. It also covers what the terminal interfaces of ROADMAP.md can share with it, and which language features and std modules it needs first. It follows a discussion with the user on the same day, in which three points were agreed or leaned towards:

- Platform-agnostic parts go in `std`, and platform-specific parts in `ext::`.
- Immediate mode has the greater short-term pay-off, while both modes are useful.
- The terminal work (`std::term`) should share what it can with the graphical UI.

Section 1 states what is already decided. Section 2 compares retained and immediate mode. Section 3 surveys prior art. Section 4 reports what Cove does today, from five probes. Section 5 proposes the layers, section 6 goes through the design questions, and sections 7 and 8 list the language and std work. Sections 9 to 11 give the cost, what the design cannot do, and the questions for the user.

The probes ran in the session's scratchpad (`/tmp/claude-1000/s/717985827823/scratchpad/probes/`), which a reboot clears; their code and output are quoted here. They ran on `build/release/cove`, built on 2026-12-18 at 07:20, after the last change under `src/`.

## Summary

- **The split works.** `std` holds pure computation over plain data:
    - text segmentation;
    - input event types;
    - layout;
    - per-widget state;
    - a list of draw commands;
    - the terminal backend, since `std::term` needs only POSIX.

    `ext::sdl` holds the window, the GPU, fonts and platform services. The rule that ROADMAP.md actually applies is "no large third-party platform library in `std`", not "nothing platform-specific in `std`".
- **Immediate mode first, with an immediate API over a cache.** The program rebuilds the UI each frame from its own data. The library keeps a table of per-widget state keyed by a hash, which it prunes when a frame does not touch an entry. That is Ryan Fleury's design (section 3.4), the one Dear ImGui hides, and it needs no closures, trait objects or ownership rules.
- **Redraw only what changes.** The library waits for input instead of spinning. Each frame it builds the description, then compares each panel's draw commands with the last frame's and redraws only the panels that differ, into cached textures. Clay documents the same comparison for retained renderers (section 3.3).
- **Cove can write this today.** A 155-line probe, a core with keys, cached state, a one-frame-delayed hit test, a draw list, `defer`-scoped rows and named options, compiled and ran unchanged in its design (section 4.1). No language feature blocks the library.
- **Four findings from the probes:**
    - Clay's `CLAY(...) { … }` macro cannot be used from Cove. A binding would call Clay's open and close functions with `defer` (section 4.3).
    - SDL3 works headless, but every name warns "not visible". The umbrella-header rule ROADMAP.md decided on 2026-11-21 is not implemented yet (section 4.4).
    - A default argument cannot carry the call site, and a call-site key would break in loops anyway (section 4.2).
    - A generic body cannot write a constant of `T`, so a layout generic over cells and pixels cannot halve a size. One float unit, which the terminal rounds, is simpler (section 4.5).
- **Shared with the terminal:** the event types, text segmentation and width, the layout, widget state and behavior, and the draw list, which a terminal renderer draws as cells. Clay ships a terminal renderer beside its graphical ones.
- **Language work, none blocking:**
    - the umbrella-header visibility rule (a compiler fix, already decided);
    - `fn R(P)` for the backend hooks (chosen on 2026-11-28, not planned);
    - checked tagged unions for events (new, optional).
- **std work, in order:**
    1. Grapheme, word and line segmentation (UAX #29 and #14) in `std::text`, with `std::text::width`.
    2. The event types.
    3. The UI core: keys, state cache, layout and draw list.
    4. A terminal renderer over `std::term`.
    5. `ext::sdl` with an SDL3 renderer and SDL3_ttf for text.

    Bidirectional text and accessibility (AccessKit) come later.
- **What it cannot give:** native widgets. A hybrid gives a native window, menus, dialogs, tray and clipboard, with Cove drawing the window's content (section 10).

## 1. What is already decided

- **Large platform libraries live in `ext::`** (ROADMAP.md, Tier 5, decided 2026-11-21): SDL3 and its satellites, GPU APIs, stb, physics. ROADMAP.md's "Other potential libraries" lists Dear ImGui for developer tools, and Clay or Nuklear for player-facing UI, as `ext::` candidates. None is planned.
- **Terminal interfaces are built in Cove** (ROADMAP.md, Terminal interfaces, added 2026-11-25). `std::posix::termios`, `std::text::width` and `std::term` are planned as `std` modules; `std::term` has a `Screen` of cells that it compares with the last frame before writing. Widgets on top of it are "probably outside std". None of these modules exists yet.
- **Cove has no closures and no trait objects.** `.agents/ssot/std-cli.md` records "no callbacks, since Cove has no closures". Spec 9 leaves `dyn` traits and default method bodies open, and the rationale calls dynamic dispatch a non-goal for v0.
- **Function pointer syntax `fn R(P)`** was chosen on 2026-11-28 ([function-pointer-syntax.md](function-pointer-syntax.md)) and is not planned yet. C's declarators work today.
- **std has no globals and takes an allocator.** `std::term`'s entry in ROADMAP.md asks for "an allocator for the cell buffers, no globals"; the UI core follows the same rule.
- **The user's own toolkit, typescript-ui, is retained mode.** It is a Swing and ExtJS-style toolkit with layout managers (`Border`, `Grid`, `Split`), listeners and a `Model`/`Store`/`Binding` data layer. So retained mode is the model the user knows best, and the reason to start with immediate mode is fit with Cove, not familiarity.

## 2. Retained and immediate mode

In retained mode, the program creates widget objects, and the toolkit keeps them and redraws them when they change. In immediate mode, the program calls a function per widget every frame, `if (ui.button("Save")) save();`, and the library keeps only what must survive between frames. The terms describe the API, not the rendering: Dear ImGui's wiki notes that "immediate-mode" was borrowed from old graphics APIs and misleads readers into thinking an IMGUI must redraw everything.

| Concern | Retained | Immediate |
| --- | --- | --- |
| Program data and UI state | Widgets hold copies that must be kept in sync | Each frame reads the program's data, so there is nothing to sync |
| Conditional and dynamic UI | Creating, hiding and destroying children by hand; listeners have lifetimes | An `if` or a loop |
| Callbacks | Everywhere | Rarely: the call returns what happened |
| CPU when idle | Near zero | Near zero if the loop waits for input; animations keep it running |
| CPU when everything changes | Diffing and invalidation cost | Cheap |
| Layout | Multi-pass over a lasting tree | Needs the whole frame's tree first, then input uses last frame's rectangles |
| Animation | Objects persist, so properties tween | Needs per-key state, which the cache gives |
| Accessibility | A lasting tree maps onto platform APIs | A tree built per frame and diffed, as egui does |
| Visual designers | Possible | Code only |
| Language needs | Function pointers with contexts, hand-written function tables or `dyn`, ownership of the tree | A hash map, an arena, function pointers for backend hooks |

**Games and tools.** Their loop redraws every frame anyway, so immediate mode's cost does not show, and its freedom from syncing with game state matters most. Dear ImGui dominates developer tools. Player-facing game UI often uses retained middleware, because artists author it and it needs transitions; Clay and Nuklear aim at that space with immediate APIs.

**Desktop applications.** Idle power, accessibility, IME and platform text editing matter, which favors retained toolkits. Immediate mode still suits tool-like applications whose views change constantly, such as profilers and debuggers.

**The middle that new toolkits choose.** React, Flutter, SwiftUI and Compose put an immediate-style API on a retained implementation that diffs a description against a kept tree. That needs closures, a garbage collector or reference counting, and a runtime, which conflicts with Cove lowering to plain C. Fleury's design (section 3.4) reaches much of the same benefit without them: an immediate API whose state lives in a cache keyed by hash.

## 3. Prior art

### 3.1 Dear ImGui

The standard immediate-mode toolkit, in C++, with a generated C API (Dear Bindings, `dcimgui.h`). Its pitch is to "minimize state synchronization" and "minimize state storage on user side". It keys widgets by hashing their label with an ID stack, `"OK##2"` adding hidden text to the hash. It hides its persistent state (scroll, open flags, text buffers), clips long lists with `ImGuiListClipper`, and emits draw lists of vertices, indices and clip rectangles. It has no built-in accessibility.

What it shows for Cove: `ext::imgui` remains the cheapest way to get developer tools, as ROADMAP.md already lists. A Cove library should not copy its hidden global context, which std's no-globals rule forbids.

### 3.2 microui

About 1100 lines of ANSI C by rxi. It works in a fixed memory region, has windows, panels, buttons, sliders, a textbox and wrapped text, and emits a command list of `CLIP`, `RECT`, `TEXT` and `ICON`. The backend supplies `text_width` and `text_height` as function pointers. IDs come from `mu_get_id` hashing data with an ID stack.

What it shows: the smallest complete design. Its command list is the shape a terminal renderer can draw.

### 3.3 Clay

Clay ("C Layout", by Nic Barker) is a single 4.8k-line C header with no dependencies, zlib-licensed. It is a layout engine with a flexbox-like model (grow, fit, fixed and percent sizing, padding, gaps, alignment, text wrapping, scroll containers, floating elements), not a widget toolkit. It allocates from one static arena, about 3.5 MB for 8192 elements. It does not measure text: the program supplies `Clay_SetMeasureTextFunction`. It returns a sorted array of render commands: rectangle, border, text, image, scissor start and end, overlay color, and custom.

Two points matter for Cove:

- **Renderers.** Its `renderers/` directory holds GLES3, SDL2, SDL3, cairo, playdate, raylib, sokol, termbox2, **terminal**, web and win32_gdi. One layout serves graphics and terminals.
- **Retained rendering.** Its README says a render command carries the element's ID and is "small enough … that you can simply compare the memory of two render commands with matching IDs to determine if the element is 'dirty'". This is the per-panel redraw the user proposed.

Its `CLAY(id, { config }) { children }` syntax is a macro that expands to a `for` statement header; section 4.3 shows Cove cannot take it. Interaction is `Clay_Hovered()` during declaration, or `Clay_OnHover(fn, user_data)`, a function pointer with a context.

### 3.4 Ryan Fleury's UI series and the RAD Debugger

Fleury's series (Digital Grove, parts 2 and 3 read for this report) describes the design behind the RAD Debugger's UI:

- **An immediate API over a cache.** Each `UI_Widget` sits in a hash table by key with a `last_frame_touched_index`. At the end of every frame, a widget whose index is below the current frame's is "pruned". In his words, "Despite the fact that these `UI_Widget`s are being cached as if it is a 'retained-mode' data structure, the API remains immediate-mode."
- **Keys by hashing the label**, with ImGui's rules: text after `##` is hashed but not shown, and after `###` only the rest is hashed. Seeds come from the parent. He rejects keys from `__FILE__` and `__LINE__` alone, since `for (…) UI_Button("I am a button!");` gives every iteration the same call site.
- **Autolayout after the build.** Semantic sizes are `Pixels`, `TextContent`, `PercentOfParent` and `ChildrenSum`. Per axis, the passes compute standalone sizes, then upward-dependent sizes (pre-order), then downward-dependent sizes (post-order), then solve violations, then positions. He accepts "a single frame of delay for the rectangles that we use for consumption of events, while preserving no-frame-delay for the final rendering".
- **"The widget is a lie."** One box type with feature flags (`Clickable`, `ViewScroll`, `DrawText`, `DrawBorder`, `DrawBackground`, `Clip`, animation flags), so N code paths cover 2^N combinations, and widgets are functions that build boxes.

What it shows: everything Cove needs for the core is a hash map, an arena and flags, all of which std has. Section 4.1's probe follows this design.

### 3.5 egui and AccessKit

egui (Rust) is immediate mode and repaints only on input or requested animation in its default integration. It exposes its widget tree through AccessKit, which "provides a cross-platform, cross-language abstraction over accessibility APIs". egui builds the AccessKit tree only once the integration enables it, so the cost is negligible for programs that do not. AccessKit has a C API, `accesskit-c`, generated with cbindgen, covering its core types and platform adapters: UI Automation on Windows, AT-SPI over D-Bus on Unix, and macOS.

What it shows: accessibility is possible for an immediate-mode library if widgets have stable keys, a role and a label. A Cove core should keep those from the start, so that an `ext::accesskit` can be added later.

### 3.6 Terminal toolkits

- **ratatui** (Rust) is immediate-mode rendering into a cell buffer that it diffs against the last frame, as `std::term`'s `Screen` will.
- **Textual** (Python) runs one widget model in the terminal and in a browser.
- **Turbo Vision** (Borland) was a full retained toolkit in text mode.

What they show: the widget layer does not care whether it draws cells or pixels. The terminal differs in input (no key release events, fewer modifier combinations), in units (integer cells) and in output (escape sequences).

### 3.7 Native toolkits

wxWidgets, SWT and libui-ng wrap each platform's own widgets: Win32, Cocoa and GTK. libui-ng is small, C and callback-based with a `void *` context. Native wrappers give real native look, accessibility and IME at once, but they do their own layout and need retained mode and callbacks. Linux has no single native toolkit.

## 4. Cove today: probes

### 4.1 An immediate-mode core in plain Cove

The probe `im/ui.cove`, 155 lines, builds:

- a `Ui` with a `Map<uint64_t, WidgetState>` of cached state;
- a seed stack for keys, using `std::hash`'s `Str::hash(seed)` and `int::hash(seed)`;
- a draw list in a `Builder<Command>` on a frame arena;
- an `Event` tagged union;
- a `Measure` hook of a function pointer and a context.

`button` hit-tests the pointer against the rectangle cached last frame, keeps a hover value for animation, and records a rectangle and a text command. `end_frame` prunes entries the frame did not touch. The frame loop:

```cove
for (int f = 0; f < 3; f++) {
    char *mark = frame.mark();
    ui.begin_frame(&frame, (float<2>){ 10, 5 }, f == 1);
    {
        ui.begin_row();
        defer ui.end_row();
        if (ui.button("Save", .width = 80)) {
            io::printf("Save pressed on frame %d\n", f);
            show_extra = false;
        }
        for (int i = 0; i < 3 && show_extra; i++) {
            ui.push_id(i);
            defer ui.pop_id();
            (void)ui.button("Item");
        }
    }
    ui.end_frame();
    frame.reset(mark);
}
```

```console
frame 1: 8 commands, 4 states after pruning 0
Save pressed on frame 1
frame 2: 2 commands, 1 states after pruning 3
frame 3: 2 commands, 1 states after pruning 0
```

The press on frame 1 lands on the rectangle laid out on frame 0. Once `Save` hides the items, their three entries are pruned. What helped and what got in the way:

- **Helped:** `defer` pairs `begin_row` with `end_row` and `push_id` with `pop_id` in each loop iteration. Named arguments give widget options (`.width = 80`). `float<2>` and `float<4>` hold points, rectangles and colors. `Map::insert` returns a zeroed value for a new key, which is exactly a fresh widget's state. The frame arena's `mark` and `reset` free a frame's commands at once.
- **Friction, all small:**
    - A widget whose result the caller may ignore warns under must-use (spec 6.1). Widget functions should be `[[discardable]]`, as `Map::remove` is.
    - An element of a destructuring declaration takes no attribute, so an unused `bool found` needs `(void)found;`.
    - `while (auto e = it.next())` is not accepted; C does not accept it either, and a `for` loop works.
    - `Builder<Command>::start(frame)` and `Map<uint64_t, WidgetState>::make()` spell their type arguments, which the unimplemented plan `plans/type-argument-inference.md` would shorten.
    - The `Event` union is not checked: reading `e.key` when `kind` is `EVENT_POINTER` compiles.

### 4.2 Call-site keys

```cove
int site(int line = __LINE__) {
    return line;
}
```

```console
line.cove:3:21: error: the default of 'line' is no constant whose value Cove knows: a default is a literal, a string literal without macro names, 'nullptr', or an integer constant expression Cove evaluates (spec 7.13, 7.15)
```

A default is a constant of the declaration (`.agents/ssot/default-arguments.md`, decision 1), so it cannot carry the caller's location. A feature for that, like C++'s `std::source_location::current()` or Zig's `@src()`, would still need a loop index or a parent seed, as section 3.4 explains. Label hashing with `push_id` covers both cases today.

### 4.3 Clay's scope macro

Running the downloaded `clay.h` was not allowed in this session, so a header written for the probe reproduced the shape of Clay's macro: a `for` header that opens an element, runs the block once, and closes it.

```c
#define SCOPE(id, ...) \
    for (SCOPE_LATCH = (open_element(id, __VA_ARGS__), 0); SCOPE_LATCH < 1; SCOPE_LATCH = 1, close_element())
```

```console
scope.cove:4:20: error: expected an expression, found '{'
scope.cove:4:61: error: expected ';' after expression, found '{'
```

The first error is a bare brace list as an argument, which Clay passes. With compound literals, the second remains: Cove reads a macro call as a type, a statement or an expression (spec 2.4), and a `for` header waiting for its body is none of these. A Cove binding of Clay would call `Clay__OpenElementWithId`, `Clay__ConfigureOpenElement` and `Clay__CloseElement` directly, which are internal by their double underscore. A Cove UI needs no such macro, since `ui.open(…); defer ui.close();` gives the same scope.

### 4.4 SDL3 events, headless

The probe imports `SDL3/SDL.h` with `pkg "sdl3"` (SDL 3.4.18 under `/usr/local`), creates a window under `SDL_VIDEODRIVER=dummy`, starts text input, pushes a key event and reads it back through the `SDL_Event` union.

```console
window made, driver dummy
text input: 1
key 97 mod 64
```

It works, but every SDL name warns:

```console
events.cove:5:10: warning: 'SDL_Init' is not visible here: 'SDL_init.h' declares it, which 'SDL3/SDL.h' includes but does not make visible (spec 2.4)
```

ROADMAP.md (Compiler work for the bindings, gap 1) decided on 2026-11-21 that the files in the directory of an imported header with a directory in its path, such as `SDL3/`, count as private files. Spec 2.4's rule lists only `bits` directories, names starting with `_`, and a header's own name, so the decision is not implemented. It is a prerequisite for `ext::sdl`.

SDL 3.4's headers also provide the services a hybrid needs: `SDL_ShowOpenFileDialog`, `SDL_CreateTray`, `SDL_SetClipboardText`, `SDL_SetTextInputArea` with `SDL_EVENT_TEXT_EDITING` for IME, `SDL_GetSystemTheme`, `SDL_GetWindowDisplayScale`, `SDL_CreatePopupWindow`, `SDL_ShowMessageBox`, `SDL_EVENT_DROP_FILE` and `SDL_WaitEventTimeout`. SDL3_ttf 3.2.2 is installed, with its text engine (`SDL_textengine.h`).

### 4.5 A layout generic over its unit

A `Span<T: ops::Add + ops::Sub + ops::Ord>` and a `stack<T>` function laid out children in `int` cells and `float` pixels from one body:

```console
cells 0+10  pixels 0.0+80.5
cells 11+20  pixels 84.5+120.0
cells 32+18  pixels 208.5+91.5
```

But a zero of `T` had to be written `end - end`, and `(T)0` is refused:

```console
unit.cove:17:42: error: a cast is not available for type parameter 'T'; a generic body can only copy, assign, take the address of and take the size of a 'T', and use what its bounds add (spec 8.4)
```

Centering divides by two, and a percentage multiplies by a fraction; neither can be written in a generic body, and a bound's static functions, which could supply `two()`, cannot be called yet (spec 8.7). A single `float` unit avoids all of it.

## 5. The proposed layers

Module names are suggestions.

```text
 program code: if (ui.button("Save")) …
        │
 std::ui            keys, state cache, widgets as boxes with flags, layout, draw list, focus, text editing
        │ uses
 std::ui::event     plain event types: pointer, key, text, IME composition, scroll, resize, paste
 std::text          utf8 (exists), width (planned), segment: graphemes, words, lines (new), bidi (later)
 std::mem, std::map, std::hash, std::time     (exist)
        │ draw list and events cross here
 ┌──────┴───────────────────────────────┐
 std::term + a cell renderer             ext::sdl + ext::sdl::ttf
 (escape sequences, Screen diff)         (window, SDL_Renderer or SDL_gpu, SDL3_ttf text,
                                          dialogs, tray, clipboard, IME, cached panel textures)
                                         ext::accesskit (later)
```

**The frame loop**, the same for every backend:

1. Wait for an event, a timer or a requested animation frame (`SDL_WaitEventTimeout`, or `term.read_event(timeout_ms)`).
2. Translate backend events into `std::ui::event` values.
3. Build: the program's UI code runs, hit-testing against the last frame's rectangles and updating cached state.
4. Lay out the frame's boxes.
5. Emit the draw list, with each panel's commands contiguous and tagged with its key.
6. Render: the terminal renderer draws into `std::term`'s `Screen`, which diffs and flushes. The SDL renderer hashes each panel's commands, redraws only the panels whose hash changed into their textures, and composites.
7. Prune the cache.

**What the terminal shares:**

| Part | Shared | Notes |
| --- | --- | --- |
| Event types | Yes | The terminal never sends key release; widgets must not need it |
| Graphemes, words, lines | Yes | Cursor movement, deletion, double-click, wrapping |
| Display width | Yes | The terminal's text measure; the graphical backend measures with SDL3_ttf |
| Layout | Yes | In `float`; the cell renderer rounds to cells |
| Widget state and behavior | Yes | Focus, text-field buffer with cursor, selection and undo, list scrolling, key bindings |
| Draw list | Mostly | Rectangles become cells or box-drawing characters; rounded corners and images degrade |
| Theme | Partly | Colors carry over (24-bit, or nearest of 256); sizes and fonts do not |
| Frame diff, termios, escape sequences | No | Terminal only |

## 6. Design questions

### 6.1 Keys

Hash the label with the parent's seed, and offer `push_id(int)`, `push_id(Str)` and `push_id(const void *)` for loops and data-driven lists, as Dear ImGui, microui and Fleury do. Keep `##` and `###`, which users of those libraries already know. Recommended: label hashing with `std::hash`, and no language feature for call sites (section 4.2).

### 6.2 Units

One `float` unit for layout and drawing, in logical pixels scaled by the display scale; the cell renderer treats one cell as one unit and rounds. Clay's terminal renderer works this way. A generic layout (section 4.5) and fixed-point units (FreeType's 26.6) were considered and not recommended: the first cannot write constants, and the second buys determinism that UI layout does not need.

### 6.3 Layout

A Clay-like flex model, computed after the build in Fleury's passes: sizes per axis (fixed, fit to content, grow, percent of parent), padding, gap, alignment, wrapping text, scroll containers and floating elements for popups and tooltips. Input uses last frame's rectangles; rendering uses this frame's. Clay shows that the model fits in a few thousand lines with microsecond layout times.

### 6.4 Widgets

One box type with feature flags (section 3.4), and widget functions that build boxes: `button` is a box with `CLICKABLE | DRAW_BACKGROUND | DRAW_TEXT | FOCUSABLE`. This gives the terminal and graphical renderers one thing to draw, and gives accessibility one place for role and label. Widget functions return what happened (`bool` pressed, a changed value) and are `[[discardable]]`.

### 6.5 Text

- **Segmentation in Cove, with generated tables.** Graphemes and words follow UAX #29, line breaks UAX #14. Principle 2 of ROADMAP.md favors building: the tables are generated, as `std::text::width`'s are planned to be, and nothing in them is dangerous. libgrapheme (C99, Unicode 15.0) shows the size and API shape: `grapheme_next_character_break_utf8` and its word, sentence and line siblings.
- **Shaping and rasterizing bound in `ext::`.** SDL3_ttf has FreeType and HarfBuzz and a text engine for SDL's renderer and GPU API. kb_text_shape, a single C header that segments and shapes, is an alternative that HarfBuzz itself can call.
- **Bidirectional text (UAX #9) later**, built or bound (FriBidi 1.0.13 is installed here). Without it, right-to-left scripts display wrongly, which section 10 lists.
- **Text editing** (cursor, selection, undo, IME composition) lives in `std::ui`, shared by both renderers.

### 6.6 Redrawing

- **Wait, do not spin.** The loop sleeps until an event, a timer or an animation asks for a frame (`ui.request_frame()`), as egui does.
- **Per-panel caching.** A panel is a box flagged as a layer. The SDL renderer hashes its commands with `rapidhash` and keeps its texture while the hash holds. GPU memory is the cost: a full-screen layer at 3840×2160 takes about 33 MB at 4 bytes per pixel. Scrolling regions and display-scale changes invalidate their layers.
- **The terminal needs no layers.** `std::term`'s `Screen` already compares cells with the last frame.

On a GPU, a few thousand quads from a glyph atlas cost little each frame, so layers pay most in software rendering, on battery and for heavy vector content. They can come after the first renderer without changing the API.

### 6.7 Callbacks

The program's own code needs none. The backend hooks do: text measuring, custom drawing, SDL's main callbacks and AccessKit's action handler. Each is a function pointer with a `void *` context, which works today in C's declarator syntax and which `fn R(P)` would make readable: `fn float(void *, Str) width;`.

### 6.8 Memory

A `Ui` value owns its state map and its allocator, with no globals. Each frame's boxes and commands come from a frame arena, reset at the end of the frame. Persistent state lives in the map, pruned by frame index. Strings that must survive a frame, such as a text field's contents, belong to the program, which passes a `String *`.

### 6.9 Accessibility

Each box carries its key, a role and a label from the start, at the cost of a few bytes per box. An `ext::accesskit` binding of `accesskit-c` can then build a tree update per frame, only while a screen reader is connected, as egui does. Without it, the toolkit is unusable for screen-reader users, which matters more for desktop applications than for games.

### 6.10 A retained layer later

A retained toolkit, closer to typescript-ui, can sit on the same base. Its widgets would be objects that call the immediate core each frame from their own state; layout, text, events and rendering stay shared. Its needs, function pointers with contexts for listeners and hand-written function tables for widget kinds, exist today. `dyn` and default method bodies (spec 9) would make it shorter, not possible.

## 7. Language work

None of this blocks the library; listed by value to it.

1. **The umbrella-header visibility rule** (ROADMAP.md gap 1, decided 2026-11-21, not implemented). Without it, every SDL, Vulkan or GL name warns in a module of the source root (section 4.4). It is a compiler change to `is_private` in `src/sema/c_headers.cpp`, needed for `ext::sdl` before any UI.
2. **`fn R(P)`**, for the backend hooks of section 6.7 and for `ext::sdl`'s callbacks. A plan from [function-pointer-syntax.md](function-pointer-syntax.md) sections 5 and 6.
3. **Checked tagged unions.** Events are a sum type; today they are a C union and an enum that nothing checks (section 4.1). A checked form would also serve `std::json`'s tree and the compiler port. It is a language design of its own and needs its own report.
4. **Smaller items:**
    - an attribute on a destructuring element (`[[maybe_unused]] bool found`);
    - type-argument inference (`plans/type-argument-inference.md`), which shortens `Builder<Command>::start(frame)`;
    - `#embed` in a `.cove` file for fonts and icons. Today a companion C file can `#embed` them, since clang 20 supports the directive.

Not recommended: a call-site location as a default (section 4.2), constants of `T` in generic bodies for the layout's sake (section 4.5, avoided by one unit), and `dyn` before a retained layer is planned.

## 8. std work and order

| Module | Contents | Status |
| --- | --- | --- |
| `std::text::width` | East Asian Width and zero-width tables | Planned (ROADMAP.md, Terminal interfaces) |
| `std::text::segment` | Grapheme, word and line breaks (UAX #29, #14), generated tables | New |
| `std::posix::termios`, `std::term` | Raw mode, events, `Screen` | Planned |
| `std::ui::event` | Event types shared by every backend | New |
| `std::ui` | Keys, state cache, boxes with flags, layout, draw list, focus, text editing, widgets | New |
| A cell renderer | Draws `std::ui`'s draw list into a `std::term` `Screen` | New; in `std::ui` or beside `std::term` |
| `ext::sdl`, `ext::sdl::ttf` | Facade over SDL3 and SDL3_ttf, the draw-list renderer, panel layers, platform services | Planned (Tier 5) |
| `std::text::bidi` | UAX #9 | Later; build or bind FriBidi |
| `ext::accesskit` | AccessKit's C API | Later |
| `std::thread` | Background work and waking the UI loop | Planned (Tier 2) |

Recommended order:

1. Segmentation and width, needed by `std::term` anyway.
2. `std::term`.
3. The event types and `std::ui`'s core with the cell renderer. A terminal UI is the first user, testable in CI without a GPU.
4. The visibility rule and `ext::sdl` with its renderer, tested under SDL's dummy driver.
5. Panel layers, bidi and AccessKit as needs arise.

## 9. Cost

These are estimates from prior art, not measurements:

- **`std::ui`'s core** compares with microui (about 1100 lines of C, fixed layout) and Clay (4.8k lines, layout only). A core with Clay's layout model, Fleury's cache and microui's widget set is likely 3000 to 5000 lines of Cove, tests aside.
- **Segmentation**: a table generator in `tools/` and the break rules, likely 1000 to 1500 lines plus the generated tables.
- **The cell renderer**: a few hundred lines over `std::term`.
- **`ext::sdl`'s renderer and text**: SDL3_ttf does the font work; the renderer is likely under 1000 lines.
- **Compiler**: the visibility rule is a small change to one function. `fn R(P)` has its own estimate in its report.
- **Documents**, per CLAUDE.md: a `docs/std/` page per new top-level module, `nav` entries, the API reference, and the rationale's standard-library section.

## 10. What it cannot do

- **Native look.** The library draws its own widgets. A hybrid gets native windows, menus, file dialogs, message boxes, tray icons, clipboard and drag-and-drop from SDL3, but buttons and text fields look like the theme, not like the platform. Real native widgets need a binding such as libui-ng, with retained mode and callbacks.
- **Right-to-left and complex scripts** before bidi and shaping are in: shaping comes with SDL3_ttf in the graphical backend, but a terminal relies on the terminal emulator.
- **Accessibility** before `ext::accesskit`.
- **Windows** while Cove and std are POSIX only (ROADMAP.md, Open questions).
- **Visual designers.** An immediate-mode UI is code.

## 11. Questions for the user

1. **Scope of the first slice.** A terminal UI first (segmentation, `std::term`, `std::ui`'s core, the cell renderer), or the graphical path first (`ext::sdl` and its renderer)? Recommended: terminal first. It needs `std::term`, which is planned anyway, and runs in CI without a GPU. A program then gets `if (ui.button("Save"))` in a terminal before a window.
2. **Where the widgets live.** `std::ui` in `std`, against ROADMAP.md's "probably outside std" for terminal widgets? Recommended: in `std`, since the core is pure computation shared by both backends.
3. **Units.** One `float` unit (recommended), or a layout generic over cells and pixels, which would need constants of `T` in generic bodies?
4. **Segmentation: build or bind?** Build in Cove with generated tables (recommended by ROADMAP.md's principle 2), or bind libgrapheme, which is not packaged here and lags at Unicode 15.0?
5. **Accessibility from the start.** Keep key, role and label on every box from the first version (recommended), so `ext::accesskit` is additive?
6. **Language items.** Plan the visibility rule and `fn R(P)` before `ext::sdl` (recommended), and open a separate report on checked tagged unions?
7. **Prior art as `ext::` bindings.** Keep `ext::imgui` for developer tools beside a Cove `std::ui` (recommended: both, as ROADMAP.md lists ImGui already), or drop it?

## Sources

- [Dear ImGui wiki, "About the IMGUI paradigm"](https://github.com/ocornut/imgui/wiki/About-the-IMGUI-paradigm).
- [Casey Muratori, "Immediate-Mode Graphical User Interfaces" (2005)](https://caseymuratori.com/blog_0001).
- [rxi, microui](https://github.com/rxi/microui), README and `src/microui.h`.
- [Nic Barker, Clay](https://github.com/nicbarker/clay), README (sections Element IDs, Transitions, Retained Mode Rendering, Clay_OnHover) and `clay.h`; its `renderers/` directory listing.
- Ryan Fleury, [UI, Part 2: Every Single Frame (IMGUI)](https://www.dgtlgrove.com/p/ui-part-2-build-it-every-frame-immediate) and [UI, Part 3: The Widget Building Language](https://www.dgtlgrove.com/p/ui-part-3-the-widget-building-language), Digital Grove.
- [egui accessibility notes](https://raw.githubusercontent.com/emilk/egui/main/docs/accessibility.md) and [egui PR 2294](https://github.com/emilk/egui/pull/2294) (lazy AccessKit).
- [AccessKit](https://github.com/AccessKit/accesskit) and [accesskit-c](https://github.com/AccessKit/accesskit-c).
- [libgrapheme](https://libs.suckless.org/libgrapheme/) and its [man page](https://libs.suckless.org/libgrapheme/man/libgrapheme.7/).
- [kb_text_shape](https://github.com/JimmyLefevre/kb), and HarfBuzz's [`hb-kbts.cc`](https://flutter.googlesource.com/third_party/harfbuzz/+/HEAD/src/hb-kbts.cc).
- Unicode Standard Annexes [#29 Text Segmentation](https://www.unicode.org/reports/tr29/), [#14 Line Breaking](https://www.unicode.org/reports/tr14/) and [#9 Bidirectional Algorithm](https://www.unicode.org/reports/tr9/).
- SDL 3.4 headers under `/usr/local/include/SDL3`, and SDL3_ttf 3.2.2.
- Cove: `ROADMAP.md` (Terminal interfaces, Tier 5, Other potential libraries, Compiler work for the bindings); `docs/spec/` 2.4, 6.1, 7.15, 8.4, 8.7, 9; `.agents/ssot/std-cli.md`, `.agents/ssot/default-arguments.md`; [function-pointer-syntax.md](function-pointer-syntax.md); `plans/type-argument-inference.md`.
