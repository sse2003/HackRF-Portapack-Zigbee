/*
 * Copyright (C) 2026 Zigbee RX external app authors
 *
 * This file is part of PortaPack.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2, or (at your option)
 * any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; see the COPYING file.  If not, write to
 * the Free Software Foundation, Inc., 51 Franklin Street,
 * Boston, MA 02110-1301, USA.
 */

#include "ui_zigbee_rx.hpp"

#include "rtc_time.hpp"
#include "baseband_api.hpp"
#include "portapack_shared_memory.hpp"
#include "lpc43xx_cpp.hpp"

#include <ch.h>

using namespace portapack;

namespace ui::external_app::zigbee_rx {

namespace {

rf::Frequency channel_freq(const uint8_t channel) {
    return 2405000000ll + (uint32_t)(channel - 11) * 5000000ll;
}

}  // namespace

void ZigbeeRxView::focus() {
    field_frequency.focus();
}

ZigbeeRxView::ZigbeeRxView(NavigationView& nav)
    : nav_{nav} {
    baseband::run_image(zigbee::kM4Tag);

    add_children({
        &field_rf_amp,
        &field_lna,
        &field_vga,
        &field_frequency,
        &text_ch_label,
        &field_channel,
        &text_stats,
        &text_status,
        &frame_view,
        &button_clear,
    });

    for (uint8_t ch = 11; ch <= 26; ++ch) {
        field_channel.options().emplace_back(to_string_dec_uint(ch), ch);
    }
    field_channel.set_by_value(channel_);

    frame_view.set_parent_rect({0, 3 * 16, screen_width, UI_POS_HEIGHT_REMAINING(2) - 26 - 16});

    field_channel.on_change = [this](size_t, int32_t v) {
        channel_ = (uint8_t)v;
        field_frequency.set_value(channel_freq(channel_));
        send_config();
    };

    /* manual frequency edits: resync the channel indicator */
    field_frequency.updated = [this](rf::Frequency f) {
        uint8_t ch = (uint8_t)((f - 2405000000ll) / 5000000ll + 11);
        if (ch < 11) {
            ch = 11;
        }
        if (ch > 26) {
            ch = 26;
        }
        if (ch != channel_) {
            channel_ = ch;
            field_channel.set_by_value(ch);
        }
        send_config();
    };

    button_clear.on_select = [this](Button&) {
        entries_.clear();
        ok_cnt_ = 0;
        bad_cnt_ = 0;
        text_stats.set(kStatsFmtOk + std::string(1, '0') + kStatsFmtBad + std::string(1, '0'));
        frame_view.set_dirty();
    };

    send_config();
    receiver_model.enable();
}

/* Local configuration message: uses the stock M0->M4 mailbox mechanism
 * directly (shared_memory.baseband_message + M0APPTXEVENT interrupt), so no
 * firmware-side helper function is required - keeps the app stock-compat.
 * The M4 EventDispatcher routes any non-Shutdown id to the active
 * processor's on_message(), where our id is recognized. */
void ZigbeeRxView::send_config() {
    zigbee::ZigbeeRxConfigureMessage message{
        channel_,
        zigbee_tables::kCustomCount,
        zigbee_tables::kMasks,
        &zigbee_tables::kWords[0][0]};

    shared_memory.baseband_message = &message;
    creg::m0apptxevent::assert_event();

    /* wait for the M4 to copy the message (matches firmware send_message) */
    for (unsigned count = 1000; count && shared_memory.baseband_message; --count) {
        chThdSleepMilliseconds(1);
    }
}

void ZigbeeRxView::on_frame(const zigbee::ZigbeeFrameMessage* const msg) {
    if (msg->length == zigbee::kStatusLength) {
        on_status(msg);
        return;
    }
    if (msg->crc_ok) {
        ++ok_cnt_;
    } else {
        ++bad_cnt_;
    }
    text_stats.set(kStatsFmtOk + to_string_dec_uint(ok_cnt_) +
                   kStatsFmtBad + to_string_dec_uint(bad_cnt_));

    entries_.emplace_front();
    entries_.front() = ZigbeeFrameEntry{};
    auto& entry = entries_.front();
    entry.serial = serial_++;
    rtc::RTC t{};
    rtc_time::now(t);
    entry.time_str[0] = '0' + (char)((t.hour() / 10) % 10);
    entry.time_str[1] = '0' + (char)(t.hour() % 10);
    entry.time_str[2] = ':';
    entry.time_str[3] = '0' + (char)((t.minute() / 10) % 10);
    entry.time_str[4] = '0' + (char)(t.minute() % 10);
    entry.time_str[5] = 0;
    entry.channel = msg->channel;
    entry.length = msg->length;
    entry.crc_ok = msg->crc_ok != 0;
    const uint8_t n = (msg->length < sizeof(entry.hex)) ? msg->length : sizeof(entry.hex);
    for (uint8_t i = 0; i < n; ++i) {
        entry.hex[i] = msg->data[i];
    }

    truncate_entries(entries_, 32);
    frame_view.set_dirty();
}

void ZigbeeRxView::on_status(const zigbee::ZigbeeFrameMessage* const msg) {
    const uint32_t magic = (uint32_t)msg->data[0] |
                           ((uint32_t)msg->data[1] << 8) |
                           ((uint32_t)msg->data[2] << 16) |
                           ((uint32_t)msg->data[3] << 24);
    if (magic != zigbee::kStatusMagic) {
        return;
    }
    const uint32_t bufs = (uint32_t)msg->data[4] |
                          ((uint32_t)msg->data[5] << 8) |
                          ((uint32_t)msg->data[6] << 16) |
                          ((uint32_t)msg->data[7] << 24);
    const uint32_t peak = (uint32_t)msg->data[8] |
                          ((uint32_t)msg->data[9] << 8) |
                          ((uint32_t)msg->data[10] << 16) |
                          ((uint32_t)msg->data[11] << 24);
    const uint16_t noise = (uint16_t)msg->data[12] | ((uint16_t)msg->data[13] << 8);
    const uint16_t level = (uint16_t)msg->data[14] | ((uint16_t)msg->data[15] << 8);
    const uint8_t tables = msg->data[16];   /* embedded custom tables */
    const uint8_t t1_syms = msg->data[17];  /* symbols known in table 1 */
    const uint8_t state = msg->data[19];    /* baseband pipe state */

    std::string line = "B";
    line += to_string_dec_uint(bufs);
    line += " N";
    line += to_string_dec_uint(noise);
    line += " P";
    line += to_string_dec_uint(peak);
    line += " A";
    line += to_string_dec_uint(level);
    /* symbol bar proportional to level (safe push_back only) */
    const uint8_t nbars = (uint8_t)(level / 10u);
    line += ' ';
    for (uint8_t b = 0; b < nbars && b < 12; ++b) {
        line += '#';
    }
    /* table registration status: T<embedded>/<known-syms-table1> S<pipe> */
    line += " T";
    line += to_string_dec_uint(tables);
    line += '/';
    line += to_string_dec_uint(t1_syms);
    line += " S";
    line += to_string_dec_uint(state);
    text_status.set(line);
}

ZigbeeRxView::~ZigbeeRxView() {
    receiver_model.disable();
    baseband::shutdown();
}

}  // namespace ui::external_app::zigbee_rx

namespace ui {

template <>
void RecentEntriesTable<ui::external_app::zigbee_rx::ZigbeeFrameEntries>::draw(
    const Entry& entry,
    const Rect& target_rect,
    Painter& painter,
    const Style& style,
    ui::RecentEntriesColumns&) {
    std::string line{entry.time_str};
    line += ' ';
    line += to_string_dec_uint(entry.channel, 2, ' ');
    line += ' ';
    line += to_string_dec_uint(entry.length, 3, ' ');
    line += ' ';
    line += entry.crc_ok ? ui::external_app::zigbee_rx::kDrawOk
                         : ui::external_app::zigbee_rx::kDrawBad;
    line += ' ';
    for (uint8_t i = 0; i < sizeof(entry.hex); ++i) {
        if (i >= entry.length) {
            break;
        }
        if (i) {
            line += ' ';
        }
        line += to_string_hex(entry.hex[i], 2);
    }
    line.resize(target_rect.width() / 8, ' ');
    painter.draw_string(target_rect.location(), style, line);
}

}  // namespace ui
