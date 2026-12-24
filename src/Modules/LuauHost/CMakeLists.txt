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

# LuauRandom.cpp alone reads the VM's own structures (no call of Luau gives the state of `math.random`). The definitions that shape them
# are those of Luau.VM, which linking it brings
target_include_directories(LuauHostModule PRIVATE ${BAGI_ENGINE_DIR}/src/Modules/Luau/VM/src)
