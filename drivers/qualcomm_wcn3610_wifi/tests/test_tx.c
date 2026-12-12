#include "wcnss_tx.h"
#include <assert.h>
#include <stdio.h>

static void fence(void *context)
{
    ++*(unsigned *)context;
}

int main(void)
{
    struct wcnss_dxe_descriptor descriptors[4];
    struct wcnss_tx_ring ring;
    unsigned barriers = 0;
    size_t first = 99;
    assert(wcnss_tx_init(&ring, descriptors, 4, 0x90000000, 4) == 0);
    assert(wcnss_tx_queue(&ring, 0x90001000, 48, 0xfffffff0, 256, fence, &barriers) < 0);
    assert(ring.pending == 0 && descriptors[0].control == 0);
    assert(wcnss_tx_queue(&ring, 0x90001000, 48, 0x90002000, 256, fence, &barriers) == 0);
    assert((descriptors[0].control & 9) == 1 && (descriptors[1].control & 9) == 9);
    assert(wcnss_tx_queue(&ring, 0x90003000, 48, 0x90004000, 256, fence, &barriers) == 0);
    assert(ring.produce == 0 && ring.pending == 2);
    assert(wcnss_tx_queue(&ring, 0x90003000, 48, 0x90004000, 256, fence, &barriers) == 1);
    descriptors[0].control &= ~1u;
    assert(wcnss_tx_reclaim(&ring, &first, fence, &barriers) == 0 && first == 99);
    descriptors[1].control &= ~1u;
    assert(wcnss_tx_reclaim(&ring, &first, fence, &barriers) == 1 && first == 0);
    descriptors[2].control &= ~1u;
    descriptors[3].control &= ~1u;
    assert(wcnss_tx_reclaim(&ring, &first, fence, &barriers) == 1 && first == 2);
    assert(ring.consume == 0 && ring.pending == 0 && barriers == 8);
    puts("PASS DXE TX fragment ownership, ring full, completion and wrap");
}
