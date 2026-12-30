idf_component_register(
    SRCS "app_main.cpp" "api.cpp" "mqtt.cpp" "jiecang_rj12.cpp" "jiecang_jarvis_rj45.cpp"
         "jiecang_transport.cpp" "jiecang_jcb35n2.cpp" "loctek_transport.cpp"
    INCLUDE_DIRS "../include"
    REQUIRES cjson driver esp_timer esp_app_format nvs_flash)
