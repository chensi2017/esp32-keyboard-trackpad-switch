idf_component_register(SRCS "keyboard_report.c" "http_server.c" "bt_scan.c" "bt_conn.c" "ble_hid.c" "target_store.c" "main.c"
                    INCLUDE_DIRS "."
                    REQUIRES bt esp_hid esp_http_server esp_wifi esp_netif esp_event nvs_flash)
