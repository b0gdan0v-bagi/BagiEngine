# =============================================================================
# Web (Emscripten) build: link options, content package, the executable as an HTML page
# =============================================================================
# Included by cmake/BagiEngine.cmake. The functions below do not depend on the rest of the engine setup (the cmake -P test
# tools/web/tests/check_bagi_web.cmake includes this file alone), so the pure ones can be checked on a desktop without an
# Emscripten SDK. Only be_web_configure_target() touches a target.
#
# The settings below were checked against settings.js of emsdk 4.0.23 and linked with it (the first game links, packages, the module
# instantiates under node, and the page ran in headless Chromium and Edge: tools/web/web_smoke.py, tools/web/CLAUDE.md).
#
#   be_web_preload_args(OUT <var> ENGINE_ROOT <dir> APP_ROOT <dir> WEB_ROOT <dir> [APP_WEB_ROOT <dir>] [COOKED_DIR <dir>] [SHADER_DIR <dir>] [MISSING <var>]
#       [EDITOR] [STREAMED <var>] [SPLIT_ARGS <var>] [SPLIT_INPUTS <var>])
#       The content as a preloaded package: one "--preload-file <dir>@<virtual dir>" entry per config/ and assets/ folder that exists,
#       in the order of the layers (engine, app, web, app web: lowest priority first, as AddContentRoot in src/main.cpp). The virtual
#       roots are BE_WEB_ENGINE_ROOT, BE_WEB_APP_ROOT, BE_WEB_WEB_ROOT and BE_WEB_APP_WEB_ROOT, the values of BAGI_ENGINE_ROOT /
#       BAGI_APP_ROOT / BAGI_WEB_ROOT / BAGI_APP_WEB_ROOT.
#       APP_WEB_ROOT (the game's web/ folder) gives its config/ only: the folder also holds what the page must not carry (app.json,
#       icons, node packages), as the phone overlay of a game takes mobile/config/ alone.
#       An "@" in a source path is written "@@", which is how emcc's file packager takes a literal "@" (the single "@" splits the
#       source from the virtual path).
#       COOKED_DIR (a folder a desktop cook wrote: `<Name>Cook`, src/Modules/BECore/Cook/CLAUDE.md) takes the config/ of the ENGINE and APP
#       layers from <dir>/layer<k>/config in place of <root>/config (k counts those of the two that have a config/ folder, lowest first:
#       the numbering of the cook). assets/ and the two web layers, whose config/ overlays stay XML and win, are as they are. A cooked
#       layer that is not there is no entry and goes to MISSING (a list of the paths), which be_web_configure_target turns into an error.
#       SHADER_DIR (a folder a desktop cook wrote, the same layout) adds, right after the config/ entry of each ENGINE and APP layer,
#       <dir>/layer<k>/config/shaders at <virtual root>/config/shaders: the .shaderbin files, which the page has no tool to make (the
#       XML config/ holds only the descriptors). The ENGINE layer's folder must be there (it always has shaders: a hole goes to MISSING),
#       the APP layer's is optional. A cooked config/ (COOKED_DIR) already holds them, so SHADER_DIR is for the XML one; both together
#       are harmless (the packager keeps one file per path), which is how the export names its staged XML copies as COOKED_DIR.
#       The streamed/ below a config/ or assets/ folder of the ENGINE and APP layers is not for the package (tools/web/CLAUDE.md,
#       "Streamed folders"): STREAMED gets those that are there, SPLIT_ARGS the folder arguments of tools/web/streamed_split.py and
#       SPLIT_INPUTS the folders that script reads. All three are empty with EDITOR, whose panels list and open any file.
#   be_web_exclude_args(OUT <var> [STREAMED <folder>...])
#       The "--exclude-file <pattern>" entries of the content package: the Slang sources (*.slang, *.slangh) of config/shaders, which a
#       page cannot compile and must not carry (the .shader descriptor stays, so the library names a shader it cannot make), and the
#       tools' records beside an asset (*.artgen.json, *.blendsource.json), which no app reads and a public page must not show. emcc
#       passes them to the file packager, which matches the full path with fnmatch, so one pattern covers every folder of the package.
#       Each folder of STREAMED adds the pattern of everything below it (that folder alone, not every folder of that name).
#   be_web_parse_preload_spec(SPEC <spec> FOLDER <var> VIRTUAL <var>)
#       The inverse of one entry of be_web_preload_args ("<source>@<virtual>", without "--preload-file "): the source folder as it is on
#       disk ("@@" back to "@") and the virtual path. The virtual paths are ours and have no "@", so the last "@" splits.
#   be_web_content_inputs(OUT <var> FOLDER <dir> STAMP <file>)
#       The link inputs that make the content package follow its folder: every file of <dir> plus <file>, a stamp that holds the sorted
#       list of those files. An edit relinks because a file is newer than the .data package; an added or a deleted file relinks because
#       the stamp is rewritten (only when the list changes) at the configure step that CONFIGURE_DEPENDS triggers.
#   be_web_generate_shell(OUTPUT <file> [SINGLE_THREAD])
#       Writes a copy of web/shell.html to <file> with the placeholder @BAGI_WEB_THREADS@ replaced by 1 (threaded) or 0 (SINGLE_THREAD).
#       The page that is not cross-origin isolated shows a message instead of starting only when the build is threaded, and the shell
#       cannot know that by itself. configure_file(), so the copy is rewritten only when its text changes and a change of web/shell.html
#       configures again.
#   be_web_link_options(OUT <var> [SINGLE_THREAD] [EDITOR] [WEBGPU] [SHELL_FILE <file>])
#       The Emscripten link options: the "-s..." settings, the HTML shell (web/shell.html, or SHELL_FILE: the copy of
#       be_web_generate_shell), the persistent save folder (web/kept_folder.js, then web/saves.js, as --pre-js, -lidbfs.js and FS
#       exported: web/CLAUDE.md; with EDITOR also web/edits_package.js, the writer of the edits package, and web/edits.js, the edit layer of an editor page, after them; with WEBGPU web/webgpu_device.js, which asks the browser for the WebGPU device before main()), and the assertions in Debug only (as a generator expression, so the list is the same for every
#       configuration). Without SINGLE_THREAD it also has -pthread and the Web Worker pool (BE_WEB_THREAD_POOL_SIZE); with
#       SINGLE_THREAD it has neither (no thread, no shared memory).
#   be_web_editor_marker_command(OUT <var> MARKER <file> EDITOR <bool>)
#       The command that makes the marker say what the page just linked is: it writes <file> for a build with the editor and removes a
#       stale one for a build without it. tools/web/package.py reads the marker.
#   be_web_configure_target(<target> APP_ROOT <dir>)
#       Makes the executable an HTML page with its content package and the virtual content roots as definitions, and after each link
#       writes or removes <target>.editor beside the page (BE_EDITOR_ENABLED). <APP_ROOT>/web/config, when it is there, is the top
#       layer; when it is not, it is watched all the same, so that its first file relinks. With the cache variable
#       ENGINE_WEB_COOKED_DIR (empty: the XML sources) the config/ folders are the cooked layers of that folder (be_web_preload_args); a
#       folder or layer that is not there stops the configure and names the target <target>Cook that writes it. The page has no shader
#       tool, so a configure needs ENGINE_WEB_COOKED_DIR or ENGINE_WEB_SHADER_DIR (the same folder of a desktop cook: the XML page takes
#       its .shaderbin files from it) and stops with the cook command when it has neither. When the streamed/ folders hold files,
#       the build publishes them in <target>.streamed/ beside the page and preloads its index at BE_WEB_STREAMED_INDEX; with none, a
#       <target>.streamed/ of an earlier link is removed.
#   be_web_preload_project(<target> <folder>)
#       Packs the project folder <folder> (tools/player/CLAUDE.md) into the page of <target> at BE_WEB_PROJECT_ROOT and relinks when
#       its files change, as the content roots do. One folder a page; call it after be_add_app_executable().
#   be_web_load_project_pack(<target>)
#       The page of <target> packs no project and loads the one beside it, project.json and project.data, into BE_WEB_PROJECT_ROOT
#       (web/project_pack.js, --pre-js; web/CLAUDE.md, "A packed project"). In place of be_web_preload_project, called likewise.
include_guard(GLOBAL)

