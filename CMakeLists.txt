cmake_minimum_required(VERSION 3.22)
project(AstaPS VERSION 0.2.0 DESCRIPTION "io.xiaohua.astaps native server" LANGUAGES C CXX)
include(CTest)
include(GNUInstallDirs)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

option(ASTAPS_SANITIZE "Instrument native targets with ASan and UBSan" OFF)
option(ASTAPS_WARNINGS_AS_ERRORS "Treat warnings in native sources as errors" OFF)
find_package(Threads REQUIRED)
find_package(nlohmann_json 3.11 CONFIG REQUIRED)
if(VCPKG_TARGET_TRIPLET)
    # Recent Protobuf packages carry the required Abseil libraries on the
    # imported target. The older CMake module cannot resolve those links.
    find_package(Protobuf CONFIG REQUIRED)
else()
    find_package(Protobuf 3.21 REQUIRED)
endif()
find_package(ZLIB REQUIRED)

# Keep all project flags private. Imported libraries carry their own build options.
function(astaps_target target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8 /bigobj)
        target_compile_definitions(${target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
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

function(astaps_suite name)
    if(BUILD_TESTING)
        add_executable(test_${name} "native/tests/${name}.cpp")
        target_link_libraries(test_${name} PRIVATE ${ARGN})
        astaps_target(test_${name})
        add_test(NAME ${name} COMMAND test_${name})
        set_tests_properties(${name} PROPERTIES TIMEOUT 90)
    endif()
endfunction()

function(astaps_test name)
    astaps_suite(${name} io::xiaohua::${name} ${ARGN})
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
if(VCPKG_TARGET_TRIPLET)
    find_package(unofficial-sqlite3 CONFIG REQUIRED)
    add_library(SQLite::SQLite3 ALIAS unofficial::sqlite3::sqlite3)
else()
    find_package(SQLite3 3.38 REQUIRED)
endif()
find_package(LibArchive REQUIRED)

function(astaps_asset name file)
    set(output "${CMAKE_CURRENT_BINARY_DIR}/embedded/${name}.cpp")
    add_custom_command(OUTPUT "${output}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/embedded"
        COMMAND "${CMAKE_COMMAND}" "-DINPUT=${PROJECT_SOURCE_DIR}/native/${file}" "-DOUTPUT=${output}"
            "-DSYMBOL=${name}" -P "${PROJECT_SOURCE_DIR}/native/cmake/embed.cmake"
        DEPENDS "native/${file}" native/cmake/embed.cmake VERBATIM)
    target_sources(astaps_assets PRIVATE "${output}")
endfunction()
astaps_module(assets)
astaps_asset(console_html web/index.html)
astaps_asset(console_css web/style.css)
astaps_asset(console_js web/app.js)
astaps_asset(example_rules examples/workshop.json)

astaps_module(runtime native/src/runtime/runtime.cpp)
target_link_libraries(astaps_runtime PUBLIC Threads::Threads)
astaps_test(runtime)

astaps_module(support native/src/support/json.cpp)
target_link_libraries(astaps_support PUBLIC nlohmann_json::nlohmann_json)
astaps_test(support)

astaps_module(storage native/src/storage/storage.cpp native/src/storage/rooms.cpp)
target_link_libraries(astaps_storage PUBLIC nlohmann_json::nlohmann_json
    PRIVATE io::xiaohua::support SQLite::SQLite3 OpenSSL::Crypto Threads::Threads)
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

find_package(httplib CONFIG QUIET)
if(httplib_FOUND AND httplib_VERSION VERSION_LESS "0.18")
    message(FATAL_ERROR "cpp-httplib 0.18 or newer is required")
endif()
if(TARGET httplib::httplib)
    set(ASTAPS_HTTP httplib::httplib)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(HTTP REQUIRED IMPORTED_TARGET cpp-httplib>=0.18.0)
    set(ASTAPS_HTTP PkgConfig::HTTP)
endif()
astaps_module(transport native/src/transport/listener.cpp)
target_link_libraries(astaps_transport PUBLIC io::xiaohua::runtime ${ASTAPS_HTTP} OpenSSL::SSL)
if(WIN32)
    target_link_libraries(astaps_transport PUBLIC ws2_32 crypt32)
endif()
astaps_test(transport)
astaps_test(configuration LibArchive::LibArchive Threads::Threads)

astaps_module(settings native/src/server/settings.cpp)
target_link_libraries(astaps_settings PUBLIC io::xiaohua::configuration io::xiaohua::transport io::xiaohua::support)

astaps_module(markers native/src/domain/markers.cpp)
target_link_libraries(astaps_markers PUBLIC nlohmann_json::nlohmann_json)
astaps_test(markers)
astaps_module(profile native/src/domain/profile.cpp)
target_link_libraries(astaps_profile PUBLIC nlohmann_json::nlohmann_json)
astaps_module(economy native/src/domain/economy.cpp)
target_link_libraries(astaps_economy PUBLIC nlohmann_json::nlohmann_json)
astaps_module(world native/src/domain/world.cpp)
target_link_libraries(astaps_world PUBLIC io::xiaohua::economy)
astaps_module(production native/src/domain/production.cpp native/src/domain/compounds.cpp)
target_link_libraries(astaps_production PUBLIC io::xiaohua::economy)
astaps_module(events native/src/domain/events.cpp)
target_link_libraries(astaps_events PUBLIC io::xiaohua::world)
foreach(name IN ITEMS equipment progression expeditions navigation seasons housing gear tower investigation training combat scenes stories)
    astaps_module(${name} native/src/domain/${name}.cpp)
    target_link_libraries(astaps_${name} PUBLIC io::xiaohua::economy)
    astaps_test(${name})
endforeach()
# Rule-source indexing has its own translation unit so adding a signal
# does not rebuild every simulation that merely emits one.
astaps_module(signals native/src/domain/signals.cpp)
target_link_libraries(astaps_signals PUBLIC nlohmann_json::nlohmann_json)
foreach(name IN ITEMS stories progression seasons investigation scenes)
    target_link_libraries(astaps_${name} PUBLIC io::xiaohua::signals)
endforeach()
target_sources(astaps_scenes PRIVATE native/src/domain/scenarios.cpp)
target_sources(astaps_combat PRIVATE native/src/domain/intent.cpp)
target_link_libraries(astaps_tower PUBLIC io::xiaohua::combat)
target_link_libraries(astaps_gear PUBLIC io::xiaohua::equipment)
astaps_module(onboarding native/src/domain/onboarding.cpp)
target_link_libraries(astaps_onboarding PUBLIC io::xiaohua::world io::xiaohua::profile)
astaps_module(supplies native/src/domain/supplies.cpp)
target_link_libraries(astaps_supplies PUBLIC io::xiaohua::economy)
astaps_module(field native/src/domain/field.cpp native/src/domain/tactics.cpp)
target_sources(astaps_field PRIVATE native/src/domain/resonance.cpp native/src/domain/field_party.cpp)
target_link_libraries(astaps_field PUBLIC io::xiaohua::combat)
astaps_module(challenge native/src/domain/challenge.cpp)
target_link_libraries(astaps_challenge PUBLIC io::xiaohua::combat)
astaps_module(civic native/src/domain/civic.cpp)
target_link_libraries(astaps_civic PUBLIC io::xiaohua::economy)
astaps_module(presets native/src/domain/presets.cpp)
target_link_libraries(astaps_presets PUBLIC io::xiaohua::equipment)
astaps_module(facilities native/src/domain/facilities.cpp)
target_link_libraries(astaps_facilities PUBLIC io::xiaohua::scenes io::xiaohua::economy)
astaps_module(residents native/src/domain/residents.cpp)
target_link_libraries(astaps_residents PUBLIC io::xiaohua::economy io::xiaohua::training)
astaps_module(hazards native/src/domain/hazards.cpp)
target_link_libraries(astaps_hazards PUBLIC io::xiaohua::scenes)
astaps_module(trials native/src/domain/trials.cpp)
target_link_libraries(astaps_trials PUBLIC io::xiaohua::combat io::xiaohua::economy)
astaps_module(objectives native/src/domain/objectives.cpp)
target_link_libraries(astaps_objectives PUBLIC io::xiaohua::world io::xiaohua::signals)
astaps_module(devices native/src/domain/devices.cpp)
target_link_libraries(astaps_devices PUBLIC io::xiaohua::scenes io::xiaohua::economy)
astaps_module(bargains native/src/domain/bargains.cpp)
target_link_libraries(astaps_bargains PUBLIC io::xiaohua::devices io::xiaohua::economy)
astaps_module(journal native/src/domain/journal.cpp)
target_link_libraries(astaps_journal PUBLIC io::xiaohua::economy io::xiaohua::signals)
astaps_module(estates native/src/domain/estates.cpp)
target_link_libraries(astaps_estates PUBLIC io::xiaohua::housing)
astaps_module(reclamation native/src/domain/reclamation.cpp)
target_link_libraries(astaps_reclamation PUBLIC io::xiaohua::gear io::xiaohua::equipment io::xiaohua::economy)
astaps_module(transit native/src/domain/transit.cpp)
target_link_libraries(astaps_transit PUBLIC io::xiaohua::facilities io::xiaohua::devices)
astaps_module(exchange native/src/domain/exchange.cpp)
target_link_libraries(astaps_exchange PUBLIC io::xiaohua::economy)
astaps_module(draws native/src/domain/draws.cpp)
target_link_libraries(astaps_draws PUBLIC io::xiaohua::economy PRIVATE OpenSSL::Crypto)
astaps_module(fireworks native/src/domain/fireworks.cpp)
target_link_libraries(astaps_fireworks PUBLIC io::xiaohua::economy io::xiaohua::signals io::xiaohua::devices)
astaps_module(sculpture native/src/domain/sculpture.cpp)
target_link_libraries(astaps_sculpture PUBLIC io::xiaohua::economy io::xiaohua::signals io::xiaohua::devices io::xiaohua::transit)
astaps_module(advisor native/src/domain/advisor.cpp)
target_link_libraries(astaps_advisor PUBLIC io::xiaohua::combat io::xiaohua::equipment io::xiaohua::training)
astaps_module(gallery native/src/domain/gallery.cpp)
target_link_libraries(astaps_gallery PUBLIC io::xiaohua::draws)
astaps_module(beacons native/src/domain/beacons.cpp)
target_link_libraries(astaps_beacons PUBLIC io::xiaohua::economy io::xiaohua::signals)
astaps_module(players native/src/domain/players.cpp native/src/domain/rules.cpp
    native/src/domain/dungeons.cpp native/src/domain/raid.cpp native/src/domain/rooms.cpp)
target_link_libraries(astaps_players PUBLIC io::xiaohua::storage io::xiaohua::events
    PRIVATE io::xiaohua::world io::xiaohua::economy io::xiaohua::production
            io::xiaohua::equipment io::xiaohua::progression io::xiaohua::profile io::xiaohua::markers
            io::xiaohua::expeditions io::xiaohua::training
            io::xiaohua::navigation
            io::xiaohua::seasons
            io::xiaohua::housing
            io::xiaohua::gear
            io::xiaohua::tower
            io::xiaohua::field io::xiaohua::onboarding
            io::xiaohua::supplies
            io::xiaohua::challenge
            io::xiaohua::civic
            io::xiaohua::presets
            io::xiaohua::facilities
            io::xiaohua::residents
            io::xiaohua::hazards
            io::xiaohua::trials
            io::xiaohua::objectives
            io::xiaohua::devices
            io::xiaohua::bargains
            io::xiaohua::journal
            io::xiaohua::estates
            io::xiaohua::reclamation
            io::xiaohua::transit
            io::xiaohua::exchange
            io::xiaohua::draws
            io::xiaohua::fireworks
            io::xiaohua::sculpture
            io::xiaohua::advisor
            io::xiaohua::gallery
            io::xiaohua::beacons
            io::xiaohua::investigation
            io::xiaohua::combat io::xiaohua::scenes io::xiaohua::stories)
astaps_test(economy)
astaps_test(world)
astaps_test(production)
astaps_suite(compounds io::xiaohua::production)
astaps_test(events)
astaps_test(players Threads::Threads)

astaps_module(cli native/src/cli/options.cpp)
target_link_libraries(astaps_cli PUBLIC io::xiaohua::configuration)
astaps_test(cli)

# The unmodified transport algorithm is compiled as C. All access from C++ is
# via a bounded, strictly local listener with per-request account checks.
add_library(astaps_ikcp STATIC native/third_party/kcp/ikcp.c)
target_include_directories(astaps_ikcp SYSTEM PUBLIC native/third_party/kcp)
if(ASTAPS_SANITIZE AND NOT MSVC)
    target_compile_options(astaps_ikcp PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
endif()
astaps_module(kcp native/src/kcp/local.cpp)
target_link_libraries(astaps_kcp PRIVATE astaps_ikcp Threads::Threads OpenSSL::Crypto)
if(WIN32)
    target_link_libraries(astaps_kcp PRIVATE ws2_32)
endif()
astaps_module(social native/src/social/service.cpp native/src/social/visits.cpp)
target_link_libraries(astaps_social PUBLIC nlohmann_json::nlohmann_json PRIVATE SQLite::SQLite3
    Threads::Threads io::xiaohua::profile io::xiaohua::support io::xiaohua::gallery)

astaps_module(server native/src/server/application.cpp native/src/server/status.cpp native/src/server/routes.cpp)
target_link_libraries(astaps_server PUBLIC io::xiaohua::settings io::xiaohua::protocol io::xiaohua::players)

astaps_module(tables native/src/tables/tables.cpp)
target_link_libraries(astaps_tables PUBLIC nlohmann_json::nlohmann_json PRIVATE LibArchive::LibArchive)
target_link_libraries(astaps_settings PRIVATE io::xiaohua::tables)
astaps_module(migration native/src/migration/migration.cpp native/src/migration/preferences.cpp
    native/src/migration/mail.cpp native/src/migration/progress.cpp)
target_link_libraries(astaps_migration PUBLIC io::xiaohua::storage PRIVATE io::xiaohua::support io::xiaohua::world
    io::xiaohua::equipment io::xiaohua::markers io::xiaohua::profile io::xiaohua::economy)
astaps_module(dispatcher native/src/protocol/dispatcher.cpp native/src/protocol/social.cpp
    native/src/protocol/visits.cpp
    native/src/protocol/navigation.cpp
    native/src/protocol/seasons.cpp
    native/src/protocol/housing.cpp
    native/src/protocol/gear.cpp
    native/src/protocol/tower.cpp
    native/src/protocol/coop.cpp
    native/src/protocol/onboarding.cpp
    native/src/protocol/supplies.cpp
    native/src/protocol/story.cpp
    native/src/protocol/scenarios.cpp
    native/src/protocol/field.cpp
    native/src/protocol/challenge.cpp
    native/src/protocol/civic.cpp
    native/src/protocol/presets.cpp
    native/src/protocol/growth.cpp
    native/src/protocol/facilities.cpp
    native/src/protocol/residents.cpp
    native/src/protocol/abilities.cpp
    native/src/protocol/hazards.cpp
    native/src/protocol/trials.cpp
    native/src/protocol/objectives.cpp
    native/src/protocol/perception.cpp
    native/src/protocol/devices.cpp
    native/src/protocol/bargains.cpp
    native/src/protocol/journal.cpp
    native/src/protocol/resonance.cpp
    native/src/protocol/estates.cpp
    native/src/protocol/reclamation.cpp
    native/src/protocol/transit.cpp
    native/src/protocol/exchange.cpp
    native/src/protocol/draws.cpp
    native/src/protocol/fireworks.cpp
    native/src/protocol/sculpture.cpp
    native/src/protocol/advisor.cpp
    native/src/protocol/gallery.cpp
    native/src/protocol/beacons.cpp
    native/src/protocol/investigation.cpp
    native/src/protocol/connection.cpp native/src/protocol/snapshot.cpp native/src/protocol/areas.cpp
    native/src/protocol/forge.cpp native/src/protocol/roster.cpp native/src/protocol/profile.cpp
    native/src/protocol/markers.cpp native/src/protocol/expeditions.cpp)
target_link_libraries(astaps_dispatcher PUBLIC io::xiaohua::protocol io::xiaohua::players PRIVATE io::xiaohua::social OpenSSL::Crypto)
target_link_libraries(astaps_server PRIVATE io::xiaohua::assets io::xiaohua::dispatcher io::xiaohua::kcp io::xiaohua::social)

astaps_module(client native/src/client/session.cpp native/src/client/play.cpp
    native/src/client/play_scene.cpp native/src/client/play_rooms.cpp native/src/client/play_map.cpp
    native/src/client/play_collect.cpp)
target_sources(astaps_client PRIVATE native/src/client/play_lights.cpp)
target_sources(astaps_client PRIVATE native/src/client/play_advisor.cpp)
target_sources(astaps_client PRIVATE native/src/client/play_gallery.cpp)
target_sources(astaps_client PRIVATE native/src/client/play_beacons.cpp)
target_link_libraries(astaps_client PUBLIC io::xiaohua::protocol
    PRIVATE io::xiaohua::kcp io::xiaohua::support io::xiaohua::transport)
astaps_module(operator native/src/cli/join.cpp native/src/cli/operator.cpp native/src/cli/protocol.cpp)
target_link_libraries(astaps_operator PRIVATE io::xiaohua::client io::xiaohua::assets io::xiaohua::cli io::xiaohua::settings io::xiaohua::players
    io::xiaohua::protocol io::xiaohua::dispatcher io::xiaohua::kcp OpenSSL::Crypto)

add_executable(astaps native/src/cli/main.cpp)
target_compile_definitions(astaps PRIVATE ASTAPS_VERSION="${PROJECT_VERSION}")
target_link_libraries(astaps PRIVATE io::xiaohua::cli io::xiaohua::operator io::xiaohua::server
    io::xiaohua::tables io::xiaohua::migration)
if(MINGW)
    target_link_options(astaps PRIVATE -municode)
endif()
astaps_target(astaps)
install(TARGETS astaps RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES native/third_party/kcp/LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/io.xiaohua.astaps
    RENAME LICENSE.kcp)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/io.xiaohua.astaps)
install(DIRECTORY native/examples/ DESTINATION ${CMAKE_INSTALL_DATADIR}/io.xiaohua.astaps/examples)

astaps_test(tables LibArchive::LibArchive)
astaps_test(migration)
astaps_test(dispatcher Threads::Threads)
astaps_suite(connection io::xiaohua::dispatcher SQLite::SQLite3 Threads::Threads)
astaps_suite(play_scene io::xiaohua::client)
astaps_suite(bundle_packets io::xiaohua::dispatcher OpenSSL::Crypto)
astaps_suite(rooms io::xiaohua::players io::xiaohua::social SQLite::SQLite3 Threads::Threads)
astaps_suite(onboarding io::xiaohua::players)
astaps_suite(onboarding_packets io::xiaohua::dispatcher)
astaps_test(supplies)
astaps_suite(supplies_packets io::xiaohua::dispatcher)
astaps_suite(story_packets io::xiaohua::dispatcher)
astaps_suite(scenarios io::xiaohua::players)
astaps_suite(scenario_packets io::xiaohua::dispatcher)
astaps_suite(dungeon_stages io::xiaohua::players Threads::Threads)
astaps_suite(room_exclusion io::xiaohua::players Threads::Threads SQLite::SQLite3)
astaps_suite(tactics io::xiaohua::players)
astaps_suite(field io::xiaohua::players)
astaps_suite(field_packets io::xiaohua::dispatcher OpenSSL::Crypto)
astaps_test(challenge)
astaps_suite(challenge_packets io::xiaohua::dispatcher)
astaps_test(civic)
astaps_suite(civic_packets io::xiaohua::dispatcher)
astaps_suite(presets_packets io::xiaohua::dispatcher)
astaps_suite(presets io::xiaohua::presets io::xiaohua::gear io::xiaohua::combat)
astaps_suite(growth io::xiaohua::players)
astaps_suite(growth_packets io::xiaohua::dispatcher)
astaps_suite(facilities_packets io::xiaohua::dispatcher)
astaps_suite(facilities io::xiaohua::facilities io::xiaohua::housing)
astaps_suite(residents io::xiaohua::residents io::xiaohua::housing)
astaps_suite(residents_packets io::xiaohua::dispatcher)
astaps_suite(abilities_packets io::xiaohua::dispatcher OpenSSL::Crypto)
astaps_suite(hazards io::xiaohua::hazards io::xiaohua::world)
astaps_suite(hazards_packets io::xiaohua::dispatcher)
astaps_suite(trials io::xiaohua::trials)
astaps_suite(trials_packets io::xiaohua::dispatcher)
astaps_suite(objectives io::xiaohua::players)
astaps_suite(objectives_packets io::xiaohua::dispatcher)
astaps_suite(perception_packets io::xiaohua::dispatcher)
astaps_suite(devices io::xiaohua::devices io::xiaohua::navigation)
astaps_suite(devices_packets io::xiaohua::dispatcher)
astaps_suite(bargains io::xiaohua::bargains)
astaps_suite(bargains_packets io::xiaohua::dispatcher)
astaps_suite(journal io::xiaohua::journal)
astaps_suite(journal_packets io::xiaohua::dispatcher)
astaps_suite(resonance io::xiaohua::players)
astaps_suite(resonance_packets io::xiaohua::dispatcher)
astaps_suite(estates io::xiaohua::estates)
astaps_suite(estates_packets io::xiaohua::dispatcher)
astaps_suite(reclamation io::xiaohua::reclamation)
astaps_suite(reclamation_packets io::xiaohua::dispatcher)
astaps_suite(transit io::xiaohua::transit io::xiaohua::players)
astaps_suite(transit_packets io::xiaohua::dispatcher)
astaps_suite(transit_story io::xiaohua::players)
astaps_suite(exchange io::xiaohua::exchange)
astaps_suite(exchange_packets io::xiaohua::dispatcher)
astaps_suite(draws io::xiaohua::draws)
astaps_suite(draws_packets io::xiaohua::dispatcher Threads::Threads)
astaps_suite(fireworks io::xiaohua::fireworks)
astaps_suite(fireworks_packets io::xiaohua::dispatcher)
astaps_suite(sculpture io::xiaohua::sculpture)
astaps_suite(sculpture_packets io::xiaohua::dispatcher)
astaps_suite(advisor io::xiaohua::advisor)
astaps_suite(advisor_packets io::xiaohua::dispatcher)
astaps_suite(gallery io::xiaohua::gallery)
astaps_suite(gallery_packets io::xiaohua::dispatcher)
astaps_suite(beacons io::xiaohua::beacons)
astaps_suite(beacons_packets io::xiaohua::dispatcher)
astaps_suite(areas io::xiaohua::dispatcher)
astaps_suite(investigation_packets io::xiaohua::dispatcher)
astaps_suite(coop io::xiaohua::dispatcher)
astaps_suite(room_admission io::xiaohua::dispatcher Threads::Threads)
astaps_suite(raid io::xiaohua::players Threads::Threads)
astaps_suite(boss io::xiaohua::players)
astaps_suite(festival io::xiaohua::players)
astaps_suite(coop_points io::xiaohua::players Threads::Threads)
astaps_suite(tower_packets io::xiaohua::dispatcher)
astaps_suite(gear_packets io::xiaohua::dispatcher)
astaps_suite(housing_packets io::xiaohua::dispatcher)
astaps_suite(season_packets io::xiaohua::dispatcher)
astaps_suite(navigation_packets io::xiaohua::dispatcher)

if(BUILD_TESTING)
    find_package(Python3 3.10 COMPONENTS Interpreter REQUIRED)
    add_test(NAME system COMMAND "${Python3_EXECUTABLE}" -B
        "${PROJECT_SOURCE_DIR}/native/tests/system.py" $<TARGET_FILE:astaps>)
    add_test(NAME connect COMMAND "${Python3_EXECUTABLE}" -B
        "${PROJECT_SOURCE_DIR}/native/tests/connect.py" $<TARGET_FILE:astaps>)
    add_test(NAME dungeons COMMAND "${Python3_EXECUTABLE}" -B
        "${PROJECT_SOURCE_DIR}/native/tests/dungeons.py" $<TARGET_FILE:astaps>)
    add_test(NAME join COMMAND "${Python3_EXECUTABLE}" -B
        "${PROJECT_SOURCE_DIR}/native/tests/join.py" $<TARGET_FILE:astaps>)
    add_test(NAME cleanup COMMAND "${Python3_EXECUTABLE}" -B
        "${PROJECT_SOURCE_DIR}/native/tests/cleanup.py" $<TARGET_FILE:astaps>)
    set_tests_properties(join cleanup PROPERTIES TIMEOUT 180)
    add_test(NAME probe COMMAND "${Python3_EXECUTABLE}" -B
        "${PROJECT_SOURCE_DIR}/native/tests/probe.py" $<TARGET_FILE:astaps>)
    add_test(NAME play_rooms COMMAND "${Python3_EXECUTABLE}" -B
        "${PROJECT_SOURCE_DIR}/native/tests/play_rooms.py" $<TARGET_FILE:astaps>)
    set_tests_properties(system connect dungeons PROPERTIES TIMEOUT 180)
    add_test(NAME reconnect COMMAND "${Python3_EXECUTABLE}" -B
        "${PROJECT_SOURCE_DIR}/native/tests/reconnect.py" $<TARGET_FILE:astaps>)
    set_tests_properties(probe play_rooms reconnect PROPERTIES TIMEOUT 300)
    add_test(NAME examples COMMAND "${Python3_EXECUTABLE}" -B
        "${PROJECT_SOURCE_DIR}/native/tests/examples.py" $<TARGET_FILE:astaps>)
    set_tests_properties(examples PROPERTIES TIMEOUT 120)
    add_test(NAME catalog COMMAND "${Python3_EXECUTABLE}" -B
        "${PROJECT_SOURCE_DIR}/native/tests/catalog.py" $<TARGET_FILE:astaps>)
endif()

astaps_test(kcp Threads::Threads)
astaps_test(social io::xiaohua::storage SQLite::SQLite3 Threads::Threads)
astaps_suite(visits io::xiaohua::dispatcher io::xiaohua::social SQLite::SQLite3 Threads::Threads)
astaps_suite(social_packets io::xiaohua::dispatcher io::xiaohua::social SQLite::SQLite3 Threads::Threads)

option(ASTAPS_MONGO_EXPORT "Build the read-only legacy export utility (Linux, libmongoc)" OFF)
if(ASTAPS_MONGO_EXPORT)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        message(FATAL_ERROR "The legacy export tool currently requires Linux")
    endif()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(MONGOC REQUIRED IMPORTED_TARGET libmongoc-1.0)
    add_executable(astaps-mongo-export native/tools/mongo_export.cpp)
    astaps_target(astaps-mongo-export)
    target_link_libraries(astaps-mongo-export PRIVATE io::xiaohua::migration
        io::xiaohua::support PkgConfig::MONGOC)
    install(TARGETS astaps-mongo-export RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

if(BUILD_TESTING AND EXISTS "${PROJECT_SOURCE_DIR}/src/main/java/emu/grasscutter/net/packet/PacketOpcodes.java")
    add_test(NAME handler_coverage COMMAND "${Python3_EXECUTABLE}" -B
        "${PROJECT_SOURCE_DIR}/native/tools/coverage.py" $<TARGET_FILE:astaps>)
    add_test(NAME schema_index COMMAND "${Python3_EXECUTABLE}" -B "${PROJECT_SOURCE_DIR}/native/tests/schema_index.py")
endif()
install(FILES native/README.md DESTINATION ${CMAKE_INSTALL_DATADIR}/io.xiaohua.astaps)
install(DIRECTORY native/docs DESTINATION ${CMAKE_INSTALL_DATADIR}/io.xiaohua.astaps)
if(VCPKG_TARGET_TRIPLET)
    file(GLOB notices "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/*/copyright")
    foreach(notice IN LISTS notices)
        get_filename_component(directory "${notice}" DIRECTORY)
        get_filename_component(package "${directory}" NAME)
        install(FILES "${notice}" DESTINATION "${CMAKE_INSTALL_DATADIR}/licenses/io.xiaohua.astaps/${package}")
    endforeach()
endif()
include(native/cmake/packaging.cmake)
