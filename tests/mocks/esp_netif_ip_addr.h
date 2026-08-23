#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t addr;
} esp_ip4_addr_t;

typedef struct {
    esp_ip4_addr_t ip;
    esp_ip4_addr_t netmask;
    esp_ip4_addr_t gw;
} esp_netif_ip_info_t;

typedef struct {
    esp_netif_ip_info_t ip_info;
} ip_event_got_ip_t;

#define IPSTR "%d.%d.%d.%d"
#define IP2STR(ipaddr) ((uint8_t*)&(ipaddr)->addr)[0], \
                       ((uint8_t*)&(ipaddr)->addr)[1], \
                       ((uint8_t*)&(ipaddr)->addr)[2], \
                       ((uint8_t*)&(ipaddr)->addr)[3]

#ifdef __cplusplus
}
#endif