# The page the link produces is <target>.html next to <target>.js, <target>.wasm and <target>.data
set(BE_WEB_OUTPUT_SUFFIX ".html")

# Where the content layers appear in the virtual file system of the page (the engine's config/ and assets/, the app's on top, then
# the engine's web overlay and the app's own over it)
set(BE_WEB_ENGINE_ROOT "/bagi/engine")
set(BE_WEB_APP_ROOT "/bagi/app")
set(BE_WEB_WEB_ROOT "/bagi/web")
set(BE_WEB_APP_WEB_ROOT "/bagi/app-web")
# A page has no command line to name a project folder, so src/main.cpp opens the one packed here, when there is one
set(BE_WEB_PROJECT_ROOT "/bagi/project")

# <target>.streamed/ beside the page holds the files the page does not preload, and the index of them, preloaded at this path
set(BE_WEB_STREAMED_SUFFIX ".streamed")
set(BE_WEB_STREAMED_INDEX "/bagi/streamed/index.xml")
set(BE_WEB_STREAMED_SPLIT "${CMAKE_CURRENT_LIST_DIR}/../tools/web/streamed_split.py")

# <target>.editor beside the page: the package of such a page says so, and it is served and deployed only behind access control
set(BE_WEB_EDITOR_MARKER_SUFFIX ".editor")

# The Web Workers created before main() in a threaded page (-sPTHREAD_POOL_SIZE). The engine blocks the main thread at start-up
# (ConfigManager::Initialize waits for the config loads on the TaskManager's workers), and a worker that only the main thread's event
# loop could create would never start: the pool has to be ready before main(). So it must hold every thread that starts then:
# kMaxWorkerThreads of the TaskSystem (src/Modules/TaskSystem/src/TaskSystem/TaskManager.h, 4: the ThreadPool of the TaskManager) plus
# one of headroom (SDL starts no thread at start-up as far as its source shows; a timer thread of SDL_AddTimer would be one). TaskManager.cpp has a static_assert on
# it (this value is passed there as the definition BE_WEB_THREAD_POOL_SIZE, cmake/BagiPlatformOptions.cmake). With
# -sPTHREAD_POOL_SIZE_STRICT=2 a thread over the pool is an error at once, not a deadlock of the main thread
set(BE_WEB_THREAD_POOL_SIZE 5)

