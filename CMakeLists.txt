cmake_minimum_required(VERSION 3.22)
project(AstaPS VERSION 0.1.0 DESCRIPTION "io.xiaohua.astaps native server" LANGUAGES CXX)
include(CTest)
include(GNUInstallDirs)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(ASTAPS_SANITIZE "Instrument native targets with ASan and UBSan" OFF)
option(ASTAPS_WARNINGS_AS_ERRORS "Treat warnings in native sources as errors" OFF)
find_package(Threads REQUIRED)
find_package(nlohmann_json 3.11 CONFIG REQUIRED)
find_package(Protobuf 3.21 REQUIRED)
find_package(ZLIB REQUIRED)

# Keep all project flags private. Imported libraries carry their own build options.
function(astaps_target target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
        if(ASTAPS_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE /WX)
        endif()
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wformat=2)
        if(ASTAPS_WARNINGS_AS_ERRORS)
            target_compile_options(${target} PRIVATE -Werror)
        endif()
        if(ASTAPS_SANITIZE)
            target_compile_options(${target} PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
            target_link_options(${target} PRIVATE -fsanitize=address,undefined)
        endif()
    endif()
endfunction()

function(astaps_module name)
    add_library(astaps_${name} STATIC ${ARGN})
    add_library(io::xiaohua::${name} ALIAS astaps_${name})
    target_include_directories(astaps_${name} PUBLIC "${PROJECT_SOURCE_DIR}/native/include")
    target_compile_features(astaps_${name} PUBLIC cxx_std_20)
    astaps_target(astaps_${name})
endfunction()

function(astaps_test name)
    if(BUILD_TESTING)
        add_executable(test_${name} "native/tests/${name}.cpp")
        target_link_libraries(test_${name} PRIVATE io::xiaohua::${name} ${ARGN})
        astaps_target(test_${name})
        add_test(NAME ${name} COMMAND test_${name})
        set_tests_properties(${name} PROPERTIES TIMEOUT 90)
    endif()
endfunction()

# Compile only the compact, indexed schema into the executable. No runtime search
# paths, Java class loader, protoc invocation or downloads are needed.
add_executable(astaps_schema_compiler native/tools/bundle_schema.cpp)
target_link_libraries(astaps_schema_compiler PRIVATE protobuf::libprotobuf ZLIB::ZLIB)
astaps_target(astaps_schema_compiler)
set(schema "${PROJECT_SOURCE_DIR}/src/main/resources/protocol/diagnostic-descriptors.pb")
set(commands "${PROJECT_SOURCE_DIR}/native/schema/commands.tsv")
set(bundle "${CMAKE_CURRENT_BINARY_DIR}/generated/schema.cpp")
add_custom_command(OUTPUT "${bundle}"
    COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/generated"
    COMMAND astaps_schema_compiler "${schema}" "${commands}" "${bundle}"
    DEPENDS astaps_schema_compiler "${schema}" "${commands}" VERBATIM)
astaps_module(protocol native/src/protocol/registry.cpp native/src/protocol/frame.cpp "${bundle}")
target_include_directories(astaps_protocol PRIVATE native/src/protocol)
target_link_libraries(astaps_protocol PUBLIC nlohmann_json::nlohmann_json
    PRIVATE protobuf::libprotobuf ZLIB::ZLIB)
astaps_test(protocol Threads::Threads)

find_package(OpenSSL 3 REQUIRED)
find_package(SQLite3 3.37 REQUIRED)
find_package(LibArchive REQUIRED)

astaps_module(runtime native/src/runtime/runtime.cpp)
target_link_libraries(astaps_runtime PUBLIC Threads::Threads)
astaps_test(runtime)

astaps_module(storage native/src/storage/storage.cpp)
target_link_libraries(astaps_storage PUBLIC nlohmann_json::nlohmann_json
    PRIVATE SQLite::SQLite3 OpenSSL::Crypto Threads::Threads)
astaps_test(storage SQLite::SQLite3 Threads::Threads)

astaps_module(configuration
    native/src/configuration/configuration.cpp
    native/src/configuration/defaults.cpp
    native/src/configuration/inspector.cpp
    native/src/configuration/endpoints.cpp
    native/src/configuration/resources.cpp)
target_link_libraries(astaps_configuration PUBLIC nlohmann_json::nlohmann_json
    PRIVATE OpenSSL::Crypto LibArchive::LibArchive)
if(WIN32)
    target_link_libraries(astaps_configuration PRIVATE advapi32 ws2_32)
endif()

find_package(httplib 0.18 CONFIG QUIET)
if(TARGET httplib::httplib)
    set(ASTAPS_HTTP httplib::httplib)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(HTTP REQUIRED IMPORTED_TARGET cpp-httplib>=0.18.0)
    set(ASTAPS_HTTP PkgConfig::HTTP)
endif()
astaps_module(transport native/src/transport/listener.cpp)
target_link_libraries(astaps_transport PUBLIC io::xiaohua::runtime ${ASTAPS_HTTP} OpenSSL::SSL)
astaps_test(transport)
astaps_test(configuration LibArchive::LibArchive Threads::Threads)

astaps_module(support native/src/support/json.cpp)
target_link_libraries(astaps_support PUBLIC nlohmann_json::nlohmann_json)
astaps_test(support)
astaps_module(settings native/src/server/settings.cpp)
target_link_libraries(astaps_settings PUBLIC io::xiaohua::configuration io::xiaohua::transport io::xiaohua::support)

astaps_module(economy native/src/domain/economy.cpp)
target_link_libraries(astaps_economy PUBLIC nlohmann_json::nlohmann_json)
astaps_module(world native/src/domain/world.cpp)
target_link_libraries(astaps_world PUBLIC io::xiaohua::economy)
astaps_module(players native/src/domain/players.cpp)
target_link_libraries(astaps_players PUBLIC io::xiaohua::storage
    PRIVATE io::xiaohua::world io::xiaohua::economy)
astaps_test(economy)
astaps_test(world)
astaps_test(players Threads::Threads)

astaps_module(cli native/src/cli/options.cpp)
target_link_libraries(astaps_cli PUBLIC io::xiaohua::configuration)
astaps_test(cli)
