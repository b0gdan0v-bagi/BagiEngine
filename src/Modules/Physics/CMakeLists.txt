# Physics Module CMake Configuration
# The engine's side of Box2D (src/Modules/Physics/CLAUDE.md)
be_add_module(Physics LINK BECoreModule TaskSystemModule)

# PRIVATE: the public headers of the module include no box2d header
target_link_libraries(PhysicsModule PRIVATE box2d)
target_compile_options(PhysicsModule PRIVATE ${BE_DETERMINISTIC_FLOAT_OPTION})
