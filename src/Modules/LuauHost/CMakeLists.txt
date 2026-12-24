# LuauHost Module CMake Configuration
# The Luau binding of the script host (BECore/Scripting/IScriptHost.h), the only code that includes a header of the vendored Luau
# (src/Modules/Luau), and ScriptComponent. be_link_engine() links it WHOLE_ARCHIVE, so the component registers in every executable.

be_add_module(LuauHost LINK
    BECoreModule
    EventsModule
    Luau.VM
    Luau.Compiler
    Luau.Ast
)
