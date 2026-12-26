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

#ifndef __UI_ZIGBEE_RX_H__
#define __UI_ZIGBEE_RX_H__

#include "ui.hpp"
#include "ui_navigation.hpp"
#include "ui_receiver.hpp"
#include "ui_freq_field.hpp"
#include "app_settings.hpp"
#include "radio_state.hpp"
#include "recent_entries.hpp"
#include "string_format.hpp"
#include "message.hpp"
#include "zigbee_messages.hpp"

#include "zigbee_tables.hpp"

namespace ui::external_app::zigbee_rx {

/* String constants pinned into the app section: reading them through the
 * stock firmware's flash .rodata would yield garbage (different layout). */
#define ZB_RODATA __attribute__((section(".rodata._ZN2ui16external_app8zigbee_rx10stringsEv")))
ZB_RODATA static const char kTitleStr[] = "Zigbee RX";
ZB_RODATA static const char kStatsFmtOk[] = "OK:";
ZB_RODATA static const char kStatsFmtBad[] = " BAD:";
ZB_RODATA static const char kChLabel[] = "CH:";
ZB_RODATA static const char kClearStr[] = "Clear";
ZB_RODATA static const char kDrawOk[] = "OK ";
ZB_RODATA static const char kDrawBad[] = "BAD";

struct ZigbeeFrameEntry {
    using Key = uint32_t;

    static constexpr Key invalid_key = 0;

    Key serial{};
    char time_str[6]{}; /* "HH:MM" */
    uint8_t channel{0};
    uint8_t length{0};
    bool crc_ok{false};
    uint8_t hex[6]{}; /* first bytes of the frame */

    Key key() const { return serial; }
};

using ZigbeeFrameEntries = RecentEntries<ZigbeeFrameEntry>;

class ZigbeeRxView : public View {
   public:
    ZigbeeRxView(NavigationView& nav);
    ~ZigbeeRxView();

    void focus() override;

    std::string title() const override { return kTitleStr; };

    ZigbeeRxView(const ZigbeeRxView&) = delete;
    ZigbeeRxView(ZigbeeRxView&&) = delete;
    ZigbeeRxView& operator=(const ZigbeeRxView&) = delete;
    ZigbeeRxView& operator=(ZigbeeRxView&&) = delete;

   private:
    void on_frame(const zigbee::ZigbeeFrameMessage* const msg);
    void on_status(const zigbee::ZigbeeFrameMessage* const msg);
    void send_config();

    NavigationView& nav_;
    RxRadioState radio_state_{
        2405000000 /* frequency */,
        4000000 /* bandwidth */,
        4000000 /* sampling rate */,
        ReceiverModel::Mode::SpectrumAnalysis};
    app_settings::SettingsManager settings_{
        "rx_zigbee", app_settings::Mode::RX};

    uint8_t channel_{11};
    uint32_t ok_cnt_{0};
    uint32_t bad_cnt_{0};
    uint32_t serial_{1};

    RFAmpField field_rf_amp{
        {13 * 8, UI_POS_Y(0)}};
    LNAGainField field_lna{
        {15 * 8, UI_POS_Y(0)}};
    VGAGainField field_vga{
        {18 * 8, UI_POS_Y(0)}};

    RxFrequencyField field_frequency{
        {UI_POS_X(0), UI_POS_Y(0)},
        nav_};

    Text text_ch_label{
        {UI_POS_X(0), UI_POS_Y(1), 3 * 8, 16},
        kChLabel};
    OptionsField field_channel{
        {UI_POS_X(3), UI_POS_Y(1)},
        3,
        {}};
    Text text_stats{
        {UI_POS_X(8), UI_POS_Y(1), UI_POS_WIDTH_REMAINING(8), 16},
        "OK:0 BAD:0"};

    /* live baseband telemetry (buffers / noise floor / despreader peak) */
    Text text_status{
        {UI_POS_X(0), UI_POS_Y(2), UI_POS_WIDTH(30), 16},
        "B0 N0 P0"};

    RecentEntriesColumns frame_columns{{
        {"Time", 5},
        {"CH", 2},
        {"Len", 3},
        {"CRC", 3},
        {"Data", 0},
    }};
    ZigbeeFrameEntries entries_{};
    RecentEntriesView<ZigbeeFrameEntries> frame_view{frame_columns, entries_};

    Button button_clear{
        {UI_POS_X(0), screen_height - 24, UI_POS_WIDTH(6), 24},
        kClearStr};

    MessageHandlerRegistration message_handler_frame{
        static_cast<Message::ID>(zigbee::kMessageId),
        [this](Message* const p) {
            const auto message = static_cast<const zigbee::ZigbeeFrameMessage*>(p);
            this->on_frame(message);
        }};
};

} /* namespace ui::external_app::zigbee_rx */

#endif /*__UI_ZIGBEE_RX_H__*/
