# LuauHost Module CMake Configuration
# The Luau binding of the script host (BECore/Scripting/IScriptHost.h) and the only code that includes a header of the vendored Luau
# (src/Modules/Luau). Nothing of the engine links it yet: whoever runs scripts links it.

be_add_module(LuauHost LINK
    BECoreModule
    Luau.VM
    Luau.Compiler
)
