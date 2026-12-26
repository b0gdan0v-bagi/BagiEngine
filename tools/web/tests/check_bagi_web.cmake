# Checks of the pure functions of cmake/BagiWeb.cmake, run by test_cmake_web.py:
#   cmake -DBAGI_ENGINE_DIR=<engine checkout> -DCHECK_DIR=<scratch folder> -P tools/web/tests/check_bagi_web.cmake
# Prints "OK" at the end; the first failed check stops with a FATAL_ERROR that names it.
cmake_minimum_required(VERSION 3.31)

if(NOT BAGI_ENGINE_DIR OR NOT CHECK_DIR)
    message(FATAL_ERROR "usage: cmake -DBAGI_ENGINE_DIR=<dir> -DCHECK_DIR=<scratch dir> -P check_bagi_web.cmake")
endif()

include(${BAGI_ENGINE_DIR}/cmake/BagiWeb.cmake)

function(check_equal NAME ACTUAL EXPECTED)
    if(NOT "${ACTUAL}" STREQUAL "${EXPECTED}")
        message(FATAL_ERROR "${NAME}:\n  expected: ${EXPECTED}\n  actual:   ${ACTUAL}")
    endif()
endfunction()

# --- the output suffix and the virtual roots
check_equal("suffix" "${BE_WEB_OUTPUT_SUFFIX}" ".html")
check_equal("engine root" "${BE_WEB_ENGINE_ROOT}" "/bagi/engine")
check_equal("app root" "${BE_WEB_APP_ROOT}" "/bagi/app")
check_equal("web root" "${BE_WEB_WEB_ROOT}" "/bagi/web")
check_equal("app web root" "${BE_WEB_APP_WEB_ROOT}" "/bagi/app-web")

# --- be_web_preload_args: config/ and assets/ of each layer that has one, lowest priority first
file(MAKE_DIRECTORY "${CHECK_DIR}/engine/config" "${CHECK_DIR}/engine/assets"
                    "${CHECK_DIR}/game/config" "${CHECK_DIR}/game/assets"
                    "${CHECK_DIR}/web/config")
be_web_preload_args(OUT preload
    ENGINE_ROOT "${CHECK_DIR}/engine" APP_ROOT "${CHECK_DIR}/game" WEB_ROOT "${CHECK_DIR}/web")
set(expected
    "--preload-file ${CHECK_DIR}/engine/config@/bagi/engine/config"
    "--preload-file ${CHECK_DIR}/engine/assets@/bagi/engine/assets"
    "--preload-file ${CHECK_DIR}/game/config@/bagi/app/config"
    "--preload-file ${CHECK_DIR}/game/assets@/bagi/app/assets"
    "--preload-file ${CHECK_DIR}/web/config@/bagi/web/config")
check_equal("preload, all layers" "${preload}" "${expected}")

# A layer without assets/ gets no entry for it; a layer that is not given gets none at all
file(REMOVE_RECURSE "${CHECK_DIR}/game/assets")
be_web_preload_args(OUT preload ENGINE_ROOT "${CHECK_DIR}/engine" APP_ROOT "${CHECK_DIR}/game")
set(expected
    "--preload-file ${CHECK_DIR}/engine/config@/bagi/engine/config"
    "--preload-file ${CHECK_DIR}/engine/assets@/bagi/engine/assets"
    "--preload-file ${CHECK_DIR}/game/config@/bagi/app/config")
check_equal("preload, no game assets, no web layer" "${preload}" "${expected}")

# An "@" in a source path is written "@@" (emcc's file packager: a single "@" splits the source from the virtual path)
file(MAKE_DIRECTORY "${CHECK_DIR}/at@dir/config")
be_web_preload_args(OUT preload ENGINE_ROOT "${CHECK_DIR}/at@dir")
check_equal("preload, an @ in the path" "${preload}" "--preload-file ${CHECK_DIR}/at@@dir/config@/bagi/engine/config")

# --- be_web_parse_preload_spec undoes be_web_preload_args, an "@" in the source included
foreach(entry IN LISTS preload)
    string(REPLACE "--preload-file " "" spec "${entry}")
    be_web_parse_preload_spec(SPEC "${spec}" FOLDER parsed_folder VIRTUAL parsed_virtual)
    check_equal("parsed folder, an @ in the path" "${parsed_folder}" "${CHECK_DIR}/at@dir/config")
    check_equal("parsed virtual path, an @ in the path" "${parsed_virtual}" "/bagi/engine/config")
