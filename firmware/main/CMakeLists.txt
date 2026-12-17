# Shared, platform-independent code lives in ../../src (see plan 3a).
set(SHARED ${CMAKE_CURRENT_LIST_DIR}/../../src)

idf_component_register(
    SRCS
        "main.c"
        "hal_display_esp.c"
        "${SHARED}/ui/app_ui.c"
    INCLUDE_DIRS "." "${SHARED}" "${SHARED}/ui"
)
