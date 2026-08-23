#pragma once

/*
 * bt_scan.h - 经典蓝牙设备发现模块的头文件（公共接口）
 *
 * 这个模块把"扫描发现经典蓝牙设备"这件事封装好了，别的代码文件只需要：
 *   1. #include "bt_scan.h"
 *   2. 写一个回调函数，处理发现到的设备
 *   3. 调用 bt_scan_init() 和 bt_scan_start()
 * 就可以收到所有经典蓝牙设备的信息，完全不用关心蓝牙底层细节。
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 蓝牙设备名字的最大长度（经典蓝牙协议规定最多 248 字节） */
#define BT_SCAN_MAX_NAME_LEN 248

/* 最多保存多少个已发现的设备 */
#define BT_SCAN_MAX_DEVICES 32

/*
 * bt_scan_device_t - 一个被发现设备的所有信息
 * 每个字段都配了一个 has_xxx 标志，表示这个信息有没有拿到。
 * 因为有的设备不回广播名字、有的没带 RSSI，所以要用标志位判断，
 * 防止读到空数据。
 */
typedef struct {
    char bda[18];       /* 设备蓝牙地址（MAC），格式 "aa:bb:cc:dd:ee:ff"，18 字节够存 */
    char name[BT_SCAN_MAX_NAME_LEN + 1];   /* 设备名字（字符串，结尾有 \0） */
    bool has_name;      /* 是否拿到了名字 */
    uint32_t cod;       /* Class of Device（设备类别码），蓝牙用它描述设备类型 */
    bool has_cod;       /* 是否拿到了 COD */
    char major[16];     /* 主类别，已翻译成可读字符串，如 "Phone"/"Computer"/"Peripheral" */
    char minor[32];     /* 子类别，如键盘会显示 "Keyboard" */
    char srvc[128];     /* 服务类别，多个用 + 连接，如 "Audio+Telephony" */
    int8_t rssi;        /* 信号强度（dBm），越大信号越好，通常 -40~-90 */
    bool has_rssi;      /* 是否拿到了 RSSI */
    bool is_name_report; /* true 表示这次回调只是"名字补全"通知（见 bt_scan.c），
                            false 表示是一次完整的设备发现 */
} bt_scan_device_t;

/*
 * 回调函数类型：发现设备后，模块会调用你传进来的这个函数，把设备信息交给你处理。
 * 参数 dev 指向一个 bt_scan_device_t，里面装着这个设备的所有信息。
 */
typedef void (*bt_scan_cb_t)(const bt_scan_device_t *dev);

/*
 * 初始化蓝牙发现模块。
 * 参数 cb：你自己写的回调函数，用来接收发现的设备。
 * 返回值：ESP_OK 表示成功。
 * 注意：这个函数会启动蓝牙控制器和 Bluedroid 协议栈，整个系统只能调用一次。
 */
esp_err_t bt_scan_init(bt_scan_cb_t cb);

/*
 * 开始扫描。扫描会自动循环进行（一轮扫完自动开下一轮）。
 * 在 bt_scan_init 之后调用。
 */
esp_err_t bt_scan_start(void);

/*
 * 停止扫描。
 */
esp_err_t bt_scan_stop(void);

/*
 * 清空已保存的设备列表。下一次开始扫描时也会自动清空。
 */
void bt_scan_clear_devices(void);

/*
 * 返回当前保存了多少个设备。
 */
size_t bt_scan_get_device_count(void);

/*
 * 拷贝出当前保存的所有设备。
 * devs 由调用者提供缓冲区；*count 传入缓冲区容量，返回实际拷贝的设备数。
 * 这个函数会加锁，可以从其它任务（比如 HTTP 回调）安全调用。
 */
esp_err_t bt_scan_get_devices(bt_scan_device_t *devs, size_t *count);

/*
 * 取出指定下标的单个设备，避免调用者为了拿一个设备申请整块大缓冲。
 * index 超出范围返回 ESP_ERR_INVALID_ARG。
 */
esp_err_t bt_scan_get_device(size_t index, bt_scan_device_t *out);

#ifdef __cplusplus
}
#endif
