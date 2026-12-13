/* SPDX-License-Identifier: BSD-2-Clause
 * Copyright (c) 2026 J250F graphics port contributors.
 * Original implementation; architectural register/descriptor facts are from
 * ARM IHI 0062D.c and DDI 0517E. Board addressing and SID ownership are from
 * the supplied MSM8917 device trees. See ../README.md for the full contract.
 */
#include "j250_smmu.h"

#define PAGE_MASK 0xfffff000u
#define PAGE_WORDS (J250_SMMU_PAGE_BYTES / 8u)
#define TABLE_COUNT (J250_GPU_TABLE_BYTES / J250_SMMU_PAGE_BYTES)
#define ARENA_LIMIT (J250_GPU_ARENA_BASE + J250_GPU_ARENA_BYTES)
#define CB J250_GPU_SMMU_CONTEXT_OFFSET
#define REG_CR0 0x0000u
#define REG_IDR0 0x0020u
#define REG_IDR1 0x0024u
#define REG_IDR2 0x0028u
#define REG_GFSR 0x0048u
#define REG_SMR 0x0800u
#define REG_S2CR 0x0c00u
#define REG_CBAR 0x1000u
#define REG_CBA2R 0x1800u
#define REG_SCTLR (CB + 0x000u)
#define REG_RESUME (CB + 0x008u)
#define REG_TCR2 (CB + 0x010u)
#define REG_TTBR0_LOW (CB + 0x020u)
#define REG_TTBR0_HIGH (CB + 0x024u)
#define REG_TTBR1_LOW (CB + 0x028u)
#define REG_TTBR1_HIGH (CB + 0x02cu)
#define REG_TCR (CB + 0x030u)
#define REG_CONTEXTIDR (CB + 0x034u)
#define REG_MAIR0 (CB + 0x038u)
#define REG_MAIR1 (CB + 0x03cu)
#define REG_PAR_LOW (CB + 0x050u)
#define REG_PAR_HIGH (CB + 0x054u)
#define REG_FSR (CB + 0x058u)
#define REG_FAR_LOW (CB + 0x060u)
#define REG_FAR_HIGH (CB + 0x064u)
#define REG_FSYNR0 (CB + 0x068u)
#define REG_TLBIALL (CB + 0x618u)
#define REG_TLBSYNC (CB + 0x7f0u)
#define REG_TLBSTATUS (CB + 0x7f4u)
#define REG_ATS1PR (CB + 0x800u)
#define REG_ATSR (CB + 0x8f0u)
#define IDR0_ATOSNS (1u << 26)
#define SCTLR_VALUE 0x00001027u /* ASIDPNE, CFRE, AFE, TRE, M */
#define SCTLR_REQUIRED_MASK 0x000001f9u /* fault, endian and enable policy */
#define TCR_VALUE 0x80800000u /* AArch32 LPAE, TTBR1 walks disabled, NC */
#define MAIR0_VALUE 0x00000044u /* attribute 0: Normal, noncacheable */
#define TTBR_ASID (J250_SMMU_ASID << 16)
#define LEAF_FLAGS 0x00000c43u /* nG, AF, AP=RW at both privilege levels, page */

struct poll_limit { uint64_t start; uint32_t timeout, remaining; };

static int finish(struct j250_smmu *s, int result)
{
    if (s) s->last_error = result;
    return result;
}

static int valid_ops(const struct j250_smmu_ops *o)
{
    return o && o->read32 && o->write32 && o->barrier && o->now_us &&
        o->delay_us && o->sync_tables && o->gpu_quiesced;
}

static uint32_t read_reg(struct j250_smmu *s, uint32_t offset)
{
    uint32_t value = s->io.read32(s->io.context, offset);
    s->last_register = offset;
    s->last_value = value;
    return value;
}

static void write_reg(struct j250_smmu *s, uint32_t offset, uint32_t value)
{
    s->io.write32(s->io.context, offset, value);
}

