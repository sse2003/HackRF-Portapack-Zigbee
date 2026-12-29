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
#include "string_format.hpp"
#include "message.hpp"
#include "zigbee_messages.hpp"

#include "zigbee_tables.hpp"

#include <array>

namespace ui::external_app::zigbee_rx {

/* NB (stock-compat build): every helper of this view is a class member so
 * that its mangled name - and the string literals it references (GCC names
 * their sections .rodata.<function>.str1.1) - matches the external.ld
 * capture pattern *ui*external_app*zigbee_rx* and is therefore linked into
 * the .ppma app region instead of the firmware image. Avoids std::list /
 * RecentEntries / std::string operator+ chains, which would emit new weak
 * symbols into the shared firmware .text and shift every address in it. */

/* table row text with verdict color: CRC OK = green, CRC BAD = red */
class ColoredText : public Text {
   public:
    ColoredText() : Text{} {
    }
    ColoredText(Rect parent_rect) : Text{parent_rect, {}} {
    }
    void set_color(const Color c) {
        Color cc = c; /* r()/g()/b() are non-const accessors */
        if (color_.r() != cc.r() || color_.g() != cc.g() || color_.b() != cc.b()) {
            color_ = cc;
            set_dirty();
        }
    }
    void paint(Painter& painter) override {
        const auto rect = screen_rect();
        const auto st = style();
        painter.fill_rectangle(rect, st.background);
        painter.draw_string(
            rect.location(), st.font, color_, st.background, text);
    }

   private:
    Color color_{Color::white()};
};

/* narrow horizontal RF-level bar, top right: green body, red end zone */
class LevelBar : public Widget {
   public:
    LevelBar(Rect parent_rect) : Widget{parent_rect} {
    }
    void set_level(const uint32_t v) {
        const uint32_t target = (v > 255u) ? 255u : v;
        uint32_t nv = target;
        if (target < level_) {
            /* Fast attack, smooth decay. Telemetry now arrives at ~50 Hz;
             * closing 25% of the gap (+2) per update gives a ~0.3 s fall
             * from full scale, so short Zigbee packets stay visible as
             * lively VU blips instead of jumping or lingering for seconds. */
            const uint32_t d = level_ - target;
            const uint32_t step = (d >> 2) + 2u;
            nv = (step >= d) ? target : (level_ - step);
        }
        if (nv != level_) {
            level_ = nv;
            set_dirty();
        }
    }
    void paint(Painter& painter) override {
        const auto rect = screen_rect();
        /* A dirty child is repainted alone: the parent is NOT redrawn behind
         * it (see Painter::paint_widget). Without wiping the interior here
         * the pixels of every previous, longer fill stay on screen and the
         * bar can only grow - it never falls back when the signal drops. */
        painter.fill_rectangle(rect, Color::black());
        painter.draw_rectangle(rect, Color::dark_grey());
        const uint32_t w = (uint32_t)rect.width() - 2u;
        const uint32_t fill = w * level_ / 255u;
        const uint32_t cap = w * 4u / 5u; /* right 20% of scale = red zone */
        const uint32_t green = (fill < cap) ? fill : cap;
        const Coord y = (Coord)(rect.top() + 1);
        const Dim h = (Dim)(rect.height() - 2u);
        if (green) {
            painter.fill_rectangle(
                {(Coord)(rect.left() + 1), y, (Dim)green, h}, Color::green());
        }
        if (fill > cap) {
            painter.fill_rectangle(
                {(Coord)(rect.left() + 1 + (int)cap),
                 y,
                 (Dim)(fill - cap),
                 h},
                Color::red());
        }
    }

   private:
    uint32_t level_{0};
};

/* small bottom-right build stamp (default 8x16 font, readable) */
class SmallText : public Widget {
   public:
    SmallText(Rect parent_rect) : Widget{parent_rect} {
    }
    void set(const char* const s) {
        uint8_t i = 0;
        for (; s[i] && i < (sizeof(buf_) - 1u); ++i) {
            buf_[i] = s[i];
        }
        buf_[i] = 0;
        set_dirty();
    }
    void paint(Painter& painter) override {
        painter.draw_string(
            screen_rect().location(),
            style().font,
            Color::light_grey(),
            Color::black(),
            buf_);
    }

   private:
    char buf_[24]{};
};

class ZigbeeRxView : public View {
   public:
    ZigbeeRxView(NavigationView& nav);
    ~ZigbeeRxView();

    void focus() override;
    std::string title() const override { return "Zigbee RX"; }

    ZigbeeRxView(const ZigbeeRxView&) = delete;
    ZigbeeRxView(ZigbeeRxView&&) = delete;
    ZigbeeRxView& operator=(const ZigbeeRxView&) = delete;
    ZigbeeRxView& operator=(ZigbeeRxView&&) = delete;

   private:
    static constexpr uint8_t kLearnHam = 6; /* tolerance, as in the demod ref */
    static constexpr size_t kRows = 8;      /* frame log lines */