endforeach()
be_web_parse_preload_spec(SPEC "${CHECK_DIR}/plain/assets@/bagi/app/assets" FOLDER parsed_folder VIRTUAL parsed_virtual)
check_equal("parsed folder" "${parsed_folder}" "${CHECK_DIR}/plain/assets")
check_equal("parsed virtual path, app" "${parsed_virtual}" "/bagi/app/assets")
# Two "@" in the path, one of them next to another: what be_web_preload_args writes (each "@" doubled) reads back as the folder
file(MAKE_DIRECTORY "${CHECK_DIR}/a@b@@c/config")
be_web_preload_args(OUT preload ENGINE_ROOT "${CHECK_DIR}/a@b@@c")
check_equal("preload, two @ in the path" "${preload}" "--preload-file ${CHECK_DIR}/a@@b@@@@c/config@/bagi/engine/config")
string(REPLACE "--preload-file " "" spec "${preload}")
be_web_parse_preload_spec(SPEC "${spec}" FOLDER parsed_folder VIRTUAL parsed_virtual)
check_equal("parsed folder, two @" "${parsed_folder}" "${CHECK_DIR}/a@b@@c/config")
check_equal("parsed virtual path, two @" "${parsed_virtual}" "/bagi/engine/config")

# COOKED_DIR: the config/ of the engine and game layers come from layer0 and layer1 of the cooked folder (the numbering of the cook counts
# the layers that have a config/), assets/ and the web layer stay as they are
file(MAKE_DIRECTORY "${CHECK_DIR}/cooked/layer0/config" "${CHECK_DIR}/cooked/layer1/config" "${CHECK_DIR}/game/assets")
be_web_preload_args(OUT preload ENGINE_ROOT "${CHECK_DIR}/engine" APP_ROOT "${CHECK_DIR}/game" WEB_ROOT "${CHECK_DIR}/web"
    COOKED_DIR "${CHECK_DIR}/cooked" MISSING missing)
set(expected
    "--preload-file ${CHECK_DIR}/cooked/layer0/config@/bagi/engine/config"
    "--preload-file ${CHECK_DIR}/engine/assets@/bagi/engine/assets"
    "--preload-file ${CHECK_DIR}/cooked/layer1/config@/bagi/app/config"
    "--preload-file ${CHECK_DIR}/game/assets@/bagi/app/assets"
    "--preload-file ${CHECK_DIR}/web/config@/bagi/web/config")
check_equal("preload, cooked layers" "${preload}" "${expected}")
check_equal("nothing missing" "${missing}" "")

# A game without config/ is not a layer of the cook: its assets/ stay and the numbering does not move
file(MAKE_DIRECTORY "${CHECK_DIR}/noconfig/assets")
be_web_preload_args(OUT preload ENGINE_ROOT "${CHECK_DIR}/engine" APP_ROOT "${CHECK_DIR}/noconfig" COOKED_DIR "${CHECK_DIR}/cooked")
set(expected
    "--preload-file ${CHECK_DIR}/cooked/layer0/config@/bagi/engine/config"
    "--preload-file ${CHECK_DIR}/engine/assets@/bagi/engine/assets"
    "--preload-file ${CHECK_DIR}/noconfig/assets@/bagi/app/assets")
check_equal("preload, cooked, a game without config" "${preload}" "${expected}")

# A layer the cook did not write is no entry and is named in MISSING, a missing folder names every layer
be_web_preload_args(OUT preload ENGINE_ROOT "${CHECK_DIR}/engine" APP_ROOT "${CHECK_DIR}/game" COOKED_DIR "${CHECK_DIR}/cooked-none" MISSING missing)
check_equal("missing cooked layers" "${missing}" "${CHECK_DIR}/cooked-none/layer0/config;${CHECK_DIR}/cooked-none/layer1/config")
check_equal("no entry for a missing layer" "${preload}"
    "--preload-file ${CHECK_DIR}/engine/assets@/bagi/engine/assets;--preload-file ${CHECK_DIR}/game/assets@/bagi/app/assets")

# The game's web/ is the layer above the engine's: only its config/ enters the page (assets/, app.json and icons do not)
file(MAKE_DIRECTORY "${CHECK_DIR}/gameweb/config" "${CHECK_DIR}/gameweb/assets" "${CHECK_DIR}/gameweb/icons")
be_web_preload_args(OUT preload ENGINE_ROOT "${CHECK_DIR}/engine" APP_ROOT "${CHECK_DIR}/game" WEB_ROOT "${CHECK_DIR}/web"
    APP_WEB_ROOT "${CHECK_DIR}/gameweb")
set(expected
    "--preload-file ${CHECK_DIR}/engine/config@/bagi/engine/config"
    "--preload-file ${CHECK_DIR}/engine/assets@/bagi/engine/assets"
    "--preload-file ${CHECK_DIR}/game/config@/bagi/app/config"
    "--preload-file ${CHECK_DIR}/game/assets@/bagi/app/assets"
    "--preload-file ${CHECK_DIR}/web/config@/bagi/web/config"
    "--preload-file ${CHECK_DIR}/gameweb/config@/bagi/app-web/config")
check_equal("preload, the four layers" "${preload}" "${expected}")

# With a cook both web layers stay XML, and the game's web config/ is not a layer the cook numbers: a game without config/ leaves
# the numbering at the engine's layer0
be_web_preload_args(OUT preload ENGINE_ROOT "${CHECK_DIR}/engine" APP_ROOT "${CHECK_DIR}/game" WEB_ROOT "${CHECK_DIR}/web"
    APP_WEB_ROOT "${CHECK_DIR}/gameweb" COOKED_DIR "${CHECK_DIR}/cooked" MISSING missing)
