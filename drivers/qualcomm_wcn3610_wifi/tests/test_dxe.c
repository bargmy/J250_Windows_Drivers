#include "wcnss_dxe.h"
#include <assert.h>
#include <stdio.h>
int main(void)
{
    struct wcnss_dxe_descriptor ring[4];
    assert(wcnss_dxe_init_ring(ring, 4, 0x90000000) == 0);
    assert(ring[0].next == 0x90000020 && ring[3].next == 0x90000000);
    assert(wcnss_dxe_init_ring(ring, 4, 0xffffffc0) != 0);
    assert(wcnss_dxe_prepare_tx(&ring[0], 0x90001000, 256, 0x4c) == 0);
    assert(ring[0].source == 0x90001000 && ring[0].destination == 6);
    assert(ring[0].transfer_size == 256 && ring[0].control == 0x4c);
    assert(wcnss_dxe_prepare_tx(&ring[0], 0xfffffff0, 256, 0x4c) != 0);
    assert(wcnss_dxe_prepare_tx(&ring[0], 0x90001000, 256, 0x4d) != 0);
    ring[0].control |= 1;
    assert(wcnss_dxe_prepare_tx(&ring[0], 0x90001000, 256, 0x4c) != 0);
    assert(wcnss_dxe_prepare_rx(&ring[1], 0x90002000, 2048, 1, 0x2e) == 0);
    assert(ring[1].source == 11 && ring[1].destination == 0x90002000);
    assert(wcnss_dxe_prepare_rx(&ring[2], 0x90003000, 2048, 3, 0x2e) == 0);
    assert(ring[2].source == 4 && ring[2].destination == 0x90003000);
    assert(wcnss_dxe_prepare_rx(&ring[2], 0x90003000, 2048, 2, 0x2e) != 0);
    assert(wcnss_dxe_prepare_rx(&ring[2], 0x90003000, 2048, 3, 0x6e) != 0);
    uint8_t rx[140] = {0};
    struct wcnss_dxe_mpdu mpdu;
    rx[12] = 24;
    rx[13] = 76;
    rx[15] = 0x80;
    rx[14] = 50;
    rx[17] = 40;
    assert(wcnss_dxe_rx_mpdu(rx, sizeof(rx), &mpdu) == 0);
    assert(mpdu.header == rx + 76 && mpdu.payload == rx + 101);
    assert(mpdu.header_size == 24 && mpdu.payload_size == 16);
    assert(wcnss_dxe_rx_mpdu(rx, 116, &mpdu) != 0);
    rx[19] = 1;
    assert(wcnss_dxe_rx_mpdu(rx, sizeof(rx), &mpdu) != 0);
    puts("PASS DXE ring wrap, DMA bounds and descriptor ownership");
}
