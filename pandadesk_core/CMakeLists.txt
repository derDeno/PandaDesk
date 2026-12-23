# The firmware mirror carries these sources alongside the 0.9.0 Registry dependency.
set(core "${CMAKE_CURRENT_LIST_DIR}/../../../PandaCore/library")
if(NOT EXISTS "${core}/src/github_ota_http.cpp")
    set(core "${CMAKE_CURRENT_LIST_DIR}/github")
endif()

idf_component_register(SRCS "${core}/src/github_ota.cpp" "${core}/src/github_ota_http.cpp"
    INCLUDE_DIRS "${core}/include/pandacore"
    REQUIRES esp_http_server
    PRIV_REQUIRES app_update esp_http_client esp_netif esp_timer espressif__cjson mbedtls)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_17)