static void barrier(struct j250_smmu *s)
{
    s->io.barrier(s->io.context);
}

static uint64_t *table_cpu(const struct j250_smmu *s, uint32_t physical)
{
    uint32_t offset;
    if (physical < s->config.tables_physical || (physical & 4095u)) return NULL;
    offset = physical - s->config.tables_physical;
    if (offset >= s->table_pages * J250_SMMU_PAGE_BYTES) return NULL;
    return (uint64_t *)((uint8_t *)s->config.tables_cpu + offset);
}

static uint32_t allocate_table(struct j250_smmu *s)
{
    uint32_t physical;
    if (s->table_pages >= TABLE_COUNT) return 0;
    physical = s->config.tables_physical + s->table_pages * J250_SMMU_PAGE_BYTES;
    ++s->table_pages;
    return physical;
}

static int map_page(struct j250_smmu *s, uint32_t physical)
{
    uint64_t *table = table_cpu(s, s->root_physical);
    uint32_t shifts[2] = { 30u, 21u }, i;
    if (!table) return J250_SMMU_INVALID;
    for (i = 0; i < 2u; ++i) {
        uint32_t index = (physical >> shifts[i]) & (i ? 511u : 3u);
        uint32_t next;
        if (table[index] == 0) {
            next = allocate_table(s);
            if (!next) return J250_SMMU_INVALID;
            table[index] = (uint64_t)next | 3u;
        }
        next = (uint32_t)(table[index] & PAGE_MASK);
        table = table_cpu(s, next);
        if (!table) return J250_SMMU_INVALID;
    }
    if (table[(physical >> 12) & 511u] != 0) return J250_SMMU_INVALID;
    table[(physical >> 12) & 511u] = (uint64_t)physical | LEAF_FLAGS;
    ++s->mapped_pages;
    return J250_SMMU_OK;
}

int j250_smmu_build(struct j250_smmu *s, const struct j250_smmu_ops *ops,
                    const struct j250_smmu_config *config)
{
    uint32_t i, framebuffer_end;
    uint64_t *words;
    struct j250_smmu_ops saved_ops;
    struct j250_smmu_config saved_config;
    if (!s || !valid_ops(ops) || !config || !config->tables_cpu ||
        ((uintptr_t)config->tables_cpu & 4095u) ||
        config->tables_physical != J250_GPU_ARENA_BASE ||
        config->tables_bytes != J250_GPU_TABLE_BYTES ||
        config->secure_restore_confirmed > 1u)
        return finish(s, J250_SMMU_INVALID);
    if (s->state != J250_SMMU_EMPTY) return finish(s, J250_SMMU_BAD_STATE);
    if (!((config->framebuffer_physical == 0xa8001000u &&
           config->framebuffer_bytes == 540u * 960u * 3u) ||
          (config->framebuffer_physical == 0xa8500000u &&
           config->framebuffer_bytes == 540u * 960u * 4u)))
        return finish(s, J250_SMMU_INVALID);
    saved_ops = *ops;
    saved_config = *config;
    *s = (struct j250_smmu){0};
    s->io = saved_ops;
    s->config = saved_config;
    words = (uint64_t *)s->config.tables_cpu;
    for (i = 0; i < J250_GPU_TABLE_BYTES / 8u; ++i) words[i] = 0;
    s->table_pages = 2;
    s->blocked_root_physical = J250_GPU_ARENA_BASE;
    s->root_physical = J250_GPU_ARENA_BASE + J250_SMMU_PAGE_BYTES;
    for (i = J250_GPU_ARENA_BASE + J250_GPU_TABLE_BYTES; i < ARENA_LIMIT;
         i += J250_SMMU_PAGE_BYTES) {
        if (map_page(s, i) != J250_SMMU_OK) return finish(s, J250_SMMU_INVALID);
    }
    framebuffer_end = (s->config.framebuffer_physical +
        s->config.framebuffer_bytes + 4095u) & PAGE_MASK;
    for (i = s->config.framebuffer_physical; i < framebuffer_end;
         i += J250_SMMU_PAGE_BYTES) {
        if (map_page(s, i) != J250_SMMU_OK) return finish(s, J250_SMMU_INVALID);
    }
    s->state = J250_SMMU_BUILT;
    return finish(s, J250_SMMU_OK);
}

