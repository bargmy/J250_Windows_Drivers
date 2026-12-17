/* SPDX-License-Identifier: GPL-2.0-only */
/* Input: primary GPT sectors 1..33, last 33 sectors, and the first sector
 * of p46, p45 and p48. No device I/O; no storage writes. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "j250f_storage_view.h"

#ifndef J250F_UPDATE_OS
#error Build with -DJ250F_UPDATE_OS=1
#endif
static unsigned char gpt[66][512], boot[3][512];
static struct j250f_storage_view view;
static const unsigned physical[] = {7503872, 638976, 8036352};
static const unsigned start[] = {131072, 442368, 5373952};
static const unsigned count[] = {131072, 4925792, 16777216};

static int read_boot(void *ctx, uint64_t lba, uint32_t sectors, void *data)
{
    (void)ctx;
    assert(sectors == 1);
    for (unsigned i = 0; i < 3; i++)
        if (physical[i] == lba) {
            memcpy(data, boot[i], 512);
            return 1;
        }
    return 0;
}

static int select_layout(void)
{
    const unsigned char *raw = (const unsigned char *)&gpt;
    assert(j250f_view_init(&view, J250F_VIEW_PHYSICAL_SECTORS,
        raw, raw + 512, raw + 65 * 512, raw + 33 * 512) == J250F_VIEW_OK);
    return j250f_view_select_os(&view, raw + 512, read_boot, NULL);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    FILE *f = fopen(argv[1], "rb");
    assert(f && fread(gpt, sizeof(gpt), 1, f) == 1);
    assert(fread(boot, sizeof(boot), 1, f) == 1 && fgetc(f) == EOF);
    fclose(f);
    assert(select_layout() == J250F_VIEW_OK);
    uint32_t out;
    for (unsigned i = 0; i < 3; i++) {
        unsigned end = start[i] + count[i];
        assert(j250f_view_translate_write(&view, start[i], count[i], &out));
        assert(out == physical[i]);
        assert(j250f_view_translate_write(&view, end - 1, 1, &out));
        assert(out == physical[i] + count[i] - 1);
        assert(!j250f_view_translate_write(&view, end - 1, 2, &out));
        assert(!j250f_view_translate_write(&view, start[i] - 1, 2, &out));
    }
    assert(!j250f_view_translate_write(&view, 0, 1, &out));
    for (unsigned i = 0; i < 3; i++) {
        memset(boot[i], 0, 512);
        assert(select_layout() == J250F_VIEW_BAD_GPT);
        assert(!j250f_view_translate_write(&view, start[2], 1, &out));
    }
    puts("PASS: UpdateOS WP volumes, write boundaries, partial and absent layouts");
}
