idf_component_register(SRCS "BatteryEstimator.cpp" "PowerMonitor.cpp"
                       INCLUDE_DIRS "include"
                       REQUIRES board_config driver esp_common freertos nvs_flash)
