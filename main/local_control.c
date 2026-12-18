/* USB UART setup console and debounced BOOT button; no network required. */
#include <stdio.h>
#include <inttypes.h>
#include <string.h>
#include "driver/gpio.h"
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "bt_scan.h"
#include "bt_conn.h"
#include "ble_hid.h"
#include "target_store.h"
#include "local_control.h"
#include "ble_scan.h"
#include "trackpad_link.h"
#include "battery_monitor.h"

static const char *TAG = "control";
static QueueHandle_t switch_requests;

bool local_control_request_switch(void)
{
    const uint8_t request = 1;
    return switch_requests && xQueueSend(switch_requests, &request, 0) == pdTRUE;
}

static esp_err_t activate(int slot)
{
    if (slot < 0 || slot > 1) return ESP_ERR_INVALID_ARG;
    bt_conn_pointer_switch_prepare();
    esp_err_t err = ble_hid_switch_slot((uint8_t)slot);
    if (err == ESP_OK) err = target_store_set_active_slot((int8_t)slot);
    if (err == ESP_OK) err = ble_hid_set_active_peer(NULL);
    ESP_LOGI(TAG, "Mac %c (Slot %d): %s", 'A' + slot, slot, esp_err_to_name(err));
    return err;
}

static void status(void)
{
    ble_hid_log_status();
    battery_monitor_log_status();
    bt_conn_status_t upstream;
    bt_conn_get_status(&upstream);
    int8_t slot;
    target_store_get_active_slot(&slot);
    char peer[TARGET_BDA_MAX] = "";
    ble_hid_get_connected_peer(peer, sizeof(peer));
    ESP_LOGI(TAG, "STATUS slot=%d mac=%c downstream=%d peer=%s upstream=%d keyboard=%s name=%s",
             slot, 'A' + slot, ble_hid_is_connected(), peer,
             upstream.state, upstream.bda, upstream.name);
    ESP_LOGI(TAG, "POINTER trackpad=%d rx=%" PRIu32 " tx=%" PRIu32 " moves=%" PRIu32 " clicks=%" PRIu32,
             upstream.is_trackpad, upstream.pointer_rx, upstream.pointer_tx,
             upstream.pointer_moves, upstream.pointer_clicks);
    ESP_LOGI(TAG, "KEYBOARD transport=%u reports=%" PRIu32, upstream.transport, upstream.keyboard_rx);
    trackpad_link_status_t trackpad;
    trackpad_link_snapshot(&trackpad);
    ESP_LOGI(TAG, "POINTER-LINK enabled=%d state=%d bda=%s rx=%" PRIu32 " tx=%" PRIu32
             " moves=%" PRIu32 " clicks=%" PRIu32 " connections=%" PRIu32,
             trackpad.enabled, trackpad.state, trackpad.bda, trackpad.rx, trackpad.tx,
             trackpad.moves, trackpad.clicks, trackpad.connections);
    target_store_snapshot_t snap;
    target_store_snapshot(&snap);
    for (int i = 0; i < 2; i++) {
        ESP_LOGI(TAG, "SLOT %d Mac %c: %s %s", i, 'A' + i,
                 snap.slots[i].bda, snap.slots[i].name);
    }
}

