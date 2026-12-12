/* SPDX-License-Identifier: GPL-2.0-only */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "j250f_storage_view.h"

#define SECTOR J250F_VIEW_SECTOR_SIZE
static uint8_t primary[SECTOR], backup[SECTOR];
static uint8_t entries[J250F_VIEW_ENTRY_SECTORS * SECTOR];
static uint8_t backup_entries[sizeof(entries)];
static struct j250f_storage_view view;

struct sample {
    uint64_t physical_lba;
    unsigned calls;
    uint8_t bytes[8 * SECTOR];
};

static void fixture(const char *dir, const char *name, void *data, size_t bytes)
{
    char path[1024];
    int total = snprintf(path, sizeof(path), "%s/%s", dir, name);
    assert(total > 0 && (size_t)total < sizeof(path));
    FILE *input = fopen(path, "rb");
    if (!input)
        perror(path);
    assert(input);
    assert(fread(data, 1, bytes, input) == bytes && fgetc(input) == EOF);
    fclose(input);
}

static int backed_read(void *context, uint64_t lba, uint32_t sectors, void *data)
{
    struct sample *sample = context;
    ++sample->calls;
    assert(lba == sample->physical_lba && sectors == 8);
    memcpy(data, sample->bytes, sizeof(sample->bytes));
    return 1;
}

static uint32_t get32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static uint32_t fixture_crc(const uint8_t *p, size_t bytes)
{
    uint32_t crc = UINT32_MAX;
    while (bytes--) {
        crc ^= *p++;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc & 1) ? (crc >> 1) ^ 0xEDB88320U : crc >> 1;
    }
    return ~crc;
}

static void set32(uint8_t *out, uint32_t value)
{
    for (unsigned index = 0; index < 4; ++index)
        out[index] = (uint8_t)(value >> (8U * index));
}

static void update_backup_crc(void)
{
    set32(backup + 88, fixture_crc(backup_entries, sizeof(backup_entries)));
    set32(backup + 16, 0);
    set32(backup + 16, fixture_crc(backup, 92));
}

static enum j250f_view_status init(uint64_t sectors)
{
    return j250f_view_init(&view, sectors, primary, entries, backup, backup_entries);
}