# The most the page may grow its heap to. ALLOW_MEMORY_GROWTH with shared memory (threads) needs the maximum to be fixed when the
# memory is created: the browser reserves that much address space (not RAM). 2 GB is the default MAXIMUM_MEMORY of emsdk 4.0.23, named
# here so that the limit is written down (a game that needs more can raise it, up to 4 GB for a 32-bit wasm)
set(BE_WEB_MAXIMUM_MEMORY 2147483648)

# The folder of this engine checkout that holds the web files (web/config/, web/shell.html)
get_filename_component(BE_WEB_DIR "${CMAKE_CURRENT_LIST_DIR}/../web" ABSOLUTE)

# The page around the wasm: loading bar, WebGL test, error messages (web/shell.html)
set(BE_WEB_SHELL_FILE "${BE_WEB_DIR}/shell.html")

# The machinery that keeps a folder in the browser's IndexedDB (web/kept_folder.js, linked with --pre-js before the scripts that use
# it) and the script of the save folder (web/saves.js, linked with --pre-js)
set(BE_WEB_KEPT_FOLDER_JS "${BE_WEB_DIR}/kept_folder.js")
set(BE_WEB_SAVES_JS "${BE_WEB_DIR}/saves.js")
# The edit layer of an editor page (web/edits.js, --pre-js after the two above, only in a build with the editor) and the writer of
# its package (web/edits_package.js, --pre-js before edits.js, which reads the name it defines)
set(BE_WEB_EDITS_PACKAGE_JS "${BE_WEB_DIR}/edits_package.js")
set(BE_WEB_EDITS_JS "${BE_WEB_DIR}/edits.js")
# The script that asks the browser for the WebGPU device before main() (web/webgpu_device.js, --pre-js with ENGINE_WITH_WEBGPU)
set(BE_WEB_WEBGPU_DEVICE_JS "${BE_WEB_DIR}/webgpu_device.js")
# The script that brings the files of the streamed folders into the page (web/streamed.js, --pre-js in every page)
set(BE_WEB_STREAMED_JS "${BE_WEB_DIR}/streamed.js")
# The script that loads the project of a page that is built with none (web/project_pack.js, --pre-js: be_web_load_project_pack)
set(BE_WEB_PROJECT_PACK_JS "${BE_WEB_DIR}/project_pack.js")

function(be_web_preload_args)
    cmake_parse_arguments(ARG "EDITOR" "OUT;ENGINE_ROOT;APP_ROOT;WEB_ROOT;APP_WEB_ROOT;COOKED_DIR;SHADER_DIR;MISSING;STREAMED;SPLIT_ARGS;SPLIT_INPUTS" "" ${ARGN})
    if(NOT ARG_OUT)
        message(FATAL_ERROR "be_web_preload_args: OUT is required")
    endif()

    set(_args "")
    set(_missing "")
    set(_streamed "")
    set(_split_args "")
    set(_split_inputs "")
    # The number of the cook: the ENGINE and APP layers that have a config/ folder, lowest first
    set(_config_layer 0)
    # Lowest priority first, the order of AddContentRoot in src/main.cpp
    foreach(_layer ENGINE APP WEB APP_WEB)
        set(_root "${ARG_${_layer}_ROOT}")
        if(NOT _root)
            continue()
        endif()
        set(_folders config assets)
        if(_layer STREQUAL "APP_WEB")
            set(_folders config)
        endif()
        foreach(_folder IN LISTS _folders)
            if(NOT IS_DIRECTORY "${_root}/${_folder}")
                continue()
            endif()
            set(_folder_path "${_root}/${_folder}")
            set(_cooked_layer_dir "")
            if(_folder STREQUAL "config" AND _layer MATCHES "^(ENGINE|APP)$")
                set(_cooked_layer_dir "layer${_config_layer}")
                math(EXPR _config_layer "${_config_layer} + 1")
            endif()
            if(ARG_COOKED_DIR AND _cooked_layer_dir)
                set(_folder_path "${ARG_COOKED_DIR}/${_cooked_layer_dir}/config")
                if(NOT IS_DIRECTORY "${_folder_path}")
                    list(APPEND _missing "${_folder_path}")
                    continue()
                endif()
            endif()
            string(REPLACE "@" "@@" _source "${_folder_path}")
            list(APPEND _args "--preload-file ${_source}@${BE_WEB_${_layer}_ROOT}/${_folder}")
            if(NOT ARG_EDITOR)
                if(_layer MATCHES "^(ENGINE|APP)$")
                    # The XML of a cooked config/: a .bin names no other file, so the split reads the references there
                    set(_xml_path "${_root}/${_folder}")
                    list(APPEND _split_args --split "${BE_WEB_${_layer}_ROOT}" ${_folder} "${_folder_path}" "${_xml_path}")
                    if(IS_DIRECTORY "${_folder_path}/streamed")
                        list(APPEND _streamed "${_folder_path}/streamed")
                        list(APPEND _split_inputs "${_folder_path}/streamed")
                    endif()
                    if(_folder STREQUAL "config")
                        list(APPEND _split_inputs "${_folder_path}" "${_xml_path}")
                    endif()
                else()
                    list(APPEND _split_args --keep "${BE_WEB_${_layer}_ROOT}" ${_folder} "${_folder_path}")
                    if(_folder STREQUAL "config")
                        list(APPEND _split_inputs "${_folder_path}")
                    endif()
                endif()
            endif()
            if(ARG_SHADER_DIR AND _cooked_layer_dir)
                set(_shader_path "${ARG_SHADER_DIR}/${_cooked_layer_dir}/config/shaders")
                if(IS_DIRECTORY "${_shader_path}")
                    string(REPLACE "@" "@@" _source "${_shader_path}")
                    list(APPEND _args "--preload-file ${_source}@${BE_WEB_${_layer}_ROOT}/config/shaders")
                elseif(_layer STREQUAL "ENGINE")
                    list(APPEND _missing "${_shader_path}")
                endif()
            endif()
        endforeach()
    endforeach()
    set(${ARG_OUT} "${_args}" PARENT_SCOPE)
    if(ARG_MISSING)
        set(${ARG_MISSING} "${_missing}" PARENT_SCOPE)
    endif()
    if(ARG_STREAMED)
        set(${ARG_STREAMED} "${_streamed}" PARENT_SCOPE)
    endif()
    if(ARG_SPLIT_ARGS)
        set(${ARG_SPLIT_ARGS} "${_split_args}" PARENT_SCOPE)
    endif()
    if(ARG_SPLIT_INPUTS)
        list(REMOVE_DUPLICATES _split_inputs)
        set(${ARG_SPLIT_INPUTS} "${_split_inputs}" PARENT_SCOPE)
    endif()
