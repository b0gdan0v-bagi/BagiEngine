# RoomStore Module CMake Configuration
# What a server keeps about its players: the storage interface, a backend in memory, one over SQLite and one over Postgres. Pure code over the record
# types of Games and Rooms with no static initializers, so executables link it as an ordinary static library. Added only with
# ENGINE_WITH_REMOTE_CONTROL: a store is for a server.

be_add_module(RoomStore LINK
    BECoreModule
    GamesModule
    RoomsModule
)

# SQLite is the system's, nothing is vendored: without it the module builds and MakeRoomStore() refuses `sqlite:`. GLOBAL, so that the tests can link
# the same target
find_package(SQLite3 QUIET GLOBAL)
set(ROOM_STORE_SQLITE_TARGET "")
if(SQLite3_FOUND)
    # CMake 4.3 renamed the target of FindSQLite3
    if(TARGET SQLite3::SQLite3)
        set(ROOM_STORE_SQLITE_TARGET SQLite3::SQLite3)
    else()
        set(ROOM_STORE_SQLITE_TARGET SQLite::SQLite3)
    endif()
    target_link_libraries(RoomStoreModule PRIVATE ${ROOM_STORE_SQLITE_TARGET})
    target_compile_definitions(RoomStoreModule PUBLIC BE_ROOMSTORE_SQLITE=1)
    message(STATUS "RoomStore: SQLite ${SQLite3_VERSION}")
else()
    target_compile_definitions(RoomStoreModule PUBLIC BE_ROOMSTORE_SQLITE=0)
    message(STATUS "RoomStore: no SQLite (the backend `sqlite:` is not built)")
endif()
set(BE_ROOMSTORE_SQLITE_TARGET "${ROOM_STORE_SQLITE_TARGET}" CACHE INTERNAL "The SQLite target RoomStoreModule links, empty without SQLite")

# Postgres is the system's libpq. Asked for by ENGINE_WITH_POSTGRES (the preset of the server image), and then it has to be there: a server that
# silently lacked the backend would refuse its own database at the start
if(ENGINE_WITH_POSTGRES)
    if(WIN32)
        message(FATAL_ERROR "ENGINE_WITH_POSTGRES: the backend waits on POSIX sockets, it is not built on Windows")
    endif()
    find_package(PostgreSQL REQUIRED)
    target_link_libraries(RoomStoreModule PRIVATE PostgreSQL::PostgreSQL)
    target_compile_definitions(RoomStoreModule PUBLIC BE_ROOMSTORE_POSTGRES=1)
    message(STATUS "RoomStore: libpq ${PostgreSQL_VERSION_STRING}")
else()
    target_compile_definitions(RoomStoreModule PUBLIC BE_ROOMSTORE_POSTGRES=0)
endif()

# The contract of IRoomStore against the database of BAGI_ROOMS_DATABASE. check/ is outside src/, so the module glob does not take main.cpp
be_add_headless_executable(BagiRoomStoreCheck
    SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/check/main.cpp
    LINK RoomStoreModule
)
