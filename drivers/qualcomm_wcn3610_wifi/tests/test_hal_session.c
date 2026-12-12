#include "wcnss_hal.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static int sends;
static int receives;
static unsigned reply_status;
int wcnss_smd_send(struct wcnss_smd *channel, const uint8_t *packet, size_t length)
{
    assert(channel->opened && length == 28 && packet[4] == 28);
    return ++sends == 1 ? SMD_AGAIN : SMD_OK;
}
int wcnss_smd_receive(struct wcnss_smd *channel, uint8_t *packet,
                      size_t capacity, size_t *written)
{
    assert(channel->opened && capacity >= 144);
    memset(packet, 0, 144);
    if (++receives == 1) {
        packet[0] = 233;
        packet[4] = 132;
        *written = 132;
        return SMD_OK;
    }
    packet[0] = 1;
    packet[4] = 144;
    packet[8] = (uint8_t)reply_status;
    packet[10] = 8;
    *written = 144;
    return SMD_OK;
}
int main(void)
{
    struct wcnss_smd channel = { .size = 4096, .opened = 1 };
    uint8_t cfg[16];
    const uint8_t mac[6] = { 2, 1, 2, 3, 4, 5 };
    assert(wcnss_hal_cfg_tlv(cfg, sizeof(cfg), 0, mac, sizeof(mac)) == 16);
    assert(cfg[2] == 6 && cfg[4] == 2 && cfg[14] == 0 && cfg[15] == 0);
    assert(wcnss_hal_cfg_u32(cfg, sizeof(cfg), 9, 0x12345678) == 12);
    assert(cfg[0] == 9 && cfg[2] == 4 && cfg[4] == 0 && cfg[8] == 0x78 && cfg[11] == 0x12);
    for (reply_status = 0; reply_status < 2; ++reply_status) {
        struct wcnss_hal_session session = {0};
        sends = 0;
        receives = 0;
        assert(wcnss_hal_prepare_start(&session, &channel, cfg, 12) == SMD_OK);
        assert(wcnss_hal_poll_start(&session) == SMD_AGAIN);
        assert(wcnss_hal_poll_start(&session) == SMD_AGAIN);
        assert(wcnss_hal_poll_start(&session) == SMD_AGAIN);
        int expected = reply_status ? SMD_UNSUPPORTED : SMD_OK;
        assert(wcnss_hal_poll_start(&session) == expected);
        assert(wcnss_hal_poll_start(&session) == expected);
    }
    uint8_t scan[53] = {0};
    uint32_t status;
    assert(wcnss_hal_scan_request(scan, sizeof(scan), WCNSS_HAL_SCAN_INIT, 0) == 48);
    assert(scan[0] == 4 && scan[4] == 48 && scan[8] == 2);
    assert(wcnss_hal_scan_request(scan, sizeof(scan), WCNSS_HAL_SCAN_CHANNEL, 6) == 9);
    assert(scan[0] == 6 && scan[8] == 6);
    assert(wcnss_hal_scan_request(scan, sizeof(scan), WCNSS_HAL_SCAN_FINISH, 6) == 53);
    assert(scan[0] == 10 && scan[4] == 53 && scan[12] == 6);
    memset(scan, 0, sizeof(scan));
    scan[0] = 7; scan[4] = 21; scan[8] = 2;
    assert(wcnss_hal_scan_response(scan, 21, WCNSS_HAL_SCAN_CHANNEL, &status) == SMD_OK && status == 2);
    assert(wcnss_hal_scan_response(scan, 20, WCNSS_HAL_SCAN_CHANNEL, &status) == SMD_BAD);
    puts("PASS WLAN_CTRL startup, retry, reply and firmware-error handling");
}