endfunction()

function(be_web_exclude_args)
    cmake_parse_arguments(ARG "" "OUT" "STREAMED" ${ARGN})
    if(NOT ARG_OUT)
        message(FATAL_ERROR "be_web_exclude_args: OUT is required")
    endif()
    set(_args "")
    foreach(_pattern IN ITEMS "*.slang" "*.slangh" "*.artgen.json" "*.blendsource.json")
        list(APPEND _args "--exclude-file ${_pattern}")
    endforeach()
    foreach(_folder IN LISTS ARG_STREAMED)
        # What fnmatch reads as a wildcard becomes "?", any one character: its "[[]" would leave a "[" that joins the items of a CMake list
        string(REGEX REPLACE "[][*?]" "?" _pattern "${_folder}")
        list(APPEND _args "--exclude-file ${_pattern}/*")
    endforeach()
    set(${ARG_OUT} "${_args}" PARENT_SCOPE)
endfunction()

function(be_web_parse_preload_spec)
    cmake_parse_arguments(ARG "" "SPEC;FOLDER;VIRTUAL" "" ${ARGN})
    if(NOT ARG_SPEC OR NOT ARG_FOLDER OR NOT ARG_VIRTUAL)
        message(FATAL_ERROR "be_web_parse_preload_spec: SPEC, FOLDER and VIRTUAL are required")
    endif()
    string(REGEX REPLACE "@[^@]*$" "" _folder "${ARG_SPEC}")
    string(REPLACE "@@" "@" _folder "${_folder}")
    string(REGEX REPLACE "^.*@" "" _virtual "${ARG_SPEC}")
    set(${ARG_FOLDER} "${_folder}" PARENT_SCOPE)
    set(${ARG_VIRTUAL} "${_virtual}" PARENT_SCOPE)
endfunction()

function(be_web_content_inputs)
    cmake_parse_arguments(ARG "" "OUT;FOLDER;STAMP" "" ${ARGN})
    if(NOT ARG_OUT OR NOT ARG_FOLDER OR NOT ARG_STAMP)
        message(FATAL_ERROR "be_web_content_inputs: OUT, FOLDER and STAMP are required")
    endif()

    # CONFIGURE_DEPENDS is refused in script mode (cmake -P, the pure check of this function), where nothing is built anyway
    if(CMAKE_SCRIPT_MODE_FILE)
        file(GLOB_RECURSE _files "${ARG_FOLDER}/*")
    else()
        file(GLOB_RECURSE _files CONFIGURE_DEPENDS "${ARG_FOLDER}/*")
    endif()
    list(SORT _files)
    # Ninja reruns the link only when an input is newer than the output, so a deleted file leaves no trace in the inputs: the stamp
    # carries the list. file(CONFIGURE) leaves the file alone when its content is the same. "@" is written as "%40" because the
    # command substitutes @VAR@ in the text
    string(JOIN "\n" _list ${_files})
    string(REPLACE "@" "%40" _list "${_list}")
    file(CONFIGURE OUTPUT "${ARG_STAMP}" CONTENT "${_list}\n" @ONLY NEWLINE_STYLE UNIX)
    set(${ARG_OUT} ${_files} "${ARG_STAMP}" PARENT_SCOPE)
endfunction()

function(be_web_generate_shell)
    cmake_parse_arguments(ARG "SINGLE_THREAD" "OUTPUT" "" ${ARGN})
    if(NOT ARG_OUTPUT)
        message(FATAL_ERROR "be_web_generate_shell: OUTPUT is required")
    endif()

    # @ONLY: the file has CSS rules with "@supports", and no other @word@ pair than the placeholder (test_shell.py checks that)
    if(ARG_SINGLE_THREAD)
        set(BAGI_WEB_THREADS 0)
    else()
        set(BAGI_WEB_THREADS 1)
    endif()
    configure_file("${BE_WEB_SHELL_FILE}" "${ARG_OUTPUT}" @ONLY NEWLINE_STYLE UNIX)
