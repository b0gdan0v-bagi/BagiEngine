# CoreSDL Module CMake Configuration
# Этот модуль содержит весь код, связанный с SDL

# Получаем путь к корню проекта (на 2 уровня выше)
get_filename_component(PROJECT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}" DIRECTORY)
get_filename_component(PROJECT_ROOT "${PROJECT_ROOT}" DIRECTORY)

# Определяем путь к Boost заголовкам
set(BOOST_HEADERS_DIR "${PROJECT_ROOT}/src/Modules/BECore/Boost")

# Поиск исходных файлов модуля в директории src
file(GLOB_RECURSE SDL_MODULE_SOURCES 
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp" 
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cxx"
)

# Создаем статическую библиотеку SDL
add_library(SDLModule STATIC ${SDL_MODULE_SOURCES})

# Группировка файлов в IDE
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}/src" PREFIX "SDL" FILES ${SDL_MODULE_SOURCES})

# Устанавливаем свойства для группировки в IDE
set_target_properties(SDLModule PROPERTIES FOLDER "Modules")

# Настройка предкомпилированных заголовков для модуля
# REUSE_FROM позволяет переиспользовать PCH из BECoreModule без перекомпиляции
# Это критически ускоряет сборку, так как PCH компилируется только один раз
target_precompile_headers(SDLModule REUSE_FROM BECoreModule)

# The sources rely on the PCH of BECoreModule without including it
be_force_include_pch(SDLModule)

# Подключаем директории с заголовками
target_include_directories(SDLModule PUBLIC
    ${PROJECT_ROOT}/src
    ${PROJECT_ROOT}/src/Modules
    ${CMAKE_CURRENT_SOURCE_DIR}/src/CoreSDL
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${BOOST_HEADERS_DIR}
    ${CMAKE_BINARY_DIR}
)

# Подключаем зависимости модуля
target_link_libraries(SDLModule PUBLIC
    BECoreModule
    EventsModule
    SDL3-shared
    SDL3_image::SDL3_image
    pugixml
    Vulkan::Headers
)

# The transcoder of cooked textures: CoreSDL/CookedTexture.cpp alone includes it, and upstream asks that such a file is built without
# strict aliasing
target_link_libraries(SDLModule PRIVATE basisu_transcoder)
if(NOT MSVC)
    set_source_files_properties(src/CoreSDL/CookedTexture.cpp PROPERTIES COMPILE_OPTIONS -fno-strict-aliasing)
endif()

# Сохраняем имя таргета SDL3 для копирования DLL (если нужно)
set(CORESDL_SDL3_TARGET SDL3-shared PARENT_SCOPE)


