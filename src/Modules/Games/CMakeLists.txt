# Games Module CMake Configuration
# Infrastructure for self-contained apps (IApp, AppManager, registry). Concrete apps live outside the engine.

be_add_module(Games LINK
    BECoreModule
    EventsModule
)