endfunction()

function(be_web_link_options)
    cmake_parse_arguments(ARG "SINGLE_THREAD;EDITOR;WEBGPU" "OUT;SHELL_FILE" "" ${ARGN})
    if(NOT ARG_OUT)
        message(FATAL_ERROR "be_web_link_options: OUT is required")
    endif()
    if(NOT ARG_SHELL_FILE)
        set(ARG_SHELL_FILE "${BE_WEB_SHELL_FILE}")
    endif()

    # The names are those of settings.js of emsdk 4.0.23 (checked there: each exists, with its default in the comment). The defaults
    # that are right already (GL_ENABLE_GET_PROC_ADDRESS is on, so SDL's GLES2 renderer finds its functions; FILESYSTEM is on; at
    # -O1 and above ASSERTIONS is off) are not repeated.
    set(_options
        # The wasm heap grows on demand (textures and the scene do not fit a fixed size). The limit is the default MAXIMUM_MEMORY, 2 GB
        -sALLOW_MEMORY_GROWTH=1
        # The default stack (STACK_SIZE) is 64 KB, too small for the engine (deep calls, large locals): 5 MB
        -sSTACK_SIZE=5242880
        # WebGlRendererBackend takes a WebGL 2 context; SDL's GLES2 renderer, which a game's overlay may still name, asks for WebGL 1
        -sMIN_WEBGL_VERSION=1
        -sMAX_WEBGL_VERSION=2
        # main() never returns while the frame loop runs (src/main.cpp, emscripten_set_main_loop_arg with simulate_infinite_loop); when
        # the loop is cancelled the runtime exits and the static destructors run. Run in Chromium: the Quit button of the first game ends
        # the loop, Module.onExit is called (with no status in 4.0.23) and the page stays blank with no error
        -sEXIT_RUNTIME=1
        # The page around the wasm (web/shell.html); SHELL: keeps the flag and its value together, the quotes keep a path with a space in one piece
        "SHELL:--shell-file \"${ARG_SHELL_FILE}\""
        # The save folder that survives a reload (web/saves.js, on the machinery of web/kept_folder.js, which has to come first): it
        # mounts IDBFS, which is a library of its own (-lidbfs.js), and runs in the module before main() (--pre-js). FS is exported
        # because the script reads the global FS of the module, which is left out of the build unless it is listed (checked with emsdk
        # 4.0.23: without it neither FS nor IDBFS is in the output; with it IDBFS comes along), and the browser smoke reads and writes
        # a file through Module.FS
        -lidbfs.js
        "SHELL:--pre-js \"${BE_WEB_KEPT_FOLDER_JS}\""
        "SHELL:--pre-js \"${BE_WEB_SAVES_JS}\""
        # The downloads of a page with streamed folders (web/streamed.js), which write into FS; idle in a page without them
        "SHELL:--pre-js \"${BE_WEB_STREAMED_JS}\""
        -sEXPORTED_RUNTIME_METHODS=FS
        # Runtime checks of the glue code (memory growth, stack, wrong calls); they cost speed and size, so Debug only
        $<$<CONFIG:Debug>:-sASSERTIONS=1>
        # A Release .wasm carries no names (emcc strips the name section at the end of the link; Debug keeps it with -g). The map
        # <Game>.html.symbols (the output name plus .symbols, one index:name per line) lets tools/web/wasm_size read a size per
        # function. It sits beside the page and tools/web/package.py never ships it, so the download does not change.
        $<$<NOT:$<CONFIG:Debug>>:--emit-symbol-map>
    )
    if(ARG_EDITOR)
        # A release page must not fetch its manifest or open a second database: the edit layer is the editor's (web/CLAUDE.md, "edits.js")
        list(APPEND _options "SHELL:--pre-js \"${BE_WEB_EDITS_PACKAGE_JS}\"" "SHELL:--pre-js \"${BE_WEB_EDITS_JS}\"")
    endif()
    if(ARG_WEBGPU)
        list(APPEND _options "SHELL:--pre-js \"${BE_WEB_WEBGPU_DEVICE_JS}\"")
    endif()
    # The optimisation level is not set here: CMake passes CMAKE_CXX_FLAGS_<CONFIG> to the link line as well, and emcc needs the
    # same -O level at link time to run wasm-opt. The end of this file sets Release to -O2 on the web (smaller code than -O3 for
    # little speed) and Debug stays -O0 -g.
    if(NOT ARG_SINGLE_THREAD)
        list(APPEND _options
            # Threads are Web Workers sharing the wasm memory (SharedArrayBuffer: the page must be cross-origin isolated). Every object
            # of the link is compiled with -pthread too (cmake/BagiPlatformOptions.cmake)
            -pthread
            # The workers are created and loaded before main(): see BE_WEB_THREAD_POOL_SIZE. Not PTHREAD_POOL_DELAY_LOAD (the start-up
            # WaitAll would wait for workers that load after main() returns to the event loop, which never happens)
            -sPTHREAD_POOL_SIZE=${BE_WEB_THREAD_POOL_SIZE}
            # Creating a thread when the pool is empty is a hard error (EAGAIN) instead of a silent deadlock of a blocked main thread
            -sPTHREAD_POOL_SIZE_STRICT=2
            # Shared memory with growth needs a fixed maximum (BE_WEB_MAXIMUM_MEMORY)
            -sMAXIMUM_MEMORY=${BE_WEB_MAXIMUM_MEMORY}
            # emcc 4.0.23 warns "-pthread + ALLOW_MEMORY_GROWTH may run non-wasm code slowly" (-Wpthreads-mem-growth): it is about the JS glue
            # that views the heap (each growth replaces the views), not about the wasm code, and a game that needs a heap that grows needs both
            -Wno-pthreads-mem-growth
            # No -sPROXY_TO_PTHREAD: main() and the SDL frame loop stay on the main thread, which owns the canvas
        )
    endif()
    set(${ARG_OUT} "${_options}" PARENT_SCOPE)
