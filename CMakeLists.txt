cmake_minimum_required(VERSION 3.16)

option(PANDADESK_PANDACORE "Use PandaCore from the ESP Component Registry" OFF)
if(PANDADESK_PANDACORE)
    list(APPEND EXTRA_COMPONENT_DIRS "${CMAKE_CURRENT_LIST_DIR}/pandadesk_core")
    set(PANDADESK_CORE_COMPONENT pandadesk_core)
    set(SDKCONFIG_DEFAULTS "sdkconfig.defaults;pandacore.defaults")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
if(NOT PANDADESK_PANDACORE)
    idf_build_set_property(DEPENDENCIES_LOCK "${CMAKE_CURRENT_LIST_DIR}/dependencies.legacy.lock")
endif()
project(pandadesk_v2)
