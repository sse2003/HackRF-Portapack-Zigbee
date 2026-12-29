/*
 * Copyright (C) 2026 Zigbee RX external app authors
 *
 * Local message definitions for the Zigbee RX external app.
 *
 * This header is included by BOTH sides:
 *   - the M0 view (ui_zigbee_rx.cpp), and
 *   - the M4 baseband processor (proc_zigbee_rx.cpp),
 * and must NOT modify any stock firmware header: the stock
 * Message::ID enum ends at LrptRxBlock = 168 with MAX = 169, and the M0
 * MessageHandlerMap is a fixed std::array sized by that MAX whose send()
 * silently drops anything >= MAX. Therefore the stock slot 58 is reused:
 * it is duplicated in stock (FSKRxConfigure = BlePacket = 58) and the FSK RX
 * view cannot be open while Zigbee RX is running, so no live handler exists
 * in that slot. The M4 EventDispatcher routes ANY non-Shutdown id straight
 * to the active processor's on_message(), so both directions work unchanged
 * against the stock firmware.
 */

#ifndef __ZIGBEE_MESSAGES_H__
#define __ZIGBEE_MESSAGES_H__

#include <cstdint>

#include "spi_image.hpp"
#include "message.hpp"

namespace zigbee {

/* Local M4 image tag: the stock spi_image.hpp is intentionally NOT patched
 * (stock-compat build). The loader copies our bundled baseband from the
 * .ppma into m4_code and baseband::run_image() falls back to
 * m4_restore_bundled() when the tag is not found in SPI flash. */
constexpr portapack::spi_flash::image_tag_t kM4Tag{'P', 'Z', 'B', 'X'};

/* Stock Message::ID slot reused by this app (see note above). */
constexpr uint32_t kMessageId = 58;

/* Telemetry frames piggyback on the same slot: a ZigbeeFrameMessage with
 * length == 0xFF carries status fields in data[] (little-endian):
 *   data[0..3]  magic 0x5A425354 ("ZBST")
 *   data[4..7]  buffers processed since previous status
 *   data[8..11] peak |correlation| of the despreader in the window
 *   data[12..13] median |correlation| (noise floor estimate)
 *   data[14..15] mean sample amplitude proxy (sqrt of mean I^2+Q^2)
 *   data[16..20] custom_count, set1/set2 symbol counts, pipe_state, mode
 *   data[21..22] VU level 0..255 (20 ms peak envelope in dB over the ambient
 *                floor, 9..36 dB mapped to full scale)
 */
constexpr uint32_t kStatusMagic = 0x5A425354u;
constexpr uint8_t kStatusLength = 0xFF;

struct ZigbeeRxConfigureMessage : public Message {
    /* mode: 0 = auto (custom tables take priority when loaded),
     *       1 = custom tables only, 2 = standard + custom,
     *       3 = standard IEEE table only */
    ZigbeeRxConfigureMessage(
        const uint8_t channel,
        const uint8_t custom_count,
        const uint16_t* masks,
        const uint32_t* words, /* [2][16] */
        const uint8_t table_mode = 0)
        : Message{static_cast<Message::ID>(kMessageId)},
          channel{channel},
          custom_count{custom_count},
          mode{table_mode} {
        for (size_t ti = 0; ti < 2; ++ti) {
            mask[ti] = masks ? masks[ti] : 0;
            for (size_t i = 0; i < 16; ++i) {
                word[ti][i] = words ? words[ti * 16 + i] : 0;
            }
        }
    }

    uint8_t channel;
    uint8_t custom_count;
    uint8_t mode;
    uint16_t mask[2];
    uint32_t word[2][16];
};

/* u64 timestamp (us of baseband stream), channel, PSDU incl. 2-byte FCS.
 * Table-learning capture: on a CRC-FAIL Beacon Request (phy length 10 =
 * 24 symbols) sym_count is 24 and sym_words[] carries the raw 32-chip sign
 * word of every symbol (bit j = chip j, '1' = sc > 0). Otherwise sym_count
 * is 0 and sym_words must be ignored. */
struct ZigbeeFrameMessage : public Message {
    ZigbeeFrameMessage()
        : Message{static_cast<Message::ID>(kMessageId)} {
    }

    uint64_t timestamp_us;
    uint8_t channel;
    uint8_t length;
    uint8_t crc_ok;
    uint8_t quality;
    int16_t cfo_khz;
    uint8_t data[128];
    uint32_t sym_words[24];
    uint8_t sym_count;
};

} /* namespace zigbee */

#endif /*__ZIGBEE_MESSAGES_H__*/
