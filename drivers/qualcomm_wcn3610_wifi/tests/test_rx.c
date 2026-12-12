#include "wcnss_rx.h"
#include <assert.h>
#include <stdio.h>

static void fence(void *context)
{
    ++*(unsigned *)context;
}

static uint32_t registers[0x500 / 4];

static uint32_t read_register(void *context, uint32_t offset)
{
    (void)context;
    return registers[offset / 4];
}

static void write_register(void *context, uint32_t offset, uint32_t value)
{
    (void)context;
    registers[offset / 4] = value;
}

int main(void)
{
    struct wcnss_rx_ring ring = {0};
    struct wcnss_dxe_descriptor descriptors[2];
    static uint8_t buffers[2][2048];
    struct wcnss_dxe_mpdu mpdu;
    struct wcnss_bss bss;
    unsigned barriers = 0;
    assert(wcnss_rx_init(&ring, descriptors, 0x90000000, buffers[0],
                         0xfffff800, 2, 2048, 1, fence, &barriers) < 0);
    assert(wcnss_rx_init(&ring, descriptors, 0x90000000, buffers[0],
                         0x90001000, 2, 2048, 3, fence, &barriers) == 0);
    assert(descriptors[0].source == 4 && descriptors[1].destination == 0x90001800);
    assert(wcnss_rx_acquire(&ring, &mpdu, fence, &barriers) == 0);

    uint8_t *frame = buffers[0];
    frame[12] = 24;
    frame[13] = 76;
    frame[14] = 50;
    frame[15] = 0x80;
    frame[17] = 38;
    frame[76] = 0x80;
    frame[92] = 2;
    frame[109] = 100;
    descriptors[0].control &= ~1u;
    assert(wcnss_rx_acquire(&ring, &mpdu, fence, &barriers) == 1);
    assert(wcnss_bss_parse(&mpdu, 6, &bss) == 0 && bss.beacon_interval == 100);
    assert(wcnss_rx_acquire(&ring, &mpdu, fence, &barriers) == -2);
    assert(wcnss_rx_release(&ring, fence, &barriers) == 0 && ring.next == 1);
    assert(descriptors[0].control & 1);

    descriptors[1].control &= ~1u;
    assert(wcnss_rx_acquire(&ring, &mpdu, fence, &barriers) == -1);
    assert(wcnss_rx_release(&ring, fence, &barriers) == 0 && ring.next == 0);
    assert(wcnss_rx_release(&ring, fence, &barriers) < 0);
    assert(barriers == 8);
    const struct wcnss_dxe_io io = {&barriers,read_register,write_register,fence};
    assert(wcnss_rx_start(&io, &ring, 3, 0x90000000) < 0);
    registers[0] = 1;
    assert(wcnss_rx_start(&io, &ring, 1, 0x90000000) < 0);
    assert(wcnss_rx_start(&io, &ring, 3, 0x90000000) == 0);
    assert(registers[0x4dc / 4] == 0x90000000);
    assert(registers[0x4cc / 4] == 4 && (registers[0x4c0 / 4] & 1));
    registers[0x4c4 / 4] = 1;
    assert(wcnss_rx_stop(&io, 3) == 1 && registers[0x14 / 4] == 8);
    registers[0x4c4 / 4] = 0;
    assert(wcnss_rx_stop(&io, 3) == 0);
    puts("PASS DXE RX ownership, beacon decode, malformed completion and wrap");
}