endfunction()

function(be_web_editor_marker_command)
    cmake_parse_arguments(ARG "" "OUT;MARKER;EDITOR" "" ${ARGN})
    if(NOT ARG_OUT OR NOT ARG_MARKER)
        message(FATAL_ERROR "be_web_editor_marker_command: OUT and MARKER are required")
    endif()

    if(ARG_EDITOR)
        set(_command "${CMAKE_COMMAND}" -E touch "${ARG_MARKER}")
    else()
        set(_command "${CMAKE_COMMAND}" -E rm -f "${ARG_MARKER}")
    endif()
    set(${ARG_OUT} "${_command}" PARENT_SCOPE)
endfunction()

# The link of TARGET_NAME follows the content folder that appears at the virtual path VIRTUAL (be_web_content_inputs)
function(_be_web_follow_content TARGET_NAME FOLDER VIRTUAL)
    string(MAKE_C_IDENTIFIER "${VIRTUAL}" _id)
    be_web_content_inputs(OUT _content FOLDER "${FOLDER}" STAMP "${CMAKE_CURRENT_BINARY_DIR}/web-content/${TARGET_NAME}${_id}.txt")
    set_property(TARGET ${TARGET_NAME} APPEND PROPERTY LINK_DEPENDS ${_content})
endfunction()

# The custom command that writes <target>.streamed/ (tools/web/streamed_split.py) and the preload of its index, when a folder of
# STREAMED holds a file; else the removal of what an earlier link left beside the page
function(_be_web_publish_streamed TARGET_NAME)
    cmake_parse_arguments(ARG "" "" "STREAMED;SPLIT_ARGS;SPLIT_INPUTS" ${ARGN})

    set(_files "")
    foreach(_folder IN LISTS ARG_STREAMED)
        file(GLOB_RECURSE _found CONFIGURE_DEPENDS "${_folder}/*")
        list(APPEND _files ${_found})
    endforeach()
    if(NOT _files)
        add_custom_command(TARGET ${TARGET_NAME} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E rm -rf "$<TARGET_FILE_DIR:${TARGET_NAME}>/${TARGET_NAME}${BE_WEB_STREAMED_SUFFIX}" VERBATIM)
        return()
    endif()
    if(NOT Python3_EXECUTABLE)
        message(FATAL_ERROR "${TARGET_NAME}: publishing the files of streamed/ needs Python 3")
    endif()

    # A custom command cannot name its output after the target's folder, so the property is read here
    get_target_property(_folder ${TARGET_NAME} RUNTIME_OUTPUT_DIRECTORY)
    if(NOT _folder)
        set(_folder "${CMAKE_CURRENT_BINARY_DIR}")
    endif()
    set(_out "${_folder}/${TARGET_NAME}${BE_WEB_STREAMED_SUFFIX}")
    set(_index "${_out}/index.xml")

    set(_inputs "${BE_WEB_STREAMED_SPLIT}")
    foreach(_input IN LISTS ARG_SPLIT_INPUTS)
        string(MD5 _id "${_input}")
        be_web_content_inputs(OUT _content FOLDER "${_input}" STAMP "${CMAKE_CURRENT_BINARY_DIR}/web-content/${TARGET_NAME}-split-${_id}.txt")
        list(APPEND _inputs ${_content})
    endforeach()
    list(REMOVE_DUPLICATES _inputs)
    set(_excludes "")
    be_web_exclude_args(OUT _patterns)
    foreach(_entry IN LISTS _patterns)
        string(REPLACE "--exclude-file " "" _pattern "${_entry}")
        list(APPEND _excludes --exclude "${_pattern}")
    endforeach()
    add_custom_command(OUTPUT "${_index}"
        COMMAND "${Python3_EXECUTABLE}" "${BE_WEB_STREAMED_SPLIT}" --out "${_out}" ${ARG_SPLIT_ARGS} ${_excludes}
        DEPENDS ${_inputs}
        COMMENT "Publishing the streamed files of ${TARGET_NAME}"
        VERBATIM)
    # A source of the target, or no rule makes the file the link waits for
    target_sources(${TARGET_NAME} PRIVATE "${_index}")
    set_property(TARGET ${TARGET_NAME} APPEND PROPERTY LINK_DEPENDS "${_index}")
    string(REPLACE "@" "@@" _source "${_index}")
    target_link_options(${TARGET_NAME} PRIVATE "SHELL:--preload-file \"${_source}@${BE_WEB_STREAMED_INDEX}\"")
endfunction()