int j250_smmu_lookup(const struct j250_smmu *s, uint32_t virtual_address,
                     uint32_t *physical_address)
{
    uint64_t *table;
    uint64_t entry;
    uint32_t shifts[3] = {30u, 21u, 12u}, i;
    if (!s || !physical_address || s->state == J250_SMMU_EMPTY ||
        s->table_pages > TABLE_COUNT || s->table_pages < 2u)
        return J250_SMMU_INVALID;
    table = table_cpu(s, s->root_physical);
    if (!table) return J250_SMMU_INVALID;
    for (i = 0; i < 3u; ++i) {
        entry = table[(virtual_address >> shifts[i]) & (i ? 511u : 3u)];
        if (!(entry & 1u)) return J250_SMMU_TRANSLATION;
        if ((entry >> 32) || (entry & 3u) != 3u) return J250_SMMU_INVALID;
        if (i < 2u) {
            if ((entry & 4095u) != 3u) return J250_SMMU_INVALID;
            table = table_cpu(s, (uint32_t)entry & PAGE_MASK);
            if (!table) return J250_SMMU_INVALID;
        } else {
            if ((entry & 4095u) != LEAF_FLAGS) return J250_SMMU_INVALID;
            *physical_address = ((uint32_t)entry & PAGE_MASK) |
                                (virtual_address & 4095u);
        }
    }
    return J250_SMMU_OK;
}

int j250_smmu_probe(struct j250_smmu *s)
{
    uint32_t groups, sid;
    if (!s || !valid_ops(&s->io) || s->state == J250_SMMU_EMPTY)
        return finish(s, J250_SMMU_BAD_STATE);
    if (s->config.secure_restore_confirmed != 1u)
        return finish(s, J250_SMMU_ROUTE);
    s->idr0 = read_reg(s, REG_IDR0);
    s->idr1 = read_reg(s, REG_IDR1);
    s->idr2 = read_reg(s, REG_IDR2);
    /* AArch32 long descriptors supported; 4 KiB register pages; exactly the
     * 64 KiB aperture from DT; CB0 is stage-1 capable, with 1..8 banks. */
    if (!(s->idr0 & (1u << 30)) || ((s->idr0 >> 24) & 3u) >= 2u ||
        (s->idr1 & (1u << 31)) || ((s->idr1 >> 28) & 7u) != 2u ||
        ((s->idr1 >> 16) & 255u) || !(s->idr1 & 255u) ||
        (s->idr1 & 255u) > 8u || (s->idr0 & (1u << 15)))
        return finish(s, J250_SMMU_UNSUPPORTED);
    s->cr0 = read_reg(s, REG_CR0);
    s->cbar = read_reg(s, REG_CBAR);
    s->cba2r = read_reg(s, REG_CBA2R);
    if ((s->cr0 & 1u) || ((s->cbar >> 16) & 3u) != 1u ||
        (s->cbar & (1u << 10)) || (s->cba2r & 3u))
        return finish(s, J250_SMMU_ROUTE);
    groups = s->idr0 & 255u;
    if ((s->idr0 & (1u << 27)) && (!groups || groups > 128u))
        return finish(s, J250_SMMU_UNSUPPORTED);
    if (!(s->idr0 & (1u << 27)) && !((s->idr0 >> 9) & 15u))
        return finish(s, J250_SMMU_UNSUPPORTED);
    for (sid = 0; sid < 2u; ++sid) {
        uint32_t index = sid, matched = 0, smr = 0, i;
        if (s->idr0 & (1u << 27)) {
            for (i = 0; i < groups; ++i) {
                uint32_t candidate = read_reg(s, REG_SMR + 4u * i);
                uint32_t mask = (candidate >> 16) & 0x7fffu;
                if ((candidate & 0x80000000u) &&
                    (((sid ^ candidate) & 0x7fffu & ~mask) == 0)) {
                    ++matched;
                    index = i;
                    smr = candidate;
                }
            }
            if (matched != 1u) return finish(s, J250_SMMU_ROUTE);
        }
        s->stream_groups[sid] = index;
        s->stream_smr[sid] = smr;
        s->stream_s2cr[sid] = read_reg(s, REG_S2CR + 4u * index);
        if ((s->stream_s2cr[sid] & 0x000300ffu) != 0)
            return finish(s, J250_SMMU_ROUTE);
    }
    return finish(s, J250_SMMU_OK);
}

