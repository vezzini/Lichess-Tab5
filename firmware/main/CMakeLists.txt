# Shared, platform-independent code lives in ../../src (see plan 3a).
set(SHARED ${CMAKE_CURRENT_LIST_DIR}/../../src)
file(GLOB PIECE_IMAGES ${SHARED}/board_view/pieces/*.c)

idf_component_register(
    SRCS
        "main.c"
        "hal_display_esp.c"
        "hal_platform_esp.c"
        "hal_http_esp.c"
        "hal_storage_esp.c"
        "hal_web_esp.c"
        "hal_audio_esp.c"
        "hal_power_esp.c"
        "crash_log_esp.c"
        "hal_ota_esp.c"
        "${SHARED}/update/update.c"
        "${SHARED}/power/battery.c"
        "${SHARED}/audio/sound_synth.c"
        "${SHARED}/ui/app_ui.c"
        "${SHARED}/net/net_check.c"
        "${SHARED}/net/line_buffer.c"
        "${SHARED}/chess_core/chess_core.cpp"
        "${SHARED}/board_view/board_view.c"
        "${SHARED}/games/game_store.c"
        "${SHARED}/engine/engine.c"
        "${SHARED}/engine/engine_job.c"
        "${SHARED}/engine/engine_eval.c"
        "${SHARED}/lichess/lichess.c"
        "${SHARED}/lichess/lichess_game.c"
        "${SHARED}/lichess/lichess_session.c"
        "${SHARED}/lichess/lichess_events.c"
        "${SHARED}/lichess/lichess_seek.c"
        "${SHARED}/lichess/lichess_challenge.c"
        "${SHARED}/lichess/lichess_puzzle.c"
        "${SHARED}/lichess/lichess_tv.c"
        "${SHARED}/lichess/lichess_eval.c"
        "${SHARED}/setup/token_setup.c"
        "${SHARED}/setup/wifi_setup.c"
        ${PIECE_IMAGES}
    INCLUDE_DIRS "." "${SHARED}" "${SHARED}/ui"
)

# Generated LVGL image sources (src/board_view/pieces) include "lvgl.h" only with this defined.
target_compile_definitions(${COMPONENT_LIB} PRIVATE LV_LVGL_H_INCLUDE_SIMPLE)

# crash_log_esp.c notes a panic before the usual handler prints it and restarts.
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=esp_panic_handler")