function(be_web_configure_target TARGET_NAME)
    cmake_parse_arguments(ARG "" "APP_ROOT" "" ${ARGN})
    if(NOT ARG_APP_ROOT)
        set(ARG_APP_ROOT ${CMAKE_CURRENT_SOURCE_DIR})
    endif()

    set_target_properties(${TARGET_NAME} PROPERTIES SUFFIX "${BE_WEB_OUTPUT_SUFFIX}")

    # Tied to the link and not to the configure step, so the marker never describes another page than the one in the folder
    be_web_editor_marker_command(OUT _marker_command EDITOR "${BE_EDITOR_ENABLED}"
        MARKER "$<TARGET_FILE_DIR:${TARGET_NAME}>/${TARGET_NAME}${BE_WEB_EDITOR_MARKER_SUFFIX}")
    add_custom_command(TARGET ${TARGET_NAME} POST_BUILD COMMAND ${_marker_command} VERBATIM)

    # The shell is a generated copy of web/shell.html that knows whether the build is threaded (be_web_generate_shell)
    set(_shell "${CMAKE_CURRENT_BINARY_DIR}/web/shell.html")
    set(_single "")
    if(ENGINE_SINGLE_THREAD)
        set(_single SINGLE_THREAD)
    endif()
    be_web_generate_shell(OUTPUT "${_shell}" ${_single})
    set(_editor "")
    if(BE_EDITOR_ENABLED)
        set(_editor EDITOR)
    endif()
    set(_webgpu "")
    if(ENGINE_WITH_WEBGPU)
        set(_webgpu WEBGPU)
    endif()
    be_web_link_options(OUT _link_options SHELL_FILE "${_shell}" ${_single} ${_editor} ${_webgpu})
    target_link_options(${TARGET_NAME} PRIVATE ${_link_options})
    # The shell is read at link time: a change of the page relinks (the copy changes when the source does, at the next configure,
    # which configure_file() triggers; the source is listed too)
    set_property(TARGET ${TARGET_NAME} APPEND PROPERTY LINK_DEPENDS "${BE_WEB_SHELL_FILE}" "${_shell}")
    # The pre-js scripts are part of the output .js: an edit relinks
    set_property(TARGET ${TARGET_NAME} APPEND PROPERTY LINK_DEPENDS "${BE_WEB_KEPT_FOLDER_JS}" "${BE_WEB_SAVES_JS}" "${BE_WEB_STREAMED_JS}")
    if(BE_EDITOR_ENABLED)
        set_property(TARGET ${TARGET_NAME} APPEND PROPERTY LINK_DEPENDS "${BE_WEB_EDITS_PACKAGE_JS}" "${BE_WEB_EDITS_JS}")
    endif()
    if(ENGINE_WITH_WEBGPU)
        set_property(TARGET ${TARGET_NAME} APPEND PROPERTY LINK_DEPENDS "${BE_WEB_WEBGPU_DEVICE_JS}")
    endif()

    # The page has no shader tool: the .shaderbin files come from a desktop cook, as the whole config/ does with ENGINE_WEB_COOKED_DIR
    if(NOT ENGINE_WEB_COOKED_DIR AND NOT ENGINE_WEB_SHADER_DIR)
        message(FATAL_ERROR "${TARGET_NAME}: a page needs the shaders a desktop build cooked, and neither ENGINE_WEB_SHADER_DIR nor "
            "ENGINE_WEB_COOKED_DIR is set. Cook them with a desktop build (cmake --build <desktop preset> --target ${TARGET_NAME}Cook), "
            "then pass -DENGINE_WEB_SHADER_DIR=<desktop build>/cooked/${TARGET_NAME} (tools/web/web_target.py does both)")
    endif()
    set(_cooked "")
    if(ENGINE_WEB_COOKED_DIR)
        set(_cooked COOKED_DIR "${ENGINE_WEB_COOKED_DIR}")
    endif()
    set(_shaders "")
    if(ENGINE_WEB_SHADER_DIR)
        set(_shaders SHADER_DIR "${ENGINE_WEB_SHADER_DIR}")
    endif()
    be_web_preload_args(OUT _preload
        ENGINE_ROOT "${BAGI_ENGINE_DIR}"
        APP_ROOT "${ARG_APP_ROOT}"
        WEB_ROOT "${BE_WEB_DIR}"
        APP_WEB_ROOT "${ARG_APP_ROOT}/web"
        ${_cooked} ${_shaders} ${_editor} MISSING _missing_layers
        STREAMED _streamed SPLIT_ARGS _split_args SPLIT_INPUTS _split_inputs)
    if(_missing_layers)
        string(REPLACE ";" "\n  " _missing_text "${_missing_layers}")
        # The whole config/ of ENGINE_WEB_COOKED_DIR is read back by a desktop run of the same type set; shaders alone need no such condition
        set(_same_type_set "")
        if(ENGINE_WEB_COOKED_DIR)
            set(_same_type_set " (for ENGINE_WEB_COOKED_DIR a build of the same type set, no editor)")
        endif()
        message(FATAL_ERROR "ENGINE_WEB_COOKED_DIR=${ENGINE_WEB_COOKED_DIR} ENGINE_WEB_SHADER_DIR=${ENGINE_WEB_SHADER_DIR} lack:\n  ${_missing_text}\n"
            "Cook with a desktop build: cmake --build <desktop preset> --target ${TARGET_NAME}Cook, then pass <desktop build>/cooked/${TARGET_NAME}"
            "${_same_type_set}")
    endif()
    # The Slang sources are not for a page, and the streamed folders are published beside it
    be_web_exclude_args(OUT _excludes STREAMED ${_streamed})
    foreach(_entry IN LISTS _excludes)
        string(REPLACE "--exclude-file " "" _pattern "${_entry}")
        target_link_options(${TARGET_NAME} PRIVATE "SHELL:--exclude-file \"${_pattern}\"")
    endforeach()
    foreach(_entry IN LISTS _preload)
        # One "--preload-file <spec>" per entry: SHELL: keeps the pair together and stops CMake from dropping the repeated flag
        # as a duplicate; the quotes keep a path with a space in one piece
        string(REPLACE "--preload-file " "" _spec "${_entry}")
        target_link_options(${TARGET_NAME} PRIVATE "SHELL:--preload-file \"${_spec}\"")

        # The .data package is written at link time: an edit, an added or a deleted file in the folder must relink. CONFIGURE_DEPENDS
        # makes the build re-glob, so a new file is seen without a manual configure (and each build pays for the glob)
        be_web_parse_preload_spec(SPEC "${_spec}" FOLDER _folder VIRTUAL _virtual)
        _be_web_follow_content(${TARGET_NAME} "${_folder}" "${_virtual}")
    endforeach()

    _be_web_publish_streamed(${TARGET_NAME} STREAMED ${_streamed} SPLIT_ARGS ${_split_args} SPLIT_INPUTS ${_split_inputs})

    # A folder that is not there has no entry above, and a plain build would not see its first file without a glob on it
    if(NOT IS_DIRECTORY "${ARG_APP_ROOT}/web/config")
        _be_web_follow_content(${TARGET_NAME} "${ARG_APP_ROOT}/web/config" "${BE_WEB_APP_WEB_ROOT}/config")
    endif()

    # The content is in the virtual file system of the page, not at the paths of this checkout
    target_compile_definitions(${TARGET_NAME} PRIVATE
        "BAGI_ENGINE_ROOT=\"${BE_WEB_ENGINE_ROOT}\""
        "BAGI_APP_ROOT=\"${BE_WEB_APP_ROOT}\""
        "BAGI_WEB_ROOT=\"${BE_WEB_WEB_ROOT}\""
        "BAGI_APP_WEB_ROOT=\"${BE_WEB_APP_WEB_ROOT}\""
        "BAGI_WEB_PROJECT_ROOT=\"${BE_WEB_PROJECT_ROOT}\""
    )
