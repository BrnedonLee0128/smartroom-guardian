# No REQUIRES list: the main component links every available component
# (esp_rainmaker, app_network/app_wifi, app_insights, esp_insights, drivers).
idf_component_register(
    SRC_DIRS     "." "drivers" "cloud" "tasks"
    INCLUDE_DIRS "." "drivers" "cloud" "tasks"
)

# snprintf into fixed OLED rows truncates on purpose
target_compile_options(${COMPONENT_LIB} PRIVATE -Wno-format-truncation)