set(expected
    "--preload-file ${CHECK_DIR}/cooked/layer0/config@/bagi/engine/config"
    "--preload-file ${CHECK_DIR}/engine/assets@/bagi/engine/assets"
    "--preload-file ${CHECK_DIR}/cooked/layer1/config@/bagi/app/config"
    "--preload-file ${CHECK_DIR}/game/assets@/bagi/app/assets"
    "--preload-file ${CHECK_DIR}/web/config@/bagi/web/config"
    "--preload-file ${CHECK_DIR}/gameweb/config@/bagi/app-web/config")
check_equal("preload, cooked, with the game's web layer" "${preload}" "${expected}")
check_equal("nothing missing with the game's web layer" "${missing}" "")
be_web_preload_args(OUT preload ENGINE_ROOT "${CHECK_DIR}/engine" APP_ROOT "${CHECK_DIR}/noconfig"
    APP_WEB_ROOT "${CHECK_DIR}/gameweb" COOKED_DIR "${CHECK_DIR}/cooked" MISSING missing)
set(expected
    "--preload-file ${CHECK_DIR}/cooked/layer0/config@/bagi/engine/config"
    "--preload-file ${CHECK_DIR}/engine/assets@/bagi/engine/assets"
    "--preload-file ${CHECK_DIR}/noconfig/assets@/bagi/app/assets"
    "--preload-file ${CHECK_DIR}/gameweb/config@/bagi/app-web/config")
check_equal("preload, cooked, the game's web layer takes no number" "${preload}" "${expected}")
check_equal("no cooked layer asked for the game's web layer" "${missing}" "")

# SHADER_DIR: the shaders folder of each ENGINE and GAME layer follows that layer's config/ entry (the numbering of the cook), over the XML
# config/. The game's folder is optional; the web layers have none.
file(MAKE_DIRECTORY "${CHECK_DIR}/shaders/layer0/config/shaders" "${CHECK_DIR}/shaders/layer1/config/shaders")
be_web_preload_args(OUT preload ENGINE_ROOT "${CHECK_DIR}/engine" APP_ROOT "${CHECK_DIR}/game" WEB_ROOT "${CHECK_DIR}/web"
    SHADER_DIR "${CHECK_DIR}/shaders" MISSING missing)
set(expected
    "--preload-file ${CHECK_DIR}/engine/config@/bagi/engine/config"
    "--preload-file ${CHECK_DIR}/shaders/layer0/config/shaders@/bagi/engine/config/shaders"
    "--preload-file ${CHECK_DIR}/engine/assets@/bagi/engine/assets"
    "--preload-file ${CHECK_DIR}/game/config@/bagi/app/config"
    "--preload-file ${CHECK_DIR}/shaders/layer1/config/shaders@/bagi/app/config/shaders"
    "--preload-file ${CHECK_DIR}/game/assets@/bagi/app/assets"
    "--preload-file ${CHECK_DIR}/web/config@/bagi/web/config")
check_equal("preload, shader folders" "${preload}" "${expected}")
check_equal("nothing missing with the shader folders" "${missing}" "")

# A game with no config/ is no layer: the engine's folder is layer0 and the numbering does not move
be_web_preload_args(OUT preload ENGINE_ROOT "${CHECK_DIR}/engine" APP_ROOT "${CHECK_DIR}/noconfig" SHADER_DIR "${CHECK_DIR}/shaders")
set(expected
    "--preload-file ${CHECK_DIR}/engine/config@/bagi/engine/config"
    "--preload-file ${CHECK_DIR}/shaders/layer0/config/shaders@/bagi/engine/config/shaders"
    "--preload-file ${CHECK_DIR}/engine/assets@/bagi/engine/assets"
    "--preload-file ${CHECK_DIR}/noconfig/assets@/bagi/app/assets")
check_equal("preload, shader folders, a game without config" "${preload}" "${expected}")

# The engine's folder must be there and is named when it is not; the game's is optional
file(MAKE_DIRECTORY "${CHECK_DIR}/shaders-engine-only/layer0/config/shaders")
be_web_preload_args(OUT preload ENGINE_ROOT "${CHECK_DIR}/engine" APP_ROOT "${CHECK_DIR}/game"
    SHADER_DIR "${CHECK_DIR}/shaders-engine-only" MISSING missing)
check_equal("the game's shader folder is optional" "${missing}" "")
check_equal("no entry for the game's missing shader folder" "${preload}"
    "--preload-file ${CHECK_DIR}/engine/config@/bagi/engine/config;--preload-file ${CHECK_DIR}/shaders-engine-only/layer0/config/shaders@/bagi/engine/config/shaders;--preload-file ${CHECK_DIR}/engine/assets@/bagi/engine/assets;--preload-file ${CHECK_DIR}/game/config@/bagi/app/config;--preload-file ${CHECK_DIR}/game/assets@/bagi/app/assets")