    /* --- formatting helpers (char buffers, no std::string ops) --- */
    static uint8_t fmt_dec(char* dst, uint32_t v);
    static void put_hex2(char* dst, uint8_t v);
    static uint16_t crc_kermit(uint16_t crc, uint8_t b);
    static uint8_t popcnt32(uint32_t v);
    static int32_t hamming32(uint32_t a, uint32_t b);
    static int8_t val_find(const uint32_t* val_w, uint8_t n, uint32_t w);
    static int8_t val_sym(
        const uint32_t* val_w, const int8_t* val_s, uint8_t n, uint32_t w);
    static rf::Frequency channel_freq(uint8_t ch);

    /* --- chip-table learning (port of zigbee_demod.py solve_beacon_all) --- */
    bool solve_beacon(const uint32_t words[24]);
    void learn_frame(const uint32_t words[24]);
    void apply_learned();
    void revert_learned();

    void on_frame(const zigbee::ZigbeeFrameMessage* const msg);
    void on_status(const zigbee::ZigbeeFrameMessage* const msg);
    void on_framesync();
    void restart_baseband();
    void send_config();
    void update_stats();
    void add_log_row(uint8_t channel, uint8_t length, bool ok, const uint8_t* data);
    void render_rows();

    struct LogRow {
        char time_str[6]{}; /* "HH:MM" */
        uint8_t channel{0};
        uint8_t length{0};
        bool ok{false};
        uint8_t hex[6]{}; /* first frame bytes */
    };

    NavigationView& nav_;
    RxRadioState radio_state_{
        2405000000 /* frequency */,
        4000000 /* bandwidth */,
        4000000 /* sampling rate */,
        ReceiverModel::Mode::SpectrumAnalysis};
    app_settings::SettingsManager settings_{
        "rx_zigbee", app_settings::Mode::RX};

    uint8_t channel_{11};
    uint8_t mode_{0}; /* 0 auto / 1 custom / 2 both / 3 std */
    uint32_t ok_cnt_{0};
    uint32_t bad_cnt_{0};

    /* fixed-size frame log, newest first */
    LogRow log_[kRows]{};
    size_t log_count_{0};

    /* learned chip table (RAM only, rebuilt via the Beacon Request solver) */
    uint32_t learn_w_[16]{};    /* symbol -> chip word */
    uint16_t learn_mask_{0};    /* bit s = learn_w_[s] confirmed */
    uint32_t learn_frames_{0};  /* learning captures analysed */
    bool learn_applied_{false}; /* learned table pushed to the M4 */
    bool cand_valid_{false};    /* first solution held for confirmation */
    uint8_t learn_fail_{0};     /* solver failures since the apply */
    uint8_t status_div_{0};     /* throttle for the text_status line (~10 Hz) */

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
        "CH:"};
    OptionsField field_channel{
        {UI_POS_X(3), UI_POS_Y(1)},
        3,
        {}};
    /* Row 1 layout must not overlap: a Text::set() only dirties itself and
     * Text::paint() fills its ENTIRE rect with the background colour, so an
     * oversized stats rect was wiping the T: label, the table selector and
     * the level bar on every received frame.  x: CH:0..24, chan 24..48,
     * stats 48..144 (12 chars), T: 144..160, table 160..192, bar 192..240. */
    Text text_stats{
        {UI_POS_X(6), UI_POS_Y(1), UI_POS_WIDTH(12), 16},
        "OK:0 BAD:0"};
    Text text_tbl_label{
        {UI_POS_X(18), UI_POS_Y(1), 2 * 8, 16},
        "T:"};
    OptionsField field_table{
        {UI_POS_X(20), UI_POS_Y(1)},
        4,
        {}};

    /* live baseband telemetry + learning progress */
    Text text_status{
        {UI_POS_X(0), UI_POS_Y(2), UI_POS_WIDTH(30), 16},
        "B0 N0 P0 A0 L0 F0 M0"};

    std::array<ColoredText, kRows> rows_{};

    /* narrow VU-style RF level bar, right side of the stats row
     * (top-right Y0..16 is occupied by the system icons) */
    LevelBar level_bar{
        {UI_POS_X(24), UI_POS_Y(1), UI_POS_WIDTH(6), 16}};

    /* build stamp, bottom right (default 8x16 font, readable) */
    SmallText text_version{
        {screen_width - 164, screen_height - 36, 160, 16}};

    Button button_clear{
        {UI_POS_X(0), screen_height - 24, UI_POS_WIDTH(6), 24},
        "Clear"};

    MessageHandlerRegistration message_handler_frame{
        static_cast<Message::ID>(zigbee::kMessageId),
        [this](Message* const p) {
            const auto message = static_cast<const zigbee::ZigbeeFrameMessage*>(p);
            this->on_frame(message);
        }};

    /* сторожевой таймер: если телеметрия M4 пропала (>5 с), перезапустить
     * baseband (DMA/поток M4 может зависнуть после ошибки - сам не оживает) */
    uint32_t framesync_since_status_{0};
    MessageHandlerRegistration message_handler_framesync{
        Message::ID::DisplayFrameSync,
        [this](const Message* const) {
            this->on_framesync();
        }};
};

} /* namespace ui::external_app::zigbee_rx */

#endif /*__UI_ZIGBEE_RX_H__*/