static int poll_clear(struct j250_smmu *s, uint32_t offset, uint32_t mask,
                       struct poll_limit *limit)
{
    for (;;) {
        if (!(read_reg(s, offset) & mask)) {
            barrier(s);
            return J250_SMMU_OK;
        }
        if (!limit->remaining ||
            s->io.now_us(s->io.context) - limit->start >= limit->timeout)
            return J250_SMMU_TIMEOUT;
        --limit->remaining;
        s->io.delay_us(s->io.context, 1);
    }
}

static int invalidate(struct j250_smmu *s, struct poll_limit *limit)
{
    barrier(s);
    write_reg(s, REG_TLBIALL, 0);
    barrier(s);
    write_reg(s, REG_TLBSYNC, 0);
    barrier(s);
    return poll_clear(s, REG_TLBSTATUS, 1u, limit);
}

static void publish_root(struct j250_smmu *s, uint32_t root)
{
    /* All upstream GPU clients remain halted for both 32-bit writes. */
    write_reg(s, REG_TTBR0_HIGH, TTBR_ASID);
    write_reg(s, REG_TTBR0_LOW, root);
    barrier(s);
}

static int readback(struct j250_smmu *s, uint32_t root)
{
    static const uint32_t offsets[]={REG_SCTLR, REG_TCR, REG_TCR2, REG_TTBR0_LOW,
        REG_TTBR0_HIGH, REG_TTBR1_LOW, REG_TTBR1_HIGH, REG_MAIR0, REG_MAIR1};
    uint32_t *v=s->readback_values;
    unsigned i;
    for(i=0;i<9;i++)v[i]=read_reg(s,offsets[i]);
    v[9]=root;
    if ((v[0]&SCTLR_REQUIRED_MASK)!=(SCTLR_VALUE&SCTLR_REQUIRED_MASK) ||
        /* MSM8917 CB0 reads back 0x60 after a zero TCR2 write.
           Permit only the two observed encodings, never other bits. */
        v[1]!=TCR_VALUE || (v[2]!=0 && v[2]!=0x60u) || v[3]!=root || v[4]!=TTBR_ASID ||
        v[5]!=0 || v[6]!=0 || v[7]!=MAIR0_VALUE || v[8]!=0)
        return J250_SMMU_READBACK;
    return J250_SMMU_OK;
}

static int translation_check(struct j250_smmu *s, uint32_t address,
                              int mapped, struct poll_limit *limit)
{
    uint32_t low, high;
    int result;
    if (s->idr0 & IDR0_ATOSNS) return J250_SMMU_OK;
    write_reg(s, REG_ATS1PR, address & PAGE_MASK);
    barrier(s);
    result = poll_clear(s, REG_ATSR, 1u, limit);
    if (result) return result;
    low = read_reg(s, REG_PAR_LOW);
    high = read_reg(s, REG_PAR_HIGH);
    ++s->translation_probes;
    if (!mapped) return (low & 1u) ? J250_SMMU_OK : J250_SMMU_TRANSLATION;
    if ((low & 1u) || (high & 0xffffu) ||
        (low & PAGE_MASK) != (address & PAGE_MASK)) return J250_SMMU_TRANSLATION;
    return J250_SMMU_OK;
}