be_web_preload_args(OUT preload ENGINE_ROOT "${CHECK_DIR}/engine" APP_ROOT "${CHECK_DIR}/game" SHADER_DIR "${CHECK_DIR}/shaders-none" MISSING missing)
check_equal("a missing engine shader folder" "${missing}" "${CHECK_DIR}/shaders-none/layer0/config/shaders")

# With COOKED_DIR the shader folder of the same layer follows the cooked config/ (the export names staged XML copies as COOKED_DIR)
be_web_preload_args(OUT preload ENGINE_ROOT "${CHECK_DIR}/engine" SHADER_DIR "${CHECK_DIR}/shaders" COOKED_DIR "${CHECK_DIR}/cooked")
check_equal("preload, cooked config and shader folder" "${preload}"
    "--preload-file ${CHECK_DIR}/cooked/layer0/config@/bagi/engine/config;--preload-file ${CHECK_DIR}/shaders/layer0/config/shaders@/bagi/engine/config/shaders;--preload-file ${CHECK_DIR}/engine/assets@/bagi/engine/assets")

# No SHADER_DIR: no shader entry (a COOKED_DIR alone is enough: its config/ holds the .shaderbin files)
be_web_preload_args(OUT preload ENGINE_ROOT "${CHECK_DIR}/engine" COOKED_DIR "${CHECK_DIR}/cooked")
check_equal("preload, cooked only" "${preload}"
    "--preload-file ${CHECK_DIR}/cooked/layer0/config@/bagi/engine/config;--preload-file ${CHECK_DIR}/engine/assets@/bagi/engine/assets")

# --- be_web_exclude_args: the Slang sources and the tools' records stay out of the package
be_web_exclude_args(OUT excludes)
check_equal("excluded files" "${excludes}"
    "--exclude-file *.slang;--exclude-file *.slangh;--exclude-file *.artgen.json;--exclude-file *.blendsource.json")

# A game's web/ without config/, or no web/ at all, adds nothing
file(MAKE_DIRECTORY "${CHECK_DIR}/gameweb-bare/icons")
foreach(root gameweb-bare gameweb-none)
    be_web_preload_args(OUT preload ENGINE_ROOT "${CHECK_DIR}/engine" APP_WEB_ROOT "${CHECK_DIR}/${root}")
    set(expected
        "--preload-file ${CHECK_DIR}/engine/config@/bagi/engine/config"
        "--preload-file ${CHECK_DIR}/engine/assets@/bagi/engine/assets")
    check_equal("preload, ${root}" "${preload}" "${expected}")
endforeach()

# --- streamed/: the folders of the ENGINE and APP layers are answered to be excluded and split, not those of the web layers
set(s "${CHECK_DIR}/streamed")
file(MAKE_DIRECTORY "${s}/engine/config" "${s}/engine/assets/streamed" "${s}/app/config/streamed" "${s}/app/assets"
                    "${s}/web/config/streamed" "${s}/appweb/config" "${s}/cooked/layer0/config" "${s}/cooked/layer1/config/streamed")
be_web_preload_args(OUT preload ENGINE_ROOT "${s}/engine" APP_ROOT "${s}/app" WEB_ROOT "${s}/web" APP_WEB_ROOT "${s}/appweb"
    STREAMED streamed SPLIT_ARGS split_args SPLIT_INPUTS split_inputs)
check_equal("streamed folders" "${streamed}" "${s}/engine/assets/streamed;${s}/app/config/streamed")
set(expected
    --split /bagi/engine config "${s}/engine/config" "${s}/engine/config"
    --split /bagi/engine assets "${s}/engine/assets" "${s}/engine/assets"
    --split /bagi/app config "${s}/app/config" "${s}/app/config"
    --split /bagi/app assets "${s}/app/assets" "${s}/app/assets"
    --keep /bagi/web config "${s}/web/config"
    --keep /bagi/app-web config "${s}/appweb/config")
check_equal("split arguments" "${split_args}" "${expected}")
set(expected "${s}/engine/config" "${s}/engine/assets/streamed" "${s}/app/config/streamed" "${s}/app/config" "${s}/web/config" "${s}/appweb/config")
check_equal("split inputs" "${split_inputs}" "${expected}")

# A cooked config/ is split where it lies and read from the XML it was made of
be_web_preload_args(OUT preload ENGINE_ROOT "${s}/engine" APP_ROOT "${s}/app" COOKED_DIR "${s}/cooked"
    STREAMED streamed SPLIT_ARGS split_args SPLIT_INPUTS split_inputs)
check_equal("streamed folders, cooked" "${streamed}" "${s}/engine/assets/streamed;${s}/cooked/layer1/config/streamed")
set(expected
    --split /bagi/engine config "${s}/cooked/layer0/config" "${s}/engine/config"
    --split /bagi/engine assets "${s}/engine/assets" "${s}/engine/assets"
    --split /bagi/app config "${s}/cooked/layer1/config" "${s}/app/config"
    --split /bagi/app assets "${s}/app/assets" "${s}/app/assets")
