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

# Chess rules (C API over the vendored chess-library header), shared with the firmware.
add_library(chess_core STATIC ${SHARED}/chess_core/chess_core.cpp)
target_include_directories(chess_core PUBLIC ${SHARED})
target_compile_options(chess_core PRIVATE -Wall -Wextra)

file(GLOB PIECE_IMAGES ${SHARED}/board_view/pieces/*.c)

add_executable(lichess_tab5_sim
    main.c
    hal_display_sdl.c
    hal_platform_sim.c
    hal_http_curl.c
    ${SHARED}/ui/app_ui.c
    ${SHARED}/net/net_check.c
    ${PIECE_IMAGES}
)
target_include_directories(lichess_tab5_sim PRIVATE ${SHARED} ${SHARED}/ui)
# Generated LVGL image sources include "lvgl.h" only with this defined.
target_compile_definitions(lichess_tab5_sim PRIVATE LV_LVGL_H_INCLUDE_SIMPLE)
target_link_libraries(lichess_tab5_sim PRIVATE chess_core lvgl CURL::libcurl m pthread)

# Unit tests for shared code: ctest --test-dir sim/build
enable_testing()
add_executable(chess_core_test ${CMAKE_CURRENT_SOURCE_DIR}/../tests/chess_core_test.c)
target_compile_options(chess_core_test PRIVATE -Wall -Wextra)
target_link_libraries(chess_core_test PRIVATE chess_core)
add_test(NAME chess_core COMMAND chess_core_test)