endfunction()

function(be_web_preload_project TARGET_NAME FOLDER)
    string(REPLACE "@" "@@" _source "${FOLDER}")
    target_link_options(${TARGET_NAME} PRIVATE "SHELL:--preload-file \"${_source}@${BE_WEB_PROJECT_ROOT}\"")
    _be_web_follow_content(${TARGET_NAME} "${FOLDER}" "${BE_WEB_PROJECT_ROOT}")
endfunction()

function(be_web_load_project_pack TARGET_NAME)
    target_link_options(${TARGET_NAME} PRIVATE "SHELL:--pre-js \"${BE_WEB_PROJECT_PACK_JS}\"")
    set_property(TARGET ${TARGET_NAME} APPEND PROPERTY LINK_DEPENDS "${BE_WEB_PROJECT_PACK_JS}")
endfunction()

# Optimisation of the web configurations (see be_web_link_options). They are plain variables, set where this file is included, so
# they only take effect when it is included before the targets are created. Checked: -O2 -DNDEBUG is on every compile line of
# web-release (compile_commands.json) and on its link line, and Debug is -O0 -g
if(EMSCRIPTEN)
    # tools/export also points it at staged copies of the XML config/ folders, to leave scenes out of the page
    set(ENGINE_WEB_COOKED_DIR "" CACHE PATH "A folder a desktop cook wrote (<desktop build>/cooked/<App>): the page preloads its layer<k>/config in place of the XML config/ folders")
    set(ENGINE_WEB_SHADER_DIR "" CACHE PATH "A folder a desktop cook wrote (<desktop build>/cooked/<App>): the page preloads the .shaderbin files of its layer<k>/config/shaders over the XML config/ folders")

    # The level of the Release build, compile and link (-Oz is smaller, see the size table in tools/web/CLAUDE.md). A cache variable only so
    # that the two can be compared; the plain variables below win over CMAKE_*_FLAGS_RELEASE of the cache
    set(BE_WEB_OPTIMIZATION "-O2" CACHE STRING "Optimisation level of the web Release build: -O2 (default), -Oz, -Os, -O3")
    set(CMAKE_C_FLAGS_RELEASE "${BE_WEB_OPTIMIZATION} -DNDEBUG")
    set(CMAKE_CXX_FLAGS_RELEASE "${BE_WEB_OPTIMIZATION} -DNDEBUG")

    # The toolchain file defines the WHOLE_ARCHIVE link feature without attributes (desktop CMake does define them). Without
    # OVERRIDE=DEFAULT a module that is linked whole by an executable and also reached as a plain dependency of a game module
    # (a game module links BECoreModule) is "Impossible to link target ... already occurred with the feature 'WHOLE_ARCHIVE'"
    set(CMAKE_LINK_LIBRARY_WHOLE_ARCHIVE_ATTRIBUTES LIBRARY_TYPE=STATIC DEDUPLICATION=YES OVERRIDE=DEFAULT)
endif()