static void command(const char *line)
{
    esp_err_t err = ESP_OK;
    if (strcmp(line, "scan") == 0) err = bt_scan_start();
    else if (strcmp(line, "ble-scan") == 0) {
        bt_scan_stop();
        err = bridge_ble_scan_start();
    }
    else if (strcmp(line, "stop") == 0) err = bt_scan_stop();
    else if (strcmp(line, "status") == 0) status();
    else if (strcmp(line, "battery") == 0) {
        battery_monitor_refresh();
        battery_monitor_log_status();
        ESP_LOGI(TAG, "Battery refresh queued; fresh percentages will be logged asynchronously");
    }
    else if (strcmp(line, "describe") == 0) err = bt_conn_describe();
    else if (strcmp(line, "trackpad-off") == 0) err = trackpad_link_disable();
    else if (strcmp(line, "slot 0") == 0) err = activate(0);
    else if (strcmp(line, "slot 1") == 0) err = activate(1);
    else if (strncmp(line, "trackpad-connect ", 17) == 0)
        err = trackpad_link_connect(line + 17);
    else if (strncmp(line, "pointer-connect-ble ", 20) == 0) {
        char bda[18], extra; unsigned type;
        if (sscanf(line + 20, "%17s %u %c", bda, &type, &extra) != 2 || type > 3)
            err = ESP_ERR_INVALID_ARG;
        else err = trackpad_link_connect_ble(bda, (uint8_t)type);
    }
    else if (strncmp(line, "connect-ble ", 12) == 0) {
        char bda[18], extra;
        unsigned type;
        if (sscanf(line + 12, "%17s %u %c", bda, &type, &extra) != 2 || type > 3)
            err = ESP_ERR_INVALID_ARG;
        else err = bt_conn_connect_ble(bda, (uint8_t)type);
    }
    else if (strncmp(line, "connect ", 8) == 0) err = bt_conn_connect(line + 8);
    else if (strcmp(line, "disconnect") == 0) err = bt_conn_disconnect();
    else if (strcmp(line, "devices") == 0) {
        size_t count = bt_scan_get_device_count();
        for (size_t i = 0; i < count; i++) {
            bt_scan_device_t dev;
            if (bt_scan_get_device(i, &dev) == ESP_OK) {
                ESP_LOGI(TAG, "DEVICE %s %s %s rssi=%d", dev.bda,
                         dev.has_name ? dev.name : "?", dev.minor, dev.rssi);
            }
        }
    } else {
        ESP_LOGI(TAG, "Commands: scan | stop | devices | connect aa:bb:cc:dd:ee:ff | status | battery | slot 0 | slot 1 | disconnect");
    }
    if (err != ESP_OK) ESP_LOGE(TAG, "Command failed: %s", esp_err_to_name(err));
    ESP_LOGI(TAG, "COMMAND DONE");
}

static void control_task(void *arg)
{
    (void)arg;
    char line[96];
    size_t used = 0;
    bool overflow = false;
    int raw = gpio_get_level(GPIO_NUM_0);
    int stable = raw;
    bool armed = false;
    TickType_t changed = xTaskGetTickCount(), pressed = changed;
    for (;;) {
        uint8_t requested;
        if (xQueueReceive(switch_requests, &requested, 0) == pdTRUE) {
            int8_t active;
            target_store_get_active_slot(&active);
            ESP_LOGI(TAG, "Mouse side button requested Mac switch");
            activate(active == 0 ? 1 : 0);
        }
        uint8_t ch;
        if (uart_read_bytes(UART_NUM_0, &ch, 1, pdMS_TO_TICKS(10)) == 1) {
            if (ch == '\n' || ch == '\r') {
                if (used && !overflow) {
                    line[used] = '\0';
                    command(line);
                }
                used = 0;
                overflow = false;
            } else if (ch == 8 || ch == 127) {
                if (used) used--;
            } else if (ch >= 32 && ch <= 126) {
                if (used < sizeof(line) - 1) line[used++] = (char)ch;
                else overflow = true;
            }
        }
        TickType_t now = xTaskGetTickCount();
        int level = gpio_get_level(GPIO_NUM_0);
        if (level != raw) { raw = level; changed = now; }
        if (raw != stable && now - changed >= pdMS_TO_TICKS(40)) {
            stable = raw;
            if (!stable) { pressed = now; armed = true; }
            else if (armed) {
                armed = false;
                if (now - pressed < pdMS_TO_TICKS(1500)) {
                    int8_t active;
                    target_store_get_active_slot(&active);
                    activate(active == 0 ? 1 : 0);
                }
            }
        }
    }
}

esp_err_t local_control_start(void)
{
    switch_requests = xQueueCreate(1, sizeof(uint8_t));
    if (!switch_requests) return ESP_ERR_NO_MEM;
    gpio_config_t config = {
        .pin_bit_mask = 1ULL << GPIO_NUM_0,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&config);
    if (err != ESP_OK) return err;
    err = uart_driver_install(UART_NUM_0, 512, 0, 0, NULL, 0);
    if (err != ESP_OK) return err;
    return xTaskCreate(control_task, "local_control", 8192, NULL, 4, NULL) == pdPASS
           ? ESP_OK : ESP_ERR_NO_MEM;
}
