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

add_executable(lichess_tab5_sim
    main.c
    hal_display_sdl.c
    hal_platform_sim.c
    hal_http_curl.c
    ${SHARED}/ui/app_ui.c
    ${SHARED}/net/net_check.c
)
target_include_directories(lichess_tab5_sim PRIVATE ${SHARED} ${SHARED}/ui)
target_link_libraries(lichess_tab5_sim PRIVATE lvgl CURL::libcurl m pthread)
