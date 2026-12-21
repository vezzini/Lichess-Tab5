cmake_minimum_required(VERSION 3.16)
project(lichess_tab5_sim C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

find_package(SDL2 REQUIRED)
find_package(CURL REQUIRED)

# LVGL pinned to the same version the firmware uses (firmware/main/idf_component.yml).
include(FetchContent)
set(LV_CONF_PATH ${CMAKE_CURRENT_SOURCE_DIR}/lv_conf.h CACHE STRING "" FORCE)
set(CONFIG_LV_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(CONFIG_LV_BUILD_DEMOS OFF CACHE BOOL "" FORCE)
FetchContent_Declare(lvgl
    GIT_REPOSITORY https://github.com/lvgl/lvgl.git
    GIT_TAG v9.2.2
    GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(lvgl)
target_include_directories(lvgl PUBLIC ${SDL2_INCLUDE_DIRS})
target_link_libraries(lvgl PUBLIC ${SDL2_LIBRARIES})

set(SHARED ${CMAKE_CURRENT_SOURCE_DIR}/../src)

# cJSON for the lichess client; the firmware uses ESP-IDF's json component (cJSON too).
FetchContent_Declare(cjson
    GIT_REPOSITORY https://github.com/DaveGamble/cJSON.git
    GIT_TAG v1.7.18
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR do-not-build)   # only fetch: cJSON.c is compiled below
FetchContent_MakeAvailable(cjson)
add_library(cjson STATIC ${cjson_SOURCE_DIR}/cJSON.c)
target_include_directories(cjson PUBLIC ${cjson_SOURCE_DIR})

# Chess rules (C API over the vendored chess-library header), shared with the firmware.
add_library(chess_core STATIC ${SHARED}/chess_core/chess_core.cpp)
target_include_directories(chess_core PUBLIC ${SHARED})
target_compile_options(chess_core PRIVATE -Wall -Wextra)

# Board UI (LVGL + chess_core), shared with the firmware.
file(GLOB PIECE_IMAGES ${SHARED}/board_view/pieces/*.c)
add_library(board_view STATIC ${SHARED}/board_view/board_view.c ${PIECE_IMAGES})
target_include_directories(board_view PUBLIC ${SHARED})
target_compile_definitions(board_view PRIVATE LV_LVGL_H_INCLUDE_SIMPLE)
target_compile_options(board_view PRIVATE -Wall -Wextra)
target_link_libraries(board_view PUBLIC chess_core lvgl)

# Saved games (PGN files) over the storage HAL; the sim's HAL keeps files in a directory.
add_library(hal_storage_sim STATIC hal_storage_sim.c)
target_include_directories(hal_storage_sim PUBLIC ${SHARED})
target_compile_options(hal_storage_sim PRIVATE -Wall -Wextra)
add_library(game_store STATIC ${SHARED}/games/game_store.c)
target_include_directories(game_store PUBLIC ${SHARED})
target_compile_options(game_store PRIVATE -Wall -Wextra)
target_link_libraries(game_store PUBLIC chess_core hal_storage_sim)

# Engines (stockfish.online over the HTTP HAL, a random mover) and the background
# job that runs them. The sim's HTTP HAL is libcurl.
add_library(hal_http_sim STATIC hal_http_curl.c ${SHARED}/net/line_buffer.c)
target_include_directories(hal_http_sim PUBLIC ${SHARED})
target_link_libraries(hal_http_sim PUBLIC CURL::libcurl)
add_library(engine STATIC ${SHARED}/engine/engine.c ${SHARED}/engine/engine_job.c
                           ${SHARED}/engine/engine_eval.c)
target_include_directories(engine PUBLIC ${SHARED})
target_compile_options(engine PRIVATE -Wall -Wextra)
target_link_libraries(engine PUBLIC chess_core hal_http_sim pthread)

# lichess.org API client over the HTTP HAL. The library leaves the HAL open:
# the app links the libcurl one, the tests a fake (tests/fake_http.c).
add_library(lichess STATIC ${SHARED}/lichess/lichess.c ${SHARED}/lichess/lichess_game.c
                           ${SHARED}/lichess/lichess_session.c ${SHARED}/lichess/lichess_events.c
                           ${SHARED}/lichess/lichess_seek.c
                           ${SHARED}/lichess/lichess_challenge.c ${SHARED}/lichess/lichess_puzzle.c
                           ${SHARED}/lichess/lichess_tv.c ${SHARED}/lichess/lichess_eval.c)
target_include_directories(lichess PUBLIC ${SHARED})
target_compile_options(lichess PRIVATE -Wall -Wextra)
target_link_libraries(lichess PUBLIC cjson chess_core pthread)

# Wi-Fi stubs, randomness and the setup page's web server (localhost only).
add_library(hal_platform_sim STATIC hal_platform_sim.c hal_web_sim.c)
target_include_directories(hal_platform_sim PUBLIC ${SHARED})
target_compile_options(hal_platform_sim PRIVATE -Wall -Wextra)
# The version, as the firmware has it (ESP-IDF reads firmware/version.txt).
file(STRINGS ${CMAKE_CURRENT_SOURCE_DIR}/../firmware/version.txt APP_VERSION LIMIT_COUNT 1)
target_compile_definitions(hal_platform_sim PRIVATE APP_VERSION="${APP_VERSION}")
target_link_libraries(hal_platform_sim PUBLIC pthread)

# Setting the lichess token from a browser.
add_library(setup STATIC ${SHARED}/setup/token_setup.c ${SHARED}/setup/wifi_setup.c)
target_include_directories(setup PUBLIC ${SHARED})
target_compile_options(setup PRIVATE -Wall -Wextra)
target_link_libraries(setup PUBLIC lichess hal_storage_sim hal_platform_sim pthread)

# Sound effects (made in code); the sim's audio HAL only counts them.
add_library(sound STATIC ${SHARED}/audio/sound_synth.c hal_audio_sim.c)
target_include_directories(sound PUBLIC ${SHARED} ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(sound PRIVATE -Wall -Wextra)
target_link_libraries(sound PUBLIC m)
# Firmware updates from GitHub releases, over the HTTP and OTA HALs.
add_library(update STATIC ${SHARED}/update/update.c)
target_include_directories(update PUBLIC ${SHARED})
target_compile_options(update PRIVATE -Wall -Wextra)
target_link_libraries(update PUBLIC cjson pthread)
add_executable(update_test ${CMAKE_CURRENT_SOURCE_DIR}/../tests/update_test.c
                           ${CMAKE_CURRENT_SOURCE_DIR}/../tests/fake_http.c
                           ${SHARED}/net/line_buffer.c)
target_include_directories(update_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../tests)
target_compile_options(update_test PRIVATE -Wall -Wextra)
target_compile_definitions(update_test PRIVATE APP_VERSION="${APP_VERSION}")
target_link_libraries(update_test PRIVATE update hal_platform_sim)
add_test(NAME update COMMAND update_test)

# The screen (board + side panel), shared with the firmware.
add_library(app_ui STATIC ${SHARED}/ui/app_ui.c)
target_include_directories(app_ui PUBLIC ${SHARED} ${SHARED}/ui)
target_compile_definitions(app_ui PRIVATE LV_LVGL_H_INCLUDE_SIMPLE)
target_compile_options(app_ui PRIVATE -Wall -Wextra)
target_link_libraries(app_ui PUBLIC board_view game_store engine lichess setup sound update chess_core lvgl)

add_executable(lichess_tab5_sim
    main.c
    hal_display_sdl.c
    ${SHARED}/net/net_check.c
)
target_include_directories(lichess_tab5_sim PRIVATE ${SHARED} ${SHARED}/ui)
# Generated LVGL image sources include "lvgl.h" only with this defined.
target_compile_definitions(lichess_tab5_sim PRIVATE LV_LVGL_H_INCLUDE_SIMPLE)
target_link_libraries(lichess_tab5_sim PRIVATE app_ui lichess hal_http_sim board_view chess_core lvgl CURL::libcurl m pthread)

# Unit tests for shared code: ctest --test-dir sim/build
enable_testing()
add_executable(chess_core_test ${CMAKE_CURRENT_SOURCE_DIR}/../tests/chess_core_test.c)
target_compile_options(chess_core_test PRIVATE -Wall -Wextra)
target_link_libraries(chess_core_test PRIVATE chess_core)
add_test(NAME chess_core COMMAND chess_core_test)

add_executable(board_view_test ${CMAKE_CURRENT_SOURCE_DIR}/../tests/board_view_test.c)
target_compile_options(board_view_test PRIVATE -Wall -Wextra)
target_link_libraries(board_view_test PRIVATE board_view lvgl m pthread)
add_test(NAME board_view COMMAND board_view_test)
add_executable(sound_test ${CMAKE_CURRENT_SOURCE_DIR}/../tests/sound_test.c)
target_compile_options(sound_test PRIVATE -Wall -Wextra)
target_link_libraries(sound_test PRIVATE sound)
add_test(NAME sound COMMAND sound_test)
add_library(battery STATIC ${SHARED}/power/battery.c)
target_include_directories(battery PUBLIC ${SHARED})
target_compile_options(battery PRIVATE -Wall -Wextra)
add_executable(battery_test ${CMAKE_CURRENT_SOURCE_DIR}/../tests/battery_test.c)
target_compile_options(battery_test PRIVATE -Wall -Wextra)
target_link_libraries(battery_test PRIVATE battery)
add_test(NAME battery COMMAND battery_test)

# The lichess games run against the scripted HTTP layer (it replaces libcurl's).
add_executable(app_ui_test ${CMAKE_CURRENT_SOURCE_DIR}/../tests/app_ui_test.c
                           ${CMAKE_CURRENT_SOURCE_DIR}/../tests/fake_http.c
                           ${SHARED}/net/line_buffer.c)
target_include_directories(app_ui_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../tests ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(app_ui_test PRIVATE -Wall -Wextra)
target_link_libraries(app_ui_test PRIVATE app_ui lvgl m pthread)
add_test(NAME app_ui COMMAND app_ui_test)

add_executable(game_store_test ${CMAKE_CURRENT_SOURCE_DIR}/../tests/game_store_test.c)
target_compile_options(game_store_test PRIVATE -Wall -Wextra)
target_link_libraries(game_store_test PRIVATE game_store)
add_test(NAME game_store COMMAND game_store_test)

add_executable(engine_test ${CMAKE_CURRENT_SOURCE_DIR}/../tests/engine_test.c)
target_compile_options(engine_test PRIVATE -Wall -Wextra)
target_link_libraries(engine_test PRIVATE engine)
add_test(NAME engine COMMAND engine_test)

add_executable(lichess_test ${CMAKE_CURRENT_SOURCE_DIR}/../tests/lichess_test.c
                            ${CMAKE_CURRENT_SOURCE_DIR}/../tests/fake_http.c
                            ${SHARED}/net/line_buffer.c)
target_include_directories(lichess_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../tests)
target_compile_options(lichess_test PRIVATE -Wall -Wextra)
target_link_libraries(lichess_test PRIVATE lichess)
add_test(NAME lichess COMMAND lichess_test)

add_executable(lichess_game_test ${CMAKE_CURRENT_SOURCE_DIR}/../tests/lichess_game_test.c
                                 ${CMAKE_CURRENT_SOURCE_DIR}/../tests/fake_http.c
                                 ${SHARED}/net/line_buffer.c)
target_include_directories(lichess_game_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../tests)
target_compile_options(lichess_game_test PRIVATE -Wall -Wextra)
target_link_libraries(lichess_game_test PRIVATE lichess)
add_test(NAME lichess_game COMMAND lichess_game_test)

add_executable(lichess_events_test ${CMAKE_CURRENT_SOURCE_DIR}/../tests/lichess_events_test.c
                                   ${CMAKE_CURRENT_SOURCE_DIR}/../tests/fake_http.c
                                   ${SHARED}/net/line_buffer.c)
target_include_directories(lichess_events_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../tests)
target_compile_options(lichess_events_test PRIVATE -Wall -Wextra)
target_link_libraries(lichess_events_test PRIVATE lichess)
add_test(NAME lichess_events COMMAND lichess_events_test)

add_executable(lichess_puzzle_test ${CMAKE_CURRENT_SOURCE_DIR}/../tests/lichess_puzzle_test.c
                                   ${CMAKE_CURRENT_SOURCE_DIR}/../tests/fake_http.c
                                   ${SHARED}/net/line_buffer.c)
target_include_directories(lichess_puzzle_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../tests)
target_compile_options(lichess_puzzle_test PRIVATE -Wall -Wextra)
target_link_libraries(lichess_puzzle_test PRIVATE lichess)
add_test(NAME lichess_puzzle COMMAND lichess_puzzle_test)

add_executable(lichess_tv_test ${CMAKE_CURRENT_SOURCE_DIR}/../tests/lichess_tv_test.c
                               ${CMAKE_CURRENT_SOURCE_DIR}/../tests/fake_http.c
                               ${SHARED}/net/line_buffer.c)
target_include_directories(lichess_tv_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../tests)
target_compile_options(lichess_tv_test PRIVATE -Wall -Wextra)
target_link_libraries(lichess_tv_test PRIVATE lichess)
add_test(NAME lichess_tv COMMAND lichess_tv_test)

# The analysis: lichess's cloud eval, Stockfish behind it, the runner.
add_executable(analysis_test ${CMAKE_CURRENT_SOURCE_DIR}/../tests/analysis_test.c
                             ${CMAKE_CURRENT_SOURCE_DIR}/../tests/fake_http.c
                             ${SHARED}/net/line_buffer.c)
target_include_directories(analysis_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../tests)
target_compile_options(analysis_test PRIVATE -Wall -Wextra)
target_link_libraries(analysis_test PRIVATE lichess engine)
add_test(NAME analysis COMMAND analysis_test)

add_executable(token_setup_test ${CMAKE_CURRENT_SOURCE_DIR}/../tests/token_setup_test.c
                                ${CMAKE_CURRENT_SOURCE_DIR}/../tests/fake_http.c
                                ${SHARED}/net/line_buffer.c)
target_include_directories(token_setup_test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../tests)
target_compile_options(token_setup_test PRIVATE -Wall -Wextra)
target_link_libraries(token_setup_test PRIVATE setup)
add_test(NAME token_setup COMMAND token_setup_test)

add_executable(line_buffer_test ${CMAKE_CURRENT_SOURCE_DIR}/../tests/line_buffer_test.c ${SHARED}/net/line_buffer.c)
target_include_directories(line_buffer_test PRIVATE ${SHARED})
target_compile_options(line_buffer_test PRIVATE -Wall -Wextra)
add_test(NAME line_buffer COMMAND line_buffer_test)
