# Shared, platform-independent code lives in ../../src (see plan 3a).
set(SHARED ${CMAKE_CURRENT_LIST_DIR}/../../src)

idf_component_register(
    SRCS
        "main.c"
        "hal_display_esp.c"
        "hal_platform_esp.c"
        "hal_http_esp.c"
        "${SHARED}/ui/app_ui.c"
        "${SHARED}/net/net_check.c"
        "${SHARED}/chess_core/chess_core.cpp"
    INCLUDE_DIRS "." "${SHARED}" "${SHARED}/ui"
)
