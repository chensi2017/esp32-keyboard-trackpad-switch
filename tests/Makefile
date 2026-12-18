# Modified 2026-12-17 for the dual keyboard/trackpad bridge.
# 主机侧单元测试：用本地 GCC/Clang 编译执行（基于 tests/mocks/ 桩层，不依赖 ESP-IDF 物理环境）
CC      ?= gcc
CFLAGS  ?= -Wall -Wextra -Werror -Wno-missing-braces -I mocks -I ../main

TEST_BINS = \
    battery_monitor_test \
    hid_readiness_test \
    side_switch_test \
    mouse_report_test \
    keyboard_switch_test \
    dual_device_test \
    pointer_switch_test \
    pointer_report_test \
    keyboard_report_test \
    target_store_test \
    http_server_test \
    bt_scan_test \
    bt_conn_test \
    ble_hid_test

all: $(TEST_BINS)

battery_monitor_test: battery_monitor_test.c ../main/battery_monitor.c ../main/battery_monitor.h
	$(CC) $(CFLAGS) battery_monitor_test.c -o $@

hid_readiness_test: hid_readiness_test.c ../main/ble_hid.c ../main/hid_open.c ../main/keyboard_report.c
	$(CC) $(CFLAGS) hid_readiness_test.c ../main/hid_open.c ../main/keyboard_report.c -o $@

side_switch_test: side_switch_test.c ../main/side_switch.c
	$(CC) $(CFLAGS) side_switch_test.c ../main/side_switch.c -o $@

mouse_report_test: mouse_report_test.c ../main/mouse_report.c ../main/pointer_report.c
	$(CC) $(CFLAGS) mouse_report_test.c ../main/mouse_report.c ../main/pointer_report.c -o $@

dual_device_test: dual_device_test.c ../main/trackpad_link.c ../main/pointer_report.c ../main/mouse_report.c ../main/side_switch.c mocks/mock_nvs.c
	$(CC) $(CFLAGS) dual_device_test.c ../main/pointer_report.c ../main/mouse_report.c ../main/side_switch.c mocks/mock_nvs.c -o $@

keyboard_switch_test: keyboard_switch_test.c ../main/bt_conn.c ../main/keyboard_report.c ../main/pointer_report.c mocks/mock_nvs.c mocks/mock_bt_stubs.c
	$(CC) $(CFLAGS) -DDISABLE_BT_CONN_MOCKS keyboard_switch_test.c ../main/keyboard_report.c ../main/pointer_report.c mocks/mock_nvs.c mocks/mock_bt_stubs.c -o $@

pointer_report_test: pointer_report_test.c ../main/pointer_report.c ../main/pointer_report.h
	$(CC) $(CFLAGS) pointer_report_test.c ../main/pointer_report.c -o $@

pointer_switch_test: pointer_switch_test.c ../main/ble_hid.c ../main/keyboard_report.c ../main/hid_open.c ../main/hid_open.h
	$(CC) $(CFLAGS) pointer_switch_test.c ../main/keyboard_report.c ../main/hid_open.c -o $@

keyboard_report_test: keyboard_report_test.c ../main/keyboard_report.c ../main/keyboard_report.h
	$(CC) $(CFLAGS) keyboard_report_test.c ../main/keyboard_report.c -o $@

target_store_test: target_store_test.c ../main/target_store.c ../main/target_store.h mocks/mock_nvs.c mocks/nvs.h
	$(CC) $(CFLAGS) target_store_test.c ../main/target_store.c mocks/mock_nvs.c -o $@

http_server_test: http_server_test.c ../main/http_server.c ../main/target_store.c mocks/mock_http_server.c mocks/mock_bt_stubs.c mocks/mock_nvs.c
	$(CC) $(CFLAGS) http_server_test.c ../main/http_server.c ../main/target_store.c mocks/mock_http_server.c mocks/mock_bt_stubs.c mocks/mock_nvs.c -o $@

bt_scan_test: bt_scan_test.c ../main/bt_scan.c ../main/bt_scan.h
	$(CC) $(CFLAGS) bt_scan_test.c ../main/bt_scan.c -o $@

bt_conn_test: bt_conn_test.c ../main/bt_conn.c ../main/keyboard_report.c ../main/pointer_report.c mocks/mock_nvs.c mocks/mock_bt_stubs.c
	$(CC) $(CFLAGS) -DDISABLE_BT_CONN_MOCKS bt_conn_test.c ../main/bt_conn.c ../main/keyboard_report.c ../main/pointer_report.c mocks/mock_nvs.c mocks/mock_bt_stubs.c -o $@

ble_hid_test: ble_hid_test.c ../main/ble_hid.c ../main/keyboard_report.c ../main/hid_open.c ../main/hid_open.h
	$(CC) $(CFLAGS) ble_hid_test.c ../main/ble_hid.c ../main/keyboard_report.c ../main/hid_open.c -o $@

test: $(TEST_BINS)
	@echo "========================================================="
	@echo " Running All Unit Test Suites"
	@echo "========================================================="
	@./battery_monitor_test
	@./hid_readiness_test
	@./side_switch_test
	@./mouse_report_test
	@./keyboard_report_test
	@./dual_device_test
	@./keyboard_switch_test
	@./pointer_report_test
	@./pointer_switch_test
	@./target_store_test
	@./http_server_test
	@./bt_scan_test
	@./bt_conn_test
	@./ble_hid_test
	@echo "========================================================="
	@echo " ALL $(words $(TEST_BINS)) TEST SUITES PASSED SUCCESSFULLY!"
	@echo "========================================================="

clean:
	rm -f $(TEST_BINS)

.PHONY: all test clean
