/* SPDX-License-Identifier: GPL-3.0-only */
#include "wcnss_prima.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "stock_prima_fixtures.h"

static const enum wcnss_prima_profile profile = WCNSS_PRIMA_J250F_1_5_1_2;
static const uint8_t mac[6] = {2,0x4a,0x32,0x35,0x30,1};
static const uint8_t bssid[6] = {2,0xaa,0xbb,0xcc,0xdd,0xee};

static struct wcnss_prima_station station(void)
{
    struct wcnss_prima_station s;
    const uint16_t cck[4] = {2,4,11,22};
    const uint16_t ofdm[8] = {12,18,24,36,48,72,96,108};
    memset(&s, 0, sizeof(s));
    memcpy(s.bssid, bssid, 6); memcpy(s.mac, mac, 6);
    s.association_id = 0x123; s.listen_interval = 10;
    s.type = 2; s.short_preamble = 1; s.wmm = 1; s.ht = 1;
    s.lsig_protection = 1; s.max_ampdu = 3; s.ampdu_density = 4;
    s.max_amsdu = 1; s.short_gi20 = 1; s.encryption = 4;
    s.action = 1; s.mimo_power_save = 3; s.station_index = 5; s.bss_index = 2;
    s.rates.mode = 6; memcpy(s.rates.cck, cck, sizeof(cck));
    memcpy(s.rates.ofdm, ofdm, sizeof(ofdm));
    s.rates.mcs[0] = 0xff; s.rates.rx_highest_rate = 72;
    return s;
}
static struct wcnss_prima_bss bss(void)
{
    struct wcnss_prima_bss b;
    const uint8_t rates[8] = {0x82,0x84,0x8b,0x96,12,24,48,108};
    memset(&b, 0, sizeof(b));
    memcpy(b.bssid, bssid, 6); memcpy(b.self_mac, mac, 6);
    b.network_type = 3; b.short_slot = 1; b.beacon_interval = 100;
    b.dtim_period = 2; b.channel = 6; b.ssid_length = 4;
    memcpy(b.ssid, "Test", 4); b.action = 1; b.rate_count = 8;
    memcpy(b.rates, rates, 8); b.ht = 1; b.max_tx_power = 17;
    b.station = station(); b.station.station_index = 255;
    return b;
}
static void check_guard(const uint8_t *p, size_t n)
{
    for (size_t i = n; i < WCNSS_PRIMA_MAX_COMMAND + 16; ++i) assert(p[i] == 0xa5);
}
static void test_stock_reference(void)
{
    uint8_t out[WCNSS_PRIMA_MAX_COMMAND + 16];
    struct wcnss_prima_station s = station();
    struct wcnss_prima_bss b = bss();
    memset(out, 0xa5, sizeof(out));
    assert(wcnss_prima_config_sta(out, sizeof(out), profile, &s) == sizeof(stock_ConfigSta));
    assert(memcmp(out, stock_ConfigSta, sizeof(stock_ConfigSta)) == 0);
    check_guard(out, sizeof(stock_ConfigSta));
    memset(out, 0xa5, sizeof(out));
    assert(wcnss_prima_config_bss(out, sizeof(out), profile, &b) == sizeof(stock_ConfigBSS));
    assert(memcmp(out, stock_ConfigBSS, sizeof(stock_ConfigBSS)) == 0);
    check_guard(out, sizeof(stock_ConfigBSS));
    memset(out, 0xa5, sizeof(out));
    assert(wcnss_prima_add_self(out, sizeof(out), profile, mac) == sizeof(stock_AddSTASelf));
    assert(memcmp(out, stock_AddSTASelf, sizeof(stock_AddSTASelf)) == 0);
    check_guard(out, sizeof(stock_AddSTASelf));
    s.type = 0; b.station.station_index = 5;
    /* Stock's post-assoc serializer leaves this legacy field at zero; it
     * assigns the self context BSS index twice. Preserve fixture inputs. */
    b.station.bss_index = 0;
    memset(out, 0xa5, sizeof(out));
    assert(wcnss_prima_post_assoc(out, sizeof(out), profile, &s, &b) == sizeof(stock_PostAssoc));
    assert(memcmp(out, stock_PostAssoc, sizeof(stock_PostAssoc)) == 0);
    check_guard(out, sizeof(stock_PostAssoc));
}
static void test_profile_and_rejections(void)
{
    struct wcnss_hal_start_response start;
    memset(&start, 0, sizeof(start));
    start.api_major = 1; start.api_minor = 5; start.api_version = 1; start.api_revision = 2;
    assert(wcnss_prima_select_profile(&start, 0) == profile);
    assert(wcnss_prima_select_profile(&start, -1) == 0);
    assert(wcnss_prima_select_profile(&start, 1) == 0);
    start.api_minor = 4; assert(wcnss_prima_select_profile(&start, 0) == 0);
    assert(wcnss_prima_select_profile(NULL, 0) == 0);
    uint8_t out[WCNSS_PRIMA_MAX_COMMAND + 16];
    struct wcnss_prima_station s = station();
    struct wcnss_prima_bss b = bss();
    memset(out, 0xa5, sizeof(out));
    for (size_t n = 0; n < 470; ++n) {
        assert(wcnss_prima_config_bss(out, n, profile, &b) == 0);
        check_guard(out, 0);
    }
    assert(wcnss_prima_config_bss(out, sizeof(out), 0, &b) == 0);
    assert(wcnss_prima_config_sta(out, sizeof(out), profile, NULL) == 0);
    s.encryption = 3; assert(!wcnss_prima_config_sta(out, sizeof(out), profile, &s));
    s = station(); s.channel_width = 1;
    assert(!wcnss_prima_config_sta(out, sizeof(out), profile, &s));
    s = station(); s.rates.ofdm[0] = 7;
    assert(!wcnss_prima_config_sta(out, sizeof(out), profile, &s));
    s = station(); s.mac[0] = 1;
    assert(!wcnss_prima_config_sta(out, sizeof(out), profile, &s));
    b.ssid_length = 33; assert(!wcnss_prima_config_bss(out, sizeof(out), profile, &b));
    b = bss(); b.rate_count = 13;
    assert(!wcnss_prima_config_bss(out, sizeof(out), profile, &b));
    assert(!wcnss_prima_join(out, sizeof(out), profile, bssid, mac, 0, 0, 17));
    assert(!wcnss_prima_link_state(out, sizeof(out), profile, bssid, mac, 3));
    assert(!wcnss_prima_delete_index(out, sizeof(out), profile, WCNSS_PRIMA_DELETE_BSS, 255));
    check_guard(out, 0);
}
static void test_small_commands_and_keys(void)
{
    uint8_t out[WCNSS_PRIMA_MAX_COMMAND + 16];
    static const uint8_t join[] = {
        20,0,0,0,31,0,0,0, 2,0xaa,0xbb,0xcc,0xdd,0xee,6,
        2,0x4a,0x32,0x35,0x30,1, 0, 0,0,0,0, 1,0,0,0,17
    };
    assert(wcnss_prima_join(out, sizeof(out), profile, bssid, mac, 6, 0, 17) == sizeof(join));
    assert(memcmp(out, join, sizeof(join)) == 0);
    assert(wcnss_prima_link_state(out, sizeof(out), profile, bssid, mac, 2) == 24);
    assert(out[14] == 2 && !out[15] && !out[16] && !out[17]);
    assert(memcmp(out + 18, mac, 6) == 0);
    assert(wcnss_prima_delete_index(out, sizeof(out), profile, WCNSS_PRIMA_DELETE_STA, 5) == 9);
    assert(out[0] == 14 && out[8] == 5);
    assert(wcnss_prima_delete_self(out, sizeof(out), profile, mac) == 14);
    assert(memcmp(out + 8, mac, 6) == 0);
    uint8_t key[16], rsc[16];
    for (unsigned i = 0; i < 16; ++i) {key[i] = (uint8_t)(i + 1); rsc[i] = (uint8_t)(31-i);}
    memset(out, 0xa5, sizeof(out));
    assert(wcnss_prima_set_ccmp(out, sizeof(out), profile, 1, 5, 0, key, rsc) == 248);
    assert(out[0] == 26 && out[8] == 5 && !out[9] && out[10] == 4);
    assert(out[19] == 0 && out[20] == 1 && out[21] == 2);
    assert(memcmp(out + 25, rsc, 16) == 0);
    assert(out[42] == 16 && !out[43]);
    assert(memcmp(out + 44, key, 16) == 0 && out[247] == 1);
    for (unsigned i = 60; i < 247; ++i) assert(out[i] == 0);
    check_guard(out, 248);
    assert(wcnss_prima_set_ccmp(out, sizeof(out), profile, 0, 2, 3, key, rsc) == 243);
    assert(out[0] == 24 && out[8] == 2 && out[9] == 4 && out[13] == 1);
    assert(out[14] == 3 && out[15] == 0 && out[16] == 1);
    assert(memcmp(out + 20, rsc, 16) == 0);
    assert(out[37] == 16 && !out[38] && memcmp(out + 39, key, 16) == 0);
    assert(wcnss_prima_remove_ccmp(out, sizeof(out), profile, 1, 5, 0) == 16);
    assert(out[0] == 30 && out[8] == 5 && out[10] == 4 && out[15] == 1);
    assert(wcnss_prima_remove_ccmp(out, sizeof(out), profile, 0, 2, 3) == 18);
    assert(out[0] == 28 && out[8] == 2 && out[9] == 4 && out[13] == 3);
    memset(out, 0xa5, sizeof(out));
    assert(!wcnss_prima_set_ccmp(out, sizeof(out), profile, 1, 5, 1, key, NULL));
    assert(!wcnss_prima_set_ccmp(out, sizeof(out), profile, 0, 2, 4, key, NULL));
    assert(!wcnss_prima_set_ccmp(out, sizeof(out), profile, 2, 2, 0, key, NULL));
    assert(!wcnss_prima_set_ccmp(out, 242, profile, 0, 2, 0, key, NULL));
    check_guard(out, 0);
    wcnss_prima_wipe(out, sizeof(out));
    for (unsigned i = 0; i < sizeof(out); ++i) assert(!out[i]);
}
static void make_header(uint8_t *p, unsigned req, unsigned len)
{
    memset(p, 0, 64); p[0] = (uint8_t)(req+1); p[4] = (uint8_t)len;
}
static void test_response_boundaries(void)
{
    static const struct {enum wcnss_prima_message request; size_t len;} cases[] = {
        {WCNSS_PRIMA_CONFIG_STA,21},{WCNSS_PRIMA_CONFIG_BSS,29},
        {WCNSS_PRIMA_POST_ASSOC,42},{WCNSS_PRIMA_ADD_SELF,15},
        {WCNSS_PRIMA_DELETE_SELF,18},{WCNSS_PRIMA_JOIN,13},
        {WCNSS_PRIMA_DELETE_STA,13},{WCNSS_PRIMA_DELETE_BSS,13},
        {WCNSS_PRIMA_SET_BSS_KEY,12},{WCNSS_PRIMA_SET_STA_KEY,12},
        {WCNSS_PRIMA_REMOVE_BSS_KEY,12},{WCNSS_PRIMA_REMOVE_STA_KEY,12},
        {WCNSS_PRIMA_LINK_STATE,12}
    };
    uint8_t packet[64];
    struct wcnss_prima_response r, before;
    memset(&r, 0xa5, sizeof(r)); before = r;
    for (unsigned i = 0; i < sizeof(cases)/sizeof(cases[0]); ++i) {
        make_header(packet, cases[i].request, (unsigned)cases[i].len);
        for (size_t n = 0; n < cases[i].len; ++n) {
            assert(wcnss_prima_parse_response(packet, n, cases[i].request, &r) == SMD_BAD);
            assert(memcmp(&r, &before, sizeof(r)) == 0);
        }
        assert(wcnss_prima_parse_response(packet, cases[i].len + 1, cases[i].request, &r) == SMD_BAD);
        packet[2] = 1;
        assert(wcnss_prima_parse_response(packet, cases[i].len, cases[i].request, &r) == SMD_BAD);
        packet[2] = 0; packet[0] ^= 1;
        assert(wcnss_prima_parse_response(packet, cases[i].len, cases[i].request, &r) == SMD_BAD);
        packet[0] ^= 1; packet[4]--;
        assert(wcnss_prima_parse_response(packet, cases[i].len, cases[i].request, &r) == SMD_BAD);
        packet[4]++;
        assert(wcnss_prima_parse_response(packet, cases[i].len, cases[i].request, &r) == SMD_OK);
        assert(r.status == 0); r = before;
    }
    make_header(packet, WCNSS_PRIMA_POST_ASSOC, 42);
    packet[12] = 5; packet[13] = 2; packet[14] = 7; packet[17] = 3;
    packet[21] = 9; packet[25] = 2; packet[32] = 8; packet[33] = 5;
    memcpy(packet + 35, bssid, 6); packet[41] = 17;
    assert(wcnss_prima_parse_response(packet, 42, WCNSS_PRIMA_POST_ASSOC, &r) == SMD_OK);
    assert(r.status == 9 && r.station.status == 0 && r.bss.status == 9);
    assert(r.station.station_index == 5 && r.station.dpu_index == 7 && r.station.signature == 3);
    assert(r.bss.bss_index == 2 && r.bss.station_index == 8 && r.bss.self_station_index == 5);
    assert(r.bss.tx_mgmt_power == 17 && memcmp(r.bss.station_mac, bssid, 6) == 0);
}
static void test_tx_bd(void)
{
    const uint8_t expected[48] = {
        0x19,0xa0,0,0x28, 0,0,0,0, 0,0,0,0,
        0x18,0x30,0x24,0, 0,0x64,0x10,0, 7,5,0x14,0x80,
        0xbd,0xbd,0xbd,0xbd, 0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0,
        0x12,0x34,0x56,0x78
    };
    struct wcnss_prima_tx_bd b;
    uint8_t out[64];
    memset(&b, 0, sizeof(b)); b.mpdu_length = 100; b.header_length = 24;
    b.station_index = 5; b.dpu_index = 7; b.dpu_signature = 5;
    b.queue = 9; b.sequence_mode = 1; b.rate_mode = 1;
    b.no_encrypt = 1; b.tx_complete = 1; b.route = 25; b.token = 0x12345678;
    memset(out, 0xa5, sizeof(out));
    assert(wcnss_prima_tx_bd(out, sizeof(out), profile, &b) == 48);
    assert(memcmp(out, expected, 48) == 0);
    for (unsigned i = 48; i < sizeof(out); ++i) assert(out[i] == 0xa5);
    b.route = 6; assert(!wcnss_prima_tx_bd(out, sizeof(out), profile, &b));
    b.route = 25; b.header_length = 40;
    assert(!wcnss_prima_tx_bd(out, sizeof(out), profile, &b));
    b.header_length = 24; b.dpu_signature = 8;
    assert(!wcnss_prima_tx_bd(out, sizeof(out), profile, &b));
    assert(memcmp(out, expected, 48) == 0);
}
int main(void)
{
    test_stock_reference(); test_profile_and_rejections();
    test_small_commands_and_keys(); test_response_boundaries(); test_tx_bd();
    puts("prima: stock binary fixtures, exact packets, rejection, key wipe and bounds PASS");
    return 0;
}
