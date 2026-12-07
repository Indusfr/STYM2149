# Lua 5.4.7 (third_party/lua, Lua.org, PUC-Rio, MIT; see its PROVENANCE.md): the scripts of the controllers.
# Compiled unmodified as C++ (which Lua supports: its errors are then C++ exceptions, so that the destructors of the
# editor's code between a script and an error run), without the libraries a script must not reach (files, system,
# modules, debug).
set(STYM_LUA_DIR "${CMAKE_SOURCE_DIR}/third_party/lua")
file(GLOB STYM_LUA_SOURCES CONFIGURE_DEPENDS "${STYM_LUA_DIR}/*.c")
set_source_files_properties(${STYM_LUA_SOURCES} PROPERTIES LANGUAGE CXX)
add_library(stym_lua STATIC ${STYM_LUA_SOURCES})
set_target_properties(stym_lua PROPERTIES LINKER_LANGUAGE CXX POSITION_INDEPENDENT_CODE ON)
target_include_directories(stym_lua SYSTEM PUBLIC "${STYM_LUA_DIR}")
if(MSVC)
  target_compile_options(stym_lua PRIVATE /W0)
  target_compile_definitions(stym_lua PRIVATE _CRT_SECURE_NO_WARNINGS)
else()
  target_compile_options(stym_lua PRIVATE -w)
endif()
