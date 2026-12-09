idf_component_register(SRCS "gridweaver.cpp" "gridweaver_api.cpp" "network_worker.cpp" "wifi_connection.cpp"
                            "battery.cpp" "gridweaver_view.cpp"
    INCLUDE_DIRS "include"
    PRIV_REQUIRES brookesia_core esp_http_client mbedtls nvs_flash esp_netif esp_event esp_wifi lwip espressif__libsodium espressif__cjson
    WHOLE_ARCHIVE)

# Refresh the compile-time version even for an otherwise empty incremental build.
add_custom_target(gridweaver_build_version)
set_property(SOURCE gridweaver.cpp APPEND PROPERTY OBJECT_DEPENDS gridweaver_build_version)
