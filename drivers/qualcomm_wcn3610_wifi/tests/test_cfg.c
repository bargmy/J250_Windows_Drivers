#include "wcnss_cfg.h"
#include <assert.h>
#include <stdio.h>
int main(int argc, char **argv)
{
    assert(argc == 2);
    FILE *file = fopen(argv[1], "rb");
    assert(file);
    uint8_t bytes[12000], mac[6];
    size_t count = fread(bytes, 1, sizeof(bytes), file), length;
    uint32_t value;
    fclose(file);
    struct wcnss_cfg cfg;
    assert(wcnss_cfg_open(&cfg, bytes, count) == 0);
    assert(cfg.control_count == 335 && cfg.integer_count == 269);
    assert(wcnss_cfg_string(&cfg, 0, mac, sizeof(mac), &length) == 0 && length == 6);
    assert(wcnss_cfg_string(&cfg, 0, mac, 5, &length) != 0);
    assert(wcnss_cfg_integer(&cfg, 2, &value) == 0);
    assert(wcnss_cfg_integer(&cfg, 0, &value) != 0);
    assert(wcnss_cfg_open(&cfg, bytes, count - 1) != 0);
    bytes[20] = 0xff;
    assert(wcnss_cfg_open(&cfg, bytes, count) != 0);
    puts("PASS stock Prima CFG table, string and integer access, truncated and invalid offsets");
}
