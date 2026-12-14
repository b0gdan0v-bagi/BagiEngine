# The Shaders panel

The editor's list of the shaders that did not build: `config/panels/ShadersPanel.xml` over `ShadersPanelModel`, `view.shaders`, closed at start. The problems are the `ShaderLibrary`'s, one row per error (`src/Modules/BECore/Renderer/Shader/CLAUDE.md`, "Reload"). The panel only reads them: it compiles nothing and clears nothing, so a row goes when its shader builds.

- **Nothing opens it by itself:** a failure is also a `LOG_ERROR`, which the Console shows.
- **`shaders.open`** runs `LaunchEditor` with the preference `externalEditor` (`Console/CLAUDE.md`, "Open at the line"). It opens only a row of the list, and only a `.slang`, `.slangh` or `.shader` file: the path comes from a tool's output, and with no template the system opener would run some other kinds of file.
- **Messages are broken into lines by the model,** because a table cell does not wrap.
