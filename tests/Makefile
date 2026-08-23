# 主机侧单元测试：用本地 GCC/Clang 编译执行（基于 tests/mocks/ 桩层，不依赖 ESP-IDF 物理环境）
CC      ?= gcc
CFLAGS  ?= -Wall -Wextra -Werror -I mocks -I ../main

TEST_BINS = \
    keyboard_report_test \
    target_store_test \
    http_server_test \
    bt_scan_test \
    bt_conn_test \
    ble_hid_test

all: $(TEST_BINS)

keyboard_report_test: keyboard_report_test.c ../main/keyboard_report.c ../main/keyboard_report.h
	$(CC) $(CFLAGS) keyboard_report_test.c ../main/keyboard_report.c -o $@

target_store_test: target_store_test.c ../main/target_store.c ../main/target_store.h mocks/mock_nvs.c mocks/nvs.h
	$(CC) $(CFLAGS) target_store_test.c ../main/target_store.c mocks/mock_nvs.c -o $@

http_server_test: http_server_test.c ../main/http_server.c ../main/target_store.c mocks/mock_http_server.c mocks/mock_bt_stubs.c mocks/mock_nvs.c
	$(CC) $(CFLAGS) http_server_test.c ../main/http_server.c ../main/target_store.c mocks/mock_http_server.c mocks/mock_bt_stubs.c mocks/mock_nvs.c -o $@

bt_scan_test: bt_scan_test.c ../main/bt_scan.c ../main/bt_scan.h
	$(CC) $(CFLAGS) bt_scan_test.c ../main/bt_scan.c -o $@

bt_conn_test: bt_conn_test.c ../main/bt_conn.c ../main/keyboard_report.c mocks/mock_nvs.c mocks/mock_bt_stubs.c
	$(CC) $(CFLAGS) -DDISABLE_BT_CONN_MOCKS bt_conn_test.c ../main/bt_conn.c ../main/keyboard_report.c mocks/mock_nvs.c mocks/mock_bt_stubs.c -o $@

ble_hid_test: ble_hid_test.c ../main/ble_hid.c ../main/keyboard_report.c
	$(CC) $(CFLAGS) ble_hid_test.c ../main/ble_hid.c ../main/keyboard_report.c -o $@

test: $(TEST_BINS)
	@echo "========================================================="
	@echo " Running All Unit Test Suites"
	@echo "========================================================="
	@./keyboard_report_test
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