int main(int argc, char **argv)
{
    static uint8_t metadata[J250F_VIEW_PRIMARY_SECTORS * SECTOR];
    assert(argc == 3);
    fixture(argv[1], "primary-header.before.bin", primary, sizeof(primary));
    fixture(argv[1], "primary-entries.before.bin", entries, sizeof(entries));
    fixture(argv[1], "backup-header.before.bin", backup, sizeof(backup));
    fixture(argv[1], "backup-entries.before.bin", backup_entries, sizeof(backup_entries));
    assert(j250f_view_write(&view) == J250F_VIEW_NOT_READY);
    assert(init(J250F_VIEW_PHYSICAL_SECTORS) == J250F_VIEW_OK);
    assert(j250f_view_write(&view) == J250F_VIEW_READ_ONLY);
    uint32_t physical;
    assert(!j250f_view_translate_write(&view, 1, 1, &physical));
    assert(j250f_view_translate_write(&view, 2048, 1, &physical) && physical == 7503872);
    assert(!j250f_view_translate_write(&view, 411647, 2, &physical));
    assert(j250f_view_translate_write(&view, 411648, 1, &physical) && physical == 8036352);
    assert(!j250f_view_translate_write(&view, 23152599, 2, &physical));
    assert(!j250f_view_translate_write(&view, 23152600, 1, &physical));
    assert(j250f_view_read(&view, NULL, NULL, 0, sizeof(metadata), metadata) == J250F_VIEW_OK);
    assert(metadata[450] == 0xEE && metadata[510] == 0x55 && metadata[511] == 0xAA);
    assert(get32(metadata + 458) == view.sectors - 1);
    uint8_t *synthetic = metadata + 2 * SECTOR;
    assert(get32(synthetic + 32) == 2048);
    assert(get32(synthetic + 40) == 411647);
    assert(get32(synthetic + 128 + 32) == 411648);
    assert(get32(synthetic + 128 + 40) == 23152599);
    for (size_t n = 2 * 128; n < sizeof(entries); ++n)
        assert(synthetic[n] == 0);
    uint32_t entries_crc = fixture_crc(synthetic, sizeof(entries));
    assert(get32(metadata + SECTOR + 88) == entries_crc);
    uint8_t head[SECTOR];
    for (unsigned copy = 0; copy < 2; ++copy) {
        uint64_t lba = copy ? view.sectors - 1 : 1;
        assert(j250f_view_read(&view, NULL, NULL, lba * SECTOR, SECTOR, head) == J250F_VIEW_OK);
        assert(!memcmp(head, "EFI PART", 8));
        assert(get32(head + 24) == lba && get32(head + 88) == entries_crc);
        uint32_t crc = get32(head + 16);
        memset(head + 16, 0, 4);
        assert(crc == fixture_crc(head, 92));
    }
    assert(j250f_view_read(&view, NULL, NULL, UINT64_C(23152600) * SECTOR,
                           sizeof(backup_entries), backup_entries) == J250F_VIEW_OK);
    assert(!memcmp(backup_entries, synthetic, sizeof(backup_entries)));
    memcpy(backup_entries, entries, sizeof(backup_entries));

    static const struct {
        const char *name;
        uint32_t physical_lba;
        uint32_t virtual_lba;
    } cases[] = {
        {"cache-first.bin", 7503872, 2048}, {"cache-sample.bin", 7504896, 3072},
        {"cache-last.bin", 7913464, 411640}, {"userdata-first.bin", 8036352, 411648},
        {"userdata-sample.bin", 8037376, 412672}, {"userdata-last.bin", 30777296, 23152592}
    };
    struct sample expected;
    uint8_t actual[sizeof(expected.bytes)];
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        expected.physical_lba = cases[i].physical_lba;
        expected.calls = 0;
        fixture(argv[2], cases[i].name, expected.bytes, sizeof(expected.bytes));
        assert(j250f_view_read(&view, backed_read, &expected, (uint64_t)cases[i].virtual_lba * SECTOR,
                               sizeof(actual), actual) == J250F_VIEW_OK);
        assert(expected.calls == 1 && !memcmp(actual, expected.bytes, sizeof(actual)));
    }
    expected.calls = 0;
    const uint64_t rejected[] = {2047, 411647, 23152599, view.sectors - 1, UINT64_MAX / SECTOR};
    for (size_t i = 0; i < sizeof(rejected) / sizeof(rejected[0]); ++i)
        assert(j250f_view_read(&view, backed_read, &expected, rejected[i] * SECTOR,
                               sizeof(actual), actual) == J250F_VIEW_BAD_RANGE);
    assert(j250f_view_read(&view, backed_read, &expected, 1, SECTOR, actual) == J250F_VIEW_BAD_RANGE);
    assert(j250f_view_read(&view, backed_read, &expected, 0, SECTOR - 1, actual) == J250F_VIEW_BAD_RANGE);
    assert(expected.calls == 0);

    assert(init(J250F_VIEW_PHYSICAL_SECTORS - 1) == J250F_VIEW_BAD_GPT);
    assert(j250f_view_read(&view, NULL, NULL, 0, SECTOR, actual) == J250F_VIEW_NOT_READY);
    backup[16] ^= 0x01;
    assert(init(J250F_VIEW_PHYSICAL_SECTORS) == J250F_VIEW_BAD_GPT);
    backup[16] ^= 0x01;
    backup_entries[32] ^= 0x01;
    assert(init(J250F_VIEW_PHYSICAL_SECTORS) == J250F_VIEW_BAD_GPT);
    backup_entries[32] ^= 0x01;
    assert(init(J250F_VIEW_PHYSICAL_SECTORS) == J250F_VIEW_OK);
    static const uint8_t efi_type[] =
        {0x28,0x73,0x2A,0xC1,0x1F,0xF8,0xD2,0x11,0xBA,0x4B,0x00,0xA0,0xC9,0x3E,0xC9,0x3B};
    assert(!memcmp(synthetic, efi_type, sizeof(efi_type)));
    memcpy(backup_entries + 45 * 128, efi_type, sizeof(efi_type));
    memcpy(backup_entries + 47 * 128, synthetic + 128, 16);
    update_backup_crc();
    assert(init(J250F_VIEW_PHYSICAL_SECTORS) == J250F_VIEW_OK);
    backup_entries[45 * 128 + 32] ^= 1;
    update_backup_crc();
    assert(init(J250F_VIEW_PHYSICAL_SECTORS) == J250F_VIEW_BAD_GPT);
    backup_entries[45 * 128 + 32] ^= 1;
    backup_entries[47 * 128] ^= 1;
    update_backup_crc();
    assert(init(J250F_VIEW_PHYSICAL_SECTORS) == J250F_VIEW_BAD_GPT);
    backup_entries[47 * 128] ^= 1;
    backup_entries[32] ^= 1;
    update_backup_crc();
    assert(init(J250F_VIEW_PHYSICAL_SECTORS) == J250F_VIEW_BAD_GPT);
    puts("Mirrored GPT, six TWRP reference reads, boundary denial and fail-closed validation passed.");
    return 0;
}
