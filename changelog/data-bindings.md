# No logic in data: event to method bindings and state machines are written in C++ only (blueprints-lite)

- Version: 0.36.2
- Entry: data-bindings
- Date: 2026-12-04
- Bump: patch

## Added
- `BECore/Bindings/`: a `<Bindings>` document says "on this event, when this holds, call this method" in data, with arguments and conditions as compiled expressions, and state machines (states, transitions on events and conditions, enter and exit actions). `src/Modules/BECore/Bindings/CLAUDE.md` has the format; `docs/guide/input-actions.md` shows it.
- `BindingsComponent` runs a document in a scene. A document reaches the engine's `ui` object (`BindingUi`), the active game as `game`, and the objects a game registers with `GetBindingSources()`.
- `CheckBindingsFolder` links every bindings document of a folder, for a test over a game's `config/`; a load error names the file, the binding and the unknown event, method or path.
- The control method `bindings_state` and the inspector of `BindingsComponent` show the current states.
- Reflection: `invokeValues` of a method description calls a reflected method with values the caller already holds, without allocating. `Context::Set` takes a `TypedRef`.

## Changed
- `ActionEvent` is a reflected event: data and control clients can subscribe to it by name (a client cannot emit it).
