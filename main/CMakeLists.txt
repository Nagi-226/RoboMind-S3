# RoboMind-S3 Main Component

file(READ "${CMAKE_CURRENT_LIST_DIR}/../../PPM/profiles/fatigue_lite.json" PPM_PROFILE_JSON)
configure_file(
    "${CMAKE_CURRENT_LIST_DIR}/ppm_profile.h.in"
    "${CMAKE_CURRENT_BINARY_DIR}/ppm_profile_generated.h"
    @ONLY)

set(ROBOMIND_SDK_REQUIRES)
if(IDF_VERSION_MAJOR GREATER_EQUAL 6)
    list(APPEND ROBOMIND_SDK_REQUIRES driver esp_driver_gpio esp_driver_i2c esp_driver_spi esp_driver_uart esp_driver_i2s esp_driver_sdmmc esp_driver_sdspi)
else()
    list(APPEND ROBOMIND_SDK_REQUIRES driver json)
endif()

idf_component_register(
    SRCS
        "main.cpp"
        "ppm_producer.cpp"
        "wire_codec.cpp"
        "terminal_tcp.cpp"
        "wifi_manager.cpp"
        "chat_engine.cpp"
        "display_driver.cpp"
        "chat_ui.cpp"
        "device_ui.cpp"
        "whale_display.cpp"
        "terminal_protocol.cpp"
        "fonts/robomind_cjk_16.c"
        "fonts/robomind_ui_12.c"
        "audio_io.cpp"
        "camera_driver.cpp"
        "camera_budget.cpp"
        "resource_gate.cpp"
        "sd_card.cpp"
        "system_monitor.cpp"
        "board_status.cpp"
        "board_status_json.cpp"
    INCLUDE_DIRS
        "."
        "${CMAKE_CURRENT_BINARY_DIR}"
    REQUIRES
        nvs_flash
        esp_wifi
        esp_netif
        esp_http_client
        esp_lcd
        lvgl
        ${ROBOMIND_SDK_REQUIRES}
        ppm
        esp32-camera
        esp_partition
        mbedtls
    PRIV_REQUIRES
        esp_timer
        fatfs
        sdmmc
)

target_include_directories(${COMPONENT_LIB} PRIVATE
    "${CMAKE_CURRENT_LIST_DIR}/../../PPM/src/core"
    "${CMAKE_CURRENT_LIST_DIR}/../../PPM/src/backend")

# User-selected art is generated locally; a fresh checkout uses a text placeholder.
set(ROBOMIND_WHALE_ASSETS "${CMAKE_CURRENT_LIST_DIR}/../build/private-whale-assets")
if(EXISTS "${ROBOMIND_WHALE_ASSETS}/whale_assets.h")
    target_include_directories(${COMPONENT_LIB} PRIVATE "${ROBOMIND_WHALE_ASSETS}")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ROBOMIND_HAS_WHALE_ART=1)
endif()

set(ROBOMIND_DRAGON_ASSETS "${CMAKE_CURRENT_LIST_DIR}/../build/private-dragon-assets")
if(EXISTS "${ROBOMIND_DRAGON_ASSETS}/dragon_assets.h")
    target_include_directories(${COMPONENT_LIB} PRIVATE "${ROBOMIND_DRAGON_ASSETS}")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ROBOMIND_HAS_DRAGON_ART=1)
endif()

set(ROBOMIND_CLAUDE_ASSETS "${CMAKE_CURRENT_LIST_DIR}/../build/private-claude-assets")
if(EXISTS "${ROBOMIND_CLAUDE_ASSETS}/claude_assets.h")
    target_include_directories(${COMPONENT_LIB} PRIVATE "${ROBOMIND_CLAUDE_ASSETS}")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ROBOMIND_HAS_CLAUDE_ART=1)
endif()

set(ROBOMIND_NAGI_ASSETS "${CMAKE_CURRENT_LIST_DIR}/../build/private-nagi-assets")
if(EXISTS "${ROBOMIND_NAGI_ASSETS}/nagi_assets.h")
    target_include_directories(${COMPONENT_LIB} PRIVATE "${ROBOMIND_NAGI_ASSETS}")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ROBOMIND_HAS_NAGI_ART=1)
endif()