check_equal("split arguments, cooked" "${split_args}" "${expected}")
foreach(input "${s}/cooked/layer1/config" "${s}/app/config" "${s}/engine/config")
    list(FIND split_inputs "${input}" index)
    if(index EQUAL -1)
        message(FATAL_ERROR "split inputs, cooked, lack ${input}: ${split_inputs}")
    endif()
endforeach()

# A page with the editor carries everything
be_web_preload_args(OUT preload ENGINE_ROOT "${s}/engine" APP_ROOT "${s}/app" EDITOR
    STREAMED streamed SPLIT_ARGS split_args SPLIT_INPUTS split_inputs)
check_equal("no streamed folders with the editor" "${streamed};${split_args};${split_inputs}" ";;")

# The pattern is the folder's own, and a wildcard character of its path stays a match of that character
be_web_exclude_args(OUT excludes STREAMED "/a/config/streamed" "/b[1]/x*?/assets/streamed")
list(SUBLIST excludes 4 -1 excludes)
check_equal("streamed excludes" "${excludes}" "--exclude-file /a/config/streamed/*;--exclude-file /b?1?/x??/assets/streamed/*")

# --- be_web_content_inputs: the files of a folder plus a stamp with the sorted list of them, rewritten only when the list changes
set(content "${CHECK_DIR}/content")
set(stamp "${CHECK_DIR}/stamps/content.txt")
file(WRITE "${content}/b.txt" "b")
file(WRITE "${content}/sub/a@x@.txt" "a")
be_web_content_inputs(OUT inputs FOLDER "${content}" STAMP "${stamp}")
check_equal("content inputs" "${inputs}" "${content}/b.txt;${content}/sub/a@x@.txt;${stamp}")
file(READ "${stamp}" stamp_text)
check_equal("stamp text" "${stamp_text}" "${content}/b.txt\n${content}/sub/a%40x%40.txt\n")

# The same list: the stamp is not touched (the time is read to the second, so wait longer than that)
file(TIMESTAMP "${stamp}" stamp_time "%Y-%m-%d %H:%M:%S")
execute_process(COMMAND ${CMAKE_COMMAND} -E sleep 1.5)
be_web_content_inputs(OUT inputs FOLDER "${content}" STAMP "${stamp}")
file(TIMESTAMP "${stamp}" stamp_time_again "%Y-%m-%d %H:%M:%S")
check_equal("stamp untouched when the list is the same" "${stamp_time_again}" "${stamp_time}")

# An added file and a deleted one both change the stamp (a deletion is the case that no input of the link shows)
file(WRITE "${content}/c.txt" "c")
be_web_content_inputs(OUT inputs FOLDER "${content}" STAMP "${stamp}")
file(READ "${stamp}" stamp_added)
check_equal("stamp, file added" "${stamp_added}" "${content}/b.txt\n${content}/c.txt\n${content}/sub/a%40x%40.txt\n")
file(REMOVE "${content}/b.txt" "${content}/c.txt")
be_web_content_inputs(OUT inputs FOLDER "${content}" STAMP "${stamp}")
file(READ "${stamp}" stamp_removed)
check_equal("stamp, files deleted" "${stamp_removed}" "${content}/sub/a%40x%40.txt\n")
check_equal("content inputs after the deletion" "${inputs}" "${content}/sub/a@x@.txt;${stamp}")

# A folder that is not there is the stamp alone, so that its appearing can be told from the stamp
be_web_content_inputs(OUT inputs FOLDER "${CHECK_DIR}/content-none/config" STAMP "${CHECK_DIR}/stamps/none.txt")
check_equal("content inputs of a missing folder" "${inputs}" "${CHECK_DIR}/stamps/none.txt")
file(READ "${CHECK_DIR}/stamps/none.txt" stamp_none)
check_equal("stamp of a missing folder" "${stamp_none}" "\n")

# --- be_web_link_options: the same list for every configuration, the assertions behind a generator expression
be_web_link_options(OUT options)
foreach(required -sALLOW_MEMORY_GROWTH=1 -sMIN_WEBGL_VERSION=1 -sMAX_WEBGL_VERSION=2 -sEXIT_RUNTIME=1)
    list(FIND options "${required}" index)
    if(index EQUAL -1)
        message(FATAL_ERROR "link options lack ${required}: ${options}")
    endif()
endforeach()
list(FIND options "-sASSERTIONS=1" index)
if(NOT index EQUAL -1)
    message(FATAL_ERROR "the assertions are not behind a generator expression: ${options}")
endif()
list(FIND options "$<$<CONFIG:Debug>:-sASSERTIONS=1>" index)
if(index EQUAL -1)
    message(FATAL_ERROR "link options lack the assertions for Debug: ${options}")
endif()

