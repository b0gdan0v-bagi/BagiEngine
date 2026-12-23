# UI variables for scripts: a data-only app reads its text fields and keeps its toggles and sliders

- Version: 1.8.0
- Entry: ui-vars-data-apps
- Date: 2026-12-23
- Bump: minor

## Added
- `bagi.vars.get(name, default)` and `bagi.vars.set(name, value)`: a script reads and sets the UI variables, so it can read a text field and set what a toggle or a slider shows.
- The guide topic `scripts` has a recipe of a settings screen, with its screen and script files.
- Field help for every field of `UIToggleComponent`, `UISliderComponent` and `UITextFieldComponent`, which says who writes the variable of `bind`.

## Changed
- A new project declares `ui` in the context of its bindings. Adapt: in a project made earlier add `ui` to the context in `config/AppBindings.xml` by hand before its bindings use `ui.*`; scripts need nothing.
