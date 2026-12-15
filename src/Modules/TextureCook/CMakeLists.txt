# TextureCook - cooks a picture into the KTX2 file that the texture loaders read (CLAUDE.md). A tool of the machine that makes the
# content: no game executable links it, so it is built only for what does
be_add_module(TextureCook LINK SDLModule basisu_encoder)
set_target_properties(TextureCookModule PROPERTIES EXCLUDE_FROM_ALL ON)

# Upstream asks that code which includes the headers of the encoder is built without strict aliasing
if(NOT MSVC)
    set_source_files_properties(src/TextureCook/TextureEncoder.cpp PROPERTIES COMPILE_OPTIONS -fno-strict-aliasing)
endif()
