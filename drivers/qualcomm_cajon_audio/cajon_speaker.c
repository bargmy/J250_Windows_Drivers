/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "cajon_speaker.h"

typedef struct {
    uint16_t reg;
    uint8_t mask;
    uint8_t value;
    unsigned delay_us;
} RegisterUpdate;

/* Primary MI2S RX1 feeds RX3 MIX1 and the internal speaker DAC.
 * The caller enables the codec core clock before using this sequence.
 */
static const RegisterUpdate speaker_route[] = {
    {0x294, 0x01, 0x01, 0},     /* Mute RX3 during setup. */
    {0x224, 0x01, 0x01, 0},     /* Codec MCLK. */
    {0x228, 0x03, 0x03, 0},     /* PDM clocks. */
    {0x146, 0x30, 0x30, 0},     /* Master bias. */
    {0x046, 0x80, 0x80, 0},     /* Release codec reset. */
    {0x048, 0x0C, 0x0C, 0},     /* Codec top clocks. */
    {0x2A4, 0x01, 0x01, 0},     /* Select the board's 9.6 MHz MCLK. */
    {0x21C, 0x04, 0x04, 0},     /* Connection clock. */
    {0x04A, 0x84, 0x84, 0},     /* Digital and RX3 clocks. */
    {0x398, 0x07, 0x03, 0},     /* RX3 MIX1 input selects RX1. */
    {0x220, 0x04, 0x04, 0},     /* RX3 interpolator clock. */
    {0x193, 0x81, 0x81, 0},     /* Common RX DAC bias. */
    {0x049, 0x10, 0x10, 0},     /* Speaker analog clock. */
    {0x183, 0xFF, 0xA8, 0},     /* Cajon charge pump feedback. */
    {0x185, 0xFF, 0xA4, 0},     /* Cajon charge pump voltage control. */
    {0x1B3, 0xFF, 0x41, 0},     /* Cajon speaker bias. */
    {0x19E, 0x01, 0x01, 0},     /* Shared analog output bias. */
    {0x1B0, 0x83, 0x83, 0},     /* Speaker DAC. */
    {0x1B5, 0x01, 0x01, 1000},  /* Bias the speaker power stage. */
    {0x1B5, 0xE0, 0xE0, 1000},  /* Enable the power stage after bias. */
    {0x1B2, 0xEF, 0xE9, 1000}, /* Speaker PA enable and stock gain. */
};

_Static_assert(sizeof(speaker_route) / sizeof(speaker_route[0]) ==
               CAJON_SPEAKER_REGISTER_COUNT, "Speaker state length");

bool cajon_speaker_disable(CajonSpeaker *speaker)
{
    bool restored = true;
    if (speaker->applied == CAJON_SPEAKER_REGISTER_COUNT) {
        uint8_t rx3;
        if (!speaker->read(speaker->context, 0x294, &rx3) ||
            !speaker->write(speaker->context, 0x294, rx3 | 1))
            restored = false;
        speaker->delay_us(speaker->context, 1000);
    }
    while (speaker->applied) {
        unsigned index = --speaker->applied;
        const RegisterUpdate *update = &speaker_route[index];
        uint8_t current;
        if (!speaker->read(speaker->context, update->reg, &current) ||
            !speaker->write(speaker->context, update->reg,
                            (current & ~update->mask) | speaker->saved[index]))
            restored = false;
    }
    return restored;
}

bool cajon_speaker_enable(CajonSpeaker *speaker)
{
    if (speaker->applied)
        return false;
    for (unsigned index = 0; index < CAJON_SPEAKER_REGISTER_COUNT; ++index) {
        const RegisterUpdate *update = &speaker_route[index];
        uint8_t current;
        if (!speaker->read(speaker->context, update->reg, &current))
            goto failed;
        speaker->saved[index] = current & update->mask;
        ++speaker->applied;
        if (!speaker->write(speaker->context, update->reg,
                            (current & ~update->mask) | update->value))
            goto failed;
        if (update->delay_us)
            speaker->delay_us(speaker->context, update->delay_us);
    }
    uint8_t rx3;
    if (speaker->read(speaker->context, 0x294, &rx3) &&
        speaker->write(speaker->context, 0x294, rx3 & ~1))
        return true;

failed:
    cajon_speaker_disable(speaker);
    return false;
}
