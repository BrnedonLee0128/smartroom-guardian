# SmartRoom Guardian - ESP32-C3 + ESP RainMaker
# Build: export RMAKER_PATH=/path/to/esp-rainmaker  (cloned with --recursive)
#        idf.py set-target esp32c3 && idf.py build flash monitor
cmake_minimum_required(VERSION 3.16)

if(DEFINED ENV{RMAKER_PATH})
    set(RMAKER_PATH $ENV{RMAKER_PATH})
else()
    # Fallback: project placed inside esp-rainmaker/examples/
    set(RMAKER_PATH ${CMAKE_CURRENT_LIST_DIR}/../..)
endif()

# app_network (Wi-Fi + provisioning), app_insights (ESP Insights glue)
# Listed individually: the whole common/ dir pulls in rmaker_matter_controller -> esp_matter,
# which needs the 'json' component removed in ESP-IDF 6.x
set(EXTRA_COMPONENT_DIRS
    ${RMAKER_PATH}/examples/common/rmaker_app_network
    ${RMAKER_PATH}/examples/common/rmaker_app_insights
)

set(PROJECT_VER "1.0.2")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(smartroom_guardian)