# --- threads: the threaded list has -pthread and the pool, the single-thread list has neither
set(thread_options -pthread -sPTHREAD_POOL_SIZE=${BE_WEB_THREAD_POOL_SIZE} -sPTHREAD_POOL_SIZE_STRICT=2 -sMAXIMUM_MEMORY=${BE_WEB_MAXIMUM_MEMORY} -Wno-pthreads-mem-growth)
check_equal("pool size" "${BE_WEB_THREAD_POOL_SIZE}" "5")
foreach(required IN LISTS thread_options)
    list(FIND options "${required}" index)
    if(index EQUAL -1)
        message(FATAL_ERROR "the threaded link options lack ${required}: ${options}")
    endif()
endforeach()
be_web_link_options(OUT single_options SINGLE_THREAD)
foreach(forbidden IN LISTS thread_options)
    list(FIND single_options "${forbidden}" index)
    if(NOT index EQUAL -1)
        message(FATAL_ERROR "the single-thread link options have ${forbidden}: ${single_options}")
    endif()
endforeach()
# What the single-thread list shares with the threaded one stays: the same settings, only the thread ones differ
set(options_without_threads ${options})
list(REMOVE_ITEM options_without_threads ${thread_options})
check_equal("single-thread options are the threaded ones without the thread settings" "${single_options}" "${options_without_threads}")
# The pool holds the TaskManager's workers and one more (TaskManager.cpp checks the same at compile time through the definition)
file(READ "${BAGI_ENGINE_DIR}/src/Modules/TaskSystem/src/TaskSystem/TaskManager.h" task_manager_header)
if(NOT task_manager_header MATCHES "kMaxWorkerThreads = ([0-9]+);")
    message(FATAL_ERROR "TaskManager.h has no kMaxWorkerThreads")
endif()
math(EXPR needed "${CMAKE_MATCH_1} + 1")
if(BE_WEB_THREAD_POOL_SIZE LESS needed)
    message(FATAL_ERROR "BE_WEB_THREAD_POOL_SIZE ${BE_WEB_THREAD_POOL_SIZE} is below kMaxWorkerThreads + 1 = ${needed}")
endif()

# --- the HTML shell: the file exists and the link options name it, as one SHELL: entry
check_equal("shell file" "${BE_WEB_SHELL_FILE}" "${BAGI_ENGINE_DIR}/web/shell.html")
if(NOT EXISTS "${BE_WEB_SHELL_FILE}")
    message(FATAL_ERROR "the shell file does not exist: ${BE_WEB_SHELL_FILE}")
endif()
list(FIND options "SHELL:--shell-file \"${BE_WEB_SHELL_FILE}\"" index)
if(index EQUAL -1)
    message(FATAL_ERROR "link options lack --shell-file: ${options}")
endif()

# --- the save folder: IDBFS linked, FS exported, web/kept_folder.js and then web/saves.js as --pre-js, in the threaded and in the
# single-thread list (the second script reads the name the first one defines, so the order is part of the contract)
check_equal("kept folder script" "${BE_WEB_KEPT_FOLDER_JS}" "${BAGI_ENGINE_DIR}/web/kept_folder.js")
check_equal("saves script" "${BE_WEB_SAVES_JS}" "${BAGI_ENGINE_DIR}/web/saves.js")
foreach(script "${BE_WEB_KEPT_FOLDER_JS}" "${BE_WEB_SAVES_JS}")
    if(NOT EXISTS "${script}")
        message(FATAL_ERROR "a pre-js script does not exist: ${script}")
    endif()
endforeach()
foreach(list_name options single_options)
    foreach(required -lidbfs.js -sEXPORTED_RUNTIME_METHODS=FS "SHELL:--pre-js \"${BE_WEB_KEPT_FOLDER_JS}\""
                     "SHELL:--pre-js \"${BE_WEB_SAVES_JS}\"")
        list(FIND ${list_name} "${required}" index)
        if(index EQUAL -1)
            message(FATAL_ERROR "${list_name} lacks ${required}: ${${list_name}}")
        endif()
    endforeach()
    list(FIND ${list_name} "SHELL:--pre-js \"${BE_WEB_KEPT_FOLDER_JS}\"" kept_index)
    list(FIND ${list_name} "SHELL:--pre-js \"${BE_WEB_SAVES_JS}\"" saves_index)
    if(NOT kept_index LESS saves_index)
        message(FATAL_ERROR "${list_name}: kept_folder.js has to be linked before saves.js: ${${list_name}}")
    endif()
endforeach()

# --- the streamed files: web/streamed.js is linked as --pre-js in every page, and C++ reads the index where the build preloads it
check_equal("streamed script" "${BE_WEB_STREAMED_JS}" "${BAGI_ENGINE_DIR}/web/streamed.js")
if(NOT EXISTS "${BE_WEB_STREAMED_JS}")
    message(FATAL_ERROR "a pre-js script does not exist: ${BE_WEB_STREAMED_JS}")
endif()
foreach(list_name options single_options)
    list(FIND ${list_name} "SHELL:--pre-js \"${BE_WEB_STREAMED_JS}\"" index)
    if(index EQUAL -1)
        message(FATAL_ERROR "${list_name} lacks web/streamed.js: ${${list_name}}")
    endif()
