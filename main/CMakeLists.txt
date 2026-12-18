# Modified 2026-12-17 for the dual keyboard/trackpad bridge.
idf_component_register(SRCS "keyboard_report.c" "pointer_report.c" "mouse_report.c" "side_switch.c" "hid_open.c" "battery_monitor.c" "trackpad_link.c" "local_control.c" "ble_scan.c" "bt_scan.c" "bt_conn.c" "ble_hid.c" "target_store.c" "main.c"
                    INCLUDE_DIRS "."
                    REQUIRES bt esp_hid esp_event nvs_flash esp_driver_gpio esp_driver_uart)
