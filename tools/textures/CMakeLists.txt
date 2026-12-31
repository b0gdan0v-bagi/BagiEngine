# BagiTextureCook: cooks the pictures of content roots into KTX2 files (src/Modules/TextureCook/CLAUDE.md, "The folder cook"). A game
# has the target too. Without the tests it is built only when asked for, so the Basis Universal encoder costs no default build; with them
# every build makes it, since ctest BagiTextureCookThirdPartyNotices reads the file written beside it and a skip there is red in alltests
be_add_headless_executable(BagiTextureCook
    SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/BagiTextureCook.cpp
    LINK TextureCookModule
)
if(NOT ENGINE_BUILD_TESTS)
    set_target_properties(BagiTextureCook PROPERTIES EXCLUDE_FROM_ALL ON)
endif()