static int validate_tables(struct j250_smmu *s)
{
    uint64_t *empty;
    uint32_t i, pa;
    if (s->config.tables_physical != J250_GPU_ARENA_BASE ||
        s->config.tables_bytes != J250_GPU_TABLE_BYTES ||
        s->blocked_root_physical != J250_GPU_ARENA_BASE ||
        s->root_physical != J250_GPU_ARENA_BASE + J250_SMMU_PAGE_BYTES ||
        s->table_pages < 2u || s->table_pages > TABLE_COUNT)
        return J250_SMMU_INVALID;
    empty = table_cpu(s, s->blocked_root_physical);
    if (!empty) return J250_SMMU_INVALID;
    for (i = 0; i < PAGE_WORDS; ++i) if (empty[i]) return J250_SMMU_INVALID;
    if (j250_smmu_lookup(s, J250_GPU_ARENA_BASE, &pa) != J250_SMMU_TRANSLATION ||
        j250_smmu_lookup(s, J250_GPU_ARENA_BASE + J250_GPU_TABLE_BYTES, &pa) ||
        pa != J250_GPU_ARENA_BASE + J250_GPU_TABLE_BYTES ||
        j250_smmu_lookup(s, ARENA_LIMIT, &pa) != J250_SMMU_TRANSLATION ||
        j250_smmu_lookup(s, s->config.framebuffer_physical, &pa) ||
        pa != s->config.framebuffer_physical)
        return J250_SMMU_INVALID;
    return J250_SMMU_OK;
}

static int begin_operation(struct j250_smmu *s, uint32_t timeout_us,
                            struct poll_limit *limit)
{
    int result;
    if (!s || !valid_ops(&s->io) || !timeout_us ||
        timeout_us > J250_SMMU_MAX_TIMEOUT_US)
        return J250_SMMU_INVALID;
    if (!s->io.gpu_quiesced(s->io.context)) return J250_SMMU_NOT_QUIESCED;
    result = validate_tables(s);
    if (result) return result;
    result = j250_smmu_probe(s);
    if (result) return result;
    limit->start = s->io.now_us(s->io.context);
    limit->timeout = timeout_us;
    limit->remaining = timeout_us;
    return J250_SMMU_OK;
}