endforeach()
file(STRINGS "${BAGI_ENGINE_DIR}/src/Modules/BECore/FileSystem/RemoteContent.cpp" index_path REGEX "kIndexPath = ")
if(NOT index_path MATCHES "\"${BE_WEB_STREAMED_INDEX}\"")
    message(FATAL_ERROR "RemoteContent.cpp reads the index elsewhere than ${BE_WEB_STREAMED_INDEX}: ${index_path}")
endif()

# --- the project pack: web/project_pack.js is linked only by be_web_load_project_pack, and writes where this build opens and reads
check_equal("project pack script" "${BE_WEB_PROJECT_PACK_JS}" "${BAGI_ENGINE_DIR}/web/project_pack.js")
foreach(list_name options single_options)
    list(FIND ${list_name} "SHELL:--pre-js \"${BE_WEB_PROJECT_PACK_JS}\"" index)
    if(NOT index EQUAL -1)
        message(FATAL_ERROR "${list_name}: every page would load a project from beside it: ${${list_name}}")
    endif()
endforeach()
file(STRINGS "${BE_WEB_PROJECT_PACK_JS}" pack_roots REGEX "var k(ProjectRoot|StreamedIndexPath) = ")
foreach(path "${BE_WEB_PROJECT_ROOT}" "${BE_WEB_STREAMED_INDEX}")
    if(NOT pack_roots MATCHES "\"${path}\"")
        message(FATAL_ERROR "web/project_pack.js writes elsewhere than ${path}: ${pack_roots}")
    endif()
endforeach()

# --- the edit layer: web/edits_package.js and then web/edits.js are linked after saves.js only for EDITOR, in both lists (edits.js reads the
# name the writer defines), and a page without the editor has no trace of either
check_equal("edits script" "${BE_WEB_EDITS_JS}" "${BAGI_ENGINE_DIR}/web/edits.js")
check_equal("edits package script" "${BE_WEB_EDITS_PACKAGE_JS}" "${BAGI_ENGINE_DIR}/web/edits_package.js")
foreach(script "${BE_WEB_EDITS_JS}" "${BE_WEB_EDITS_PACKAGE_JS}")
    if(NOT EXISTS "${script}")
        message(FATAL_ERROR "a pre-js script does not exist: ${script}")
    endif()
endforeach()
be_web_link_options(OUT editor_options EDITOR)
be_web_link_options(OUT editor_single_options SINGLE_THREAD EDITOR)
foreach(list_name editor_options editor_single_options)
    list(FIND ${list_name} "SHELL:--pre-js \"${BE_WEB_EDITS_JS}\"" edits_index)
    list(FIND ${list_name} "SHELL:--pre-js \"${BE_WEB_EDITS_PACKAGE_JS}\"" package_index)
    list(FIND ${list_name} "SHELL:--pre-js \"${BE_WEB_SAVES_JS}\"" saves_index)
    if(package_index EQUAL -1 OR NOT saves_index LESS package_index)
        message(FATAL_ERROR "${list_name}: edits_package.js has to be linked after saves.js: ${${list_name}}")
    endif()
    if(edits_index EQUAL -1 OR NOT package_index LESS edits_index)
        message(FATAL_ERROR "${list_name}: edits.js has to be linked after edits_package.js: ${${list_name}}")
    endif()
endforeach()
foreach(list_name options single_options)
    foreach(script "${BE_WEB_EDITS_JS}" "${BE_WEB_EDITS_PACKAGE_JS}")
        list(FIND ${list_name} "SHELL:--pre-js \"${script}\"" script_index)
        if(NOT script_index EQUAL -1)
            message(FATAL_ERROR "${list_name}: a build without the editor links ${script}: ${${list_name}}")
        endif()
    endforeach()
endforeach()
# What the editor adds is those two scripts
set(editor_without_edits ${editor_options})
list(REMOVE_ITEM editor_without_edits "SHELL:--pre-js \"${BE_WEB_EDITS_PACKAGE_JS}\"" "SHELL:--pre-js \"${BE_WEB_EDITS_JS}\"")
check_equal("EDITOR adds only the edits scripts" "${editor_without_edits}" "${options}")

# --- WebGPU: web/webgpu_device.js is linked as --pre-js only for WEBGPU, in both lists, and it adds nothing else
check_equal("WebGPU device script" "${BE_WEB_WEBGPU_DEVICE_JS}" "${BAGI_ENGINE_DIR}/web/webgpu_device.js")
if(NOT EXISTS "${BE_WEB_WEBGPU_DEVICE_JS}")
    message(FATAL_ERROR "a pre-js script does not exist: ${BE_WEB_WEBGPU_DEVICE_JS}")
endif()
foreach(list_name options single_options)
    list(FIND ${list_name} "SHELL:--pre-js \"${BE_WEB_WEBGPU_DEVICE_JS}\"" index)
    if(NOT index EQUAL -1)
        message(FATAL_ERROR "${list_name}: a build without WebGPU asks for a device: ${${list_name}}")
    endif()
