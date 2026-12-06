cmake_minimum_required(VERSION 3.16.0)

list(APPEND EXTRA_COMPONENT_DIRS $ENV{IDF_PATH}/examples/common_components/protocol_examples_common components/esp-tflite-micro components/esp-protocols/components/mdns)

ADD_CUSTOM_COMMAND(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/version.cpp
           ${CMAKE_CURRENT_BINARY_DIR}/_version.cpp
    COMMAND ${CMAKE_COMMAND} -P
            ${CMAKE_CURRENT_SOURCE_DIR}/version.cmake)

if(EXISTS "${SDKCONFIG}.defaults")
    if(EXISTS "sdkconfig.defaults")
        # kconfgen lets later files override earlier ones, so the environment specific
        # file has to come last to actually override sdkconfig.defaults (as documented
        # in platformio.ini). With the reverse order, every option set in both files
        # silently kept the sdkconfig.defaults value (e.g. SPIRAM_SPEED for the himem
        # and fast environments).
        set(SDKCONFIG_DEFAULTS "sdkconfig.defaults;${SDKCONFIG}.defaults")
        message(STATUS "-- Using defaults: ${SDKCONFIG_DEFAULTS}")
    else()
        set(SDKCONFIG_DEFAULTS "${SDKCONFIG}.defaults")
    endif()
    message(STATUS "-- Using defaults: ${SDKCONFIG_DEFAULTS}")
endif()

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(AI-on-the-edge)