int j250_smmu_attach(struct j250_smmu *s, uint32_t timeout_us)
{
    struct poll_limit limit;
    uint32_t fsr, old_sctlr;
    int result;
    if (!s || (s->state != J250_SMMU_BUILT && s->state != J250_SMMU_BLOCKED))
        return finish(s, J250_SMMU_BAD_STATE);
    result = begin_operation(s, timeout_us, &limit);
    if (result) return finish(s, result);
    s->io.sync_tables(s->io.context, s->config.tables_cpu, s->config.tables_bytes);
    barrier(s);
    s->state = J250_SMMU_POISONED;
    /* Changing translation format requires M=0. This CB0-only transition is
     * permitted solely while ME and every VBIF client are held halted. It is
     * never used by detach, never applied globally, never permits CP start. */
    old_sctlr = read_reg(s, REG_SCTLR);
    write_reg(s, REG_SCTLR, old_sctlr & ~1u);
    barrier(s);
    if (read_reg(s, REG_SCTLR) & 1u) return finish(s, J250_SMMU_READBACK);
    write_reg(s, REG_TCR2, 0);
    write_reg(s, REG_TCR, TCR_VALUE);
    write_reg(s, REG_CONTEXTIDR, 0);
    write_reg(s, REG_MAIR0, MAIR0_VALUE);
    write_reg(s, REG_MAIR1, 0);
    write_reg(s, REG_TTBR1_LOW, 0);
    write_reg(s, REG_TTBR1_HIGH, 0);
    publish_root(s, s->blocked_root_physical);
    fsr = read_reg(s, REG_FSR);
    if (fsr) write_reg(s, REG_FSR, fsr);
    if (fsr & 0x40000000u) write_reg(s, REG_RESUME, 1);
    write_reg(s, REG_SCTLR, SCTLR_VALUE);
    barrier(s);
    result = readback(s, s->blocked_root_physical);
    if (!result) result = invalidate(s, &limit);
    if (!result) result = translation_check(s,
        J250_GPU_ARENA_BASE + J250_GPU_TABLE_BYTES, 0, &limit);
    if (result) return finish(s, result);
    publish_root(s, s->root_physical);
    result = invalidate(s, &limit);
    if (!result) result = readback(s, s->root_physical);
    if (!result) result = translation_check(s,
        J250_GPU_ARENA_BASE + J250_GPU_TABLE_BYTES, 1, &limit);
    if (!result) result = translation_check(s, s->config.framebuffer_physical, 1, &limit);
    if (!result) result = translation_check(s, J250_GPU_ARENA_BASE, 0, &limit);
    if (!result) result = translation_check(s, ARENA_LIMIT, 0, &limit);
    if (result) {
        /* Best effort only: the failed invalidation/readback means we cannot
         * certify isolation. State stays POISONED; caller MUST hold DMA halt. */
        publish_root(s, s->blocked_root_physical);
        (void)invalidate(s, &limit);
        return finish(s, result);
    }
    s->state = J250_SMMU_ATTACHED;
    return finish(s, J250_SMMU_OK);
}

int j250_smmu_detach(struct j250_smmu *s, uint32_t timeout_us)
{
    struct poll_limit limit;
    int result;
    if (!s || (s->state != J250_SMMU_ATTACHED && s->state != J250_SMMU_BLOCKED))
        return finish(s, J250_SMMU_BAD_STATE);
    result = begin_operation(s, timeout_us, &limit);
    if (result) return finish(s, result);
    s->state = J250_SMMU_POISONED;
    /* No SCTLR write: translation stays enabled throughout teardown. */
    if (!(read_reg(s, REG_SCTLR) & 1u)) return finish(s, J250_SMMU_READBACK);
    publish_root(s, s->blocked_root_physical);
    result = invalidate(s, &limit);
    if (!result) result = readback(s, s->blocked_root_physical);
    if (!result) result = translation_check(s,
        J250_GPU_ARENA_BASE + J250_GPU_TABLE_BYTES, 0, &limit);
    if (!result) result = translation_check(s, s->config.framebuffer_physical, 0, &limit);
    if (result) return finish(s, result);
    s->state = J250_SMMU_BLOCKED;
    return finish(s, J250_SMMU_OK);
}

uint32_t j250_smmu_fault_status(struct j250_smmu *s, struct j250_smmu_fault *fault)
{
    uint32_t fsr, global_fsr;
    if (!s || !s->io.read32 || s->state == J250_SMMU_EMPTY) return 0xffffffffu;
    fsr = read_reg(s, REG_FSR);
    global_fsr = read_reg(s, REG_GFSR);
    if (fault) {
        fault->fsr = fsr;
        fault->far_low = read_reg(s, REG_FAR_LOW);
        fault->far_high = read_reg(s, REG_FAR_HIGH);
        fault->syndrome = read_reg(s, REG_FSYNR0);
        fault->global_fsr = global_fsr;
    }
    /* CB_FSR bit 9 is set even on a fresh MSM8917 context. It is not
       in the board kernel's FSR_FAULT set. Retain raw diagnostics and
       treat every other context bit and every global bit as an error. */
    return (fsr & ~0x200u) | global_fsr;
}