endforeach()
be_web_link_options(OUT webgpu_options WEBGPU)
be_web_link_options(OUT webgpu_single_options SINGLE_THREAD WEBGPU)
foreach(list_name webgpu_options webgpu_single_options)
    list(FIND ${list_name} "SHELL:--pre-js \"${BE_WEB_WEBGPU_DEVICE_JS}\"" index)
    if(index EQUAL -1)
        message(FATAL_ERROR "${list_name} lacks the WebGPU device script: ${${list_name}}")
    endif()
endforeach()
set(webgpu_without_script ${webgpu_options})
list(REMOVE_ITEM webgpu_without_script "SHELL:--pre-js \"${BE_WEB_WEBGPU_DEVICE_JS}\"")
check_equal("WEBGPU adds only the device script" "${webgpu_without_script}" "${options}")

# --- be_web_generate_shell: a copy of the shell with the placeholder replaced, 1 for a threaded build and 0 for a single-thread one
file(READ "${BE_WEB_SHELL_FILE}" shell_source)
string(FIND "${shell_source}" "@BAGI_WEB_THREADS@" placeholder_at)
if(placeholder_at EQUAL -1)
    message(FATAL_ERROR "web/shell.html has no @BAGI_WEB_THREADS@ placeholder")
endif()
be_web_generate_shell(OUTPUT "${CHECK_DIR}/shell/threaded.html")
be_web_generate_shell(OUTPUT "${CHECK_DIR}/shell/single.html" SINGLE_THREAD)
file(READ "${CHECK_DIR}/shell/threaded.html" shell_threaded)
file(READ "${CHECK_DIR}/shell/single.html" shell_single)
string(FIND "${shell_threaded}" "var threaded = \"1\" === \"1\";" at)
if(at EQUAL -1)
    message(FATAL_ERROR "the threaded copy of the shell does not say threaded = 1")
endif()
string(FIND "${shell_single}" "var threaded = \"0\" === \"1\";" at)
if(at EQUAL -1)
    message(FATAL_ERROR "the single-thread copy of the shell does not say threaded = 0")
endif()
foreach(copy shell_threaded shell_single)
    string(FIND "${${copy}}" "@BAGI_WEB_THREADS@" at)
    if(NOT at EQUAL -1)
        message(FATAL_ERROR "${copy}: the placeholder is still there")
    endif()
    # Nothing else changed: the CSS at-rules, the SCRIPT placeholder of emcc and the length apart from the placeholder's own
    string(FIND "${${copy}}" "@supports (height: 100dvh)" at)
    if(at EQUAL -1)
        message(FATAL_ERROR "${copy}: the CSS @supports rule was lost")
    endif()
    string(FIND "${${copy}}" "{{{ SCRIPT }}}" at)
    if(at EQUAL -1)
        message(FATAL_ERROR "${copy}: the SCRIPT placeholder of emcc was lost")
    endif()
endforeach()
string(LENGTH "${shell_source}" source_length)
string(LENGTH "${shell_threaded}" threaded_length)
string(LENGTH "@BAGI_WEB_THREADS@" placeholder_length)
math(EXPR expected_length "${source_length} - ${placeholder_length} + 1")
check_equal("threaded copy differs from the source by the placeholder only" "${threaded_length}" "${expected_length}")
# The link options name the copy when they are given one
be_web_link_options(OUT copy_options SHELL_FILE "${CHECK_DIR}/shell/threaded.html")
list(FIND copy_options "SHELL:--shell-file \"${CHECK_DIR}/shell/threaded.html\"" index)
if(index EQUAL -1)
    message(FATAL_ERROR "link options do not name the SHELL_FILE: ${copy_options}")
endif()

# --- be_web_editor_marker_command: a build with the editor writes the marker, one without it removes a stale one
set(marker "${CHECK_DIR}/marker/Game.editor")
file(MAKE_DIRECTORY "${CHECK_DIR}/marker")
be_web_editor_marker_command(OUT with_editor MARKER "${marker}" EDITOR TRUE)
be_web_editor_marker_command(OUT without_editor MARKER "${marker}" EDITOR FALSE)
# An unset BE_EDITOR_ENABLED arrives as an empty value: no editor
be_web_editor_marker_command(OUT unset_editor MARKER "${marker}" EDITOR "")
check_equal("an empty EDITOR is no editor" "${unset_editor}" "${without_editor}")
foreach(step "with_editor;TRUE" "with_editor;TRUE" "without_editor;FALSE" "without_editor;FALSE")
    list(GET step 0 command_name)
    list(GET step 1 expected)
    execute_process(COMMAND ${${command_name}} RESULT_VARIABLE result)
    check_equal("exit code of the marker command ${command_name}" "${result}" "0")
    set(there FALSE)
    if(EXISTS "${marker}")
        set(there TRUE)
    endif()
    check_equal("the marker after ${command_name}" "${there}" "${expected}")
endforeach()

message("OK")
