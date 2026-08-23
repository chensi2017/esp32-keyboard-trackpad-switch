#pragma once

/*
 * http_server.h - WiFi + HTTP 控制模块（公共接口）
 *
 * 板子作为站点连接路由器（STA，SSID/密码用 menuconfig 配置），
 * 和电脑在同一个局域网里，然后通过 HTTP API 控制蓝牙扫描与连接：
 *   POST /scan/start    开始扫描（并清空上一次结果）
 *   POST /scan/stop     停止扫描
 *   GET  /devices       返回扫描到的所有设备（JSON 数组）
 *   POST /connect       请求体 {"bda":"aa:bb:cc:dd:ee:ff"}，连这个设备
 *   POST /disconnect    断开当前连接
 *   GET  /status        返回当前状态（经典键盘 + BLE 键盘 + 活动槽位）
 *   GET  /slots         列出三个 Mac 槽位 + 当前活动槽
 *   POST /slots/activate  切换活动槽位 {"slot":0..2} 或 {"slot":-1}（不限）
 *   POST /slots/assign  手动绑定 Mac 到槽位 {"slot","name","bda"}
 *   POST /slots/forget  清空槽位 {"slot"}
 *   POST /ble/disconnect 强制断开当前连接的 Mac（空出唯一 BLE 槽位）
 *
 * 用法：在 bt_scan_init() 之后调用 http_server_start()。
 * 连上路由器后日志会打印板子 IP，浏览器访问 http://<板子IP>。
 */

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/*
 * 启动 WiFi（STA 连路由器，menuconfig 里配置 SSID/密码）
 * 并启动 HTTP 服务器，注册上面三个接口。
 * 返回值：ESP_OK 表示成功。
 */
esp_err_t http_server_start(void);

#ifdef __cplusplus
}
#endif
