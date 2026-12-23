idf_component_register(SRCS "app_main.cpp" "wifi.cpp" "api.cpp" "logs.cpp" "mqtt.cpp" "jiecang_rj12.cpp" "jiecang_jarvis_rj45.cpp" "jiecang_transport.cpp" "jiecang_jcb35n2.cpp" "loctek_transport.cpp" INCLUDE_DIRS "../include" REQUIRES app_update bootloader_support cjson driver esp_event esp_http_server esp_hw_support esp_netif esp_system esp_timer esp_wifi heap mdns mqtt nvs_flash spi_flash ${PANDADESK_CORE_COMPONENT})

if(PANDADESK_PANDACORE AND CONFIG_PANDACORE_CAPTIVE_DNS)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE PANDADESK_USE_CORE_DNS)
endif()

if(PANDADESK_PANDACORE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE PANDADESK_GITHUB_OTA)
endif()
