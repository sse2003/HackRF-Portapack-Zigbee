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
#include <cstring>

using namespace portapack;

namespace ui::external_app::zigbee_rx {

/* ------------------------------------------------------------------ */
/* formatting helpers (stock-compat: pure char buffers)               */
/* ------------------------------------------------------------------ */

uint8_t ZigbeeRxView::fmt_dec(char* dst, uint32_t v) {
    char tmp[12];
    uint8_t n = 0;
    do {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v);
    for (uint8_t i = 0; i < n; ++i) {
        dst[i] = tmp[n - 1u - i];
    }
    return n;
}

void ZigbeeRxView::put_hex2(char* dst, uint8_t v) {
    static const char hex[] = "0123456789ABCDEF";
    dst[0] = hex[(v >> 4) & 0xF];
    dst[1] = hex[v & 0xF];
}

uint16_t ZigbeeRxView::crc_kermit(uint16_t crc, uint8_t b) {
    /* CRC-16/KERMIT poly 0x8408 LSB-first, init 0 (same as the M4 side) */
    uint16_t c = (uint16_t)(crc ^ b);
    for (uint8_t k = 0; k < 8; ++k) {
        c = (c & 1) ? (uint16_t)((c >> 1) ^ 0x8408) : (uint16_t)(c >> 1);
    }
    return c;
}

uint8_t ZigbeeRxView::popcnt32(uint32_t v) {
    /* SWAR popcount - no libgcc __popcounthsi2 call (would add a new
     * symbol to the shared firmware .text) */
    v = v - ((v >> 1) & 0x55555555u);
    v = (v & 0x33333333u) + ((v >> 2) & 0x33333333u);
    v = (v + (v >> 4)) & 0x0F0F0F0Fu;
    return (uint8_t)((v * 0x01010101u) >> 24);
}

int32_t ZigbeeRxView::hamming32(uint32_t a, uint32_t b) {
    return (int32_t)popcnt32(a ^ b);
}

int8_t ZigbeeRxView::val_find(const uint32_t* val_w, uint8_t n, uint32_t w) {
    /* index of word w in the val map, or -1 */
    for (uint8_t i = 0; i < n; ++i) {
        if (val_w[i] == w) {
            return (int8_t)i;
        }
    }
    return -1;
}

int8_t ZigbeeRxView::val_sym(const uint32_t* val_w, const int8_t* val_s, uint8_t n, uint32_t w) {
    /* symbol mapped to word w, or -1 */
    const int8_t i = val_find(val_w, n, w);
    return (i >= 0) ? val_s[i] : (int8_t)-1;
}

rf::Frequency ZigbeeRxView::channel_freq(uint8_t ch) {
    return 2405000000ll + (uint32_t)(ch - 11u) * 5000000ll;
}

/* ------------------------------------------------------------------ */
/* view                                                               */
/* ------------------------------------------------------------------ */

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
        &text_tbl_label,
        &field_table,
        &text_status,
        &level_bar,
        &text_version,
        &button_clear,
    });

    text_version.set(__DATE__ " " __TIME__);

    OptionsField::options_t ch_opts{};
    for (uint8_t ch = 11; ch <= 26; ++ch) {
        ch_opts.emplace_back(OptionsField::option_t{
            to_string_dec_uint(ch), static_cast<int32_t>(ch)});
    }
    field_channel.set_options(ch_opts);
    field_channel.set_by_value(channel_);

    field_table.set_options({
        {"AUTO", 0},
        {"CUS", 1},
        {"BOTH", 2},
        {"STD", 3},
    });
    field_table.set_by_value(mode_);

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

    field_table.on_change = [this](size_t, int32_t v) {
        mode_ = (uint8_t)v;
        send_config();
    };

    button_clear.on_select = [this](Button&) {
        ok_cnt_ = 0;
        bad_cnt_ = 0;
        log_count_ = 0;
        render_rows();
        update_stats();
    };

    for (size_t i = 0; i < kRows; ++i) {
        rows_[i].set_parent_rect(
            {0, (3 + (int)i) * 16, screen_width, 16});
        add_child(&rows_[i]);
    }

    send_config();
    receiver_model.enable();
}

/* Local configuration message: uses the stock M0->M4 mailbox mechanism
 * directly (shared_memory.baseband_message + M0APPTXEVENT interrupt).
 * With an applied learned table, custom slot 1 carries the learned words
 * and slot 2 is disabled, so the wrong embedded table cannot steal sync. */
void ZigbeeRxView::send_config() {
    uint16_t masks[2];
    uint32_t words[32];
    if (learn_applied_) {
        masks[0] = learn_mask_;
        masks[1] = 0;
        for (uint8_t s = 0; s < 16; ++s) {
            words[s] = learn_w_[s];
            words[16 + s] = 0;
        }
    } else {
        masks[0] = zigbee_tables::kMasks[0];
        masks[1] = zigbee_tables::kMasks[1];
        for (uint8_t i = 0; i < 16; ++i) {
            words[i] = zigbee_tables::kWords[0][i];
            words[16 + i] = zigbee_tables::kWords[1][i];
        }
    }

    zigbee::ZigbeeRxConfigureMessage message{
        channel_,
        learn_applied_ ? 1 : zigbee_tables::kCustomCount,
        masks,
        words,
        mode_};

    /* baseband::run_image() already waits for shared_memory.baseband_ready
     * before returning, so the M4 is ready to receive messages here.  Do NOT
     * sleep 2 s on the UI thread: send_config() is called on every channel /
     * frequency / table change and on automatic learn apply/revert, and that
     * unconditional sleep froze the whole interface for seconds each time.
     * Keep a short retry in case the M4 is momentarily busy (DMA buffer
     * processing); an ack normally arrives in ~1 ms. */
    for (unsigned attempt = 0; attempt < 5; ++attempt) {
        shared_memory.baseband_message = &message;
        creg::m0apptxevent::assert_event();

        unsigned count = 50;
        for (; count && shared_memory.baseband_message; --count) {
            chThdSleepMilliseconds(1);
        }
        if (!shared_memory.baseband_message) {
            break;                              // M4 подтвердил приём конфига
        }
        chThdSleepMilliseconds(20);             // M4 занят — повторить
    }
}

void ZigbeeRxView::update_stats() {
    char buf[32];
    uint8_t p = 0;
    memcpy(buf + p, "OK:", 3);
    p += 3;
    p += fmt_dec(buf + p, ok_cnt_);
    buf[p++] = ' ';
    memcpy(buf + p, "BAD:", 4);
    p += 4;
    p += fmt_dec(buf + p, bad_cnt_);
    buf[p] = 0;
    text_stats.set(buf);
}

/* ------------------------------------------------------------------ */
/* frame log (fixed rows, newest first)                               */
/* ------------------------------------------------------------------ */

void ZigbeeRxView::add_log_row(
    uint8_t channel,
    uint8_t length,
    bool ok,
    const uint8_t* data) {
    if (log_count_ < kRows) {
        ++log_count_;
    }
    /* shift down by one */
    for (size_t i = kRows - 1u; i > 0; --i) {
        log_[i] = log_[i - 1u];
    }
    LogRow& r = log_[0];
    rtc::RTC t{};
    rtc_time::now(t);
    r.time_str[0] = (char)('0' + (char)((t.hour() / 10) % 10));
    r.time_str[1] = (char)('0' + (char)(t.hour() % 10));
    r.time_str[2] = ':';
    r.time_str[3] = (char)('0' + (char)((t.minute() / 10) % 10));
    r.time_str[4] = (char)('0' + (char)(t.minute() % 10));
    r.time_str[5] = 0;
    r.channel = channel;
    r.length = length;
    r.ok = ok;
    const uint8_t n = (length < sizeof(r.hex)) ? length : (uint8_t)sizeof(r.hex);
    for (uint8_t i = 0; i < n; ++i) {
        r.hex[i] = data[i];
    }
}

void ZigbeeRxView::render_rows() {
    char line[36];
    for (size_t i = 0; i < kRows; ++i) {
        if (i >= log_count_) {
            rows_[i].set("");
            continue;
        }
        const LogRow& r = log_[i];
        uint8_t p = 0;
        memcpy(line + p, r.time_str, 4);
        p += 4;
        line[p++] = ' ';
        p += fmt_dec(line + p, r.channel);
        line[p++] = ' ';
        p += fmt_dec(line + p, r.length);
        line[p++] = ' ';
        for (uint8_t b = 0; b < sizeof(r.hex); ++b) {
            put_hex2(line + p, r.hex[b]);
            p += 2;
            line[p++] = ' ';
        }
        line[p] = 0;
        rows_[i].set(line);
        rows_[i].set_color(r.ok ? Color::green() : Color::red());
    }
}

/* ------------------------------------------------------------------ */
/* messages                                                           */
/* ------------------------------------------------------------------ */

void ZigbeeRxView::on_frame(const zigbee::ZigbeeFrameMessage* const msg) {
    framesync_since_status_ = 0;
    if (msg->length == zigbee::kStatusLength) {
        on_status(msg);
        return;
    }
    if (msg->crc_ok) {
        ++ok_cnt_;
    } else {
        ++bad_cnt_;
        if (msg->sym_count == 24) {
            learn_frame(msg->sym_words);
        }
    }
    update_stats();
    if (msg->length >= 8) {
        add_log_row(msg->channel, msg->length, msg->crc_ok != 0, msg->data);
        render_rows();
    }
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
    const uint16_t pk_lvl =
        (uint16_t)msg->data[21] | ((uint16_t)msg->data[22] << 8);
    /* bar follows every 50 Hz status; the text line is refreshed at ~10 Hz
     * (its numbers change slowly and each Text::set allocates + repaints) */
    level_bar.set_level(pk_lvl);
    if (++status_div_ < 5) {
        return;
    }
    status_div_ = 0;

    char buf[48];
    uint8_t p = 0;
    memcpy(buf + p, "B", 1);
    p += 1;
    p += fmt_dec(buf + p, bufs);
    memcpy(buf + p, " N", 2);
    p += 2;
    p += fmt_dec(buf + p, noise);
    memcpy(buf + p, " P", 2);
    p += 2;
    p += fmt_dec(buf + p, peak >> 11);
    memcpy(buf + p, " A", 2);
    p += 2;
    p += fmt_dec(buf + p, level);
    memcpy(buf + p, " L", 2);
    p += 2;
    p += fmt_dec(buf + p, learn_applied_ ? popcnt32(learn_mask_) : 0);
    memcpy(buf + p, " F", 2);
    p += 2;
    p += fmt_dec(buf + p, learn_frames_);
    memcpy(buf + p, " M", 2);
    p += 2;
    p += fmt_dec(buf + p, mode_);
    buf[p] = 0;
    text_status.set(buf);
}

ZigbeeRxView::~ZigbeeRxView() {
    receiver_model.disable();
    baseband::shutdown();
}

/* сторожевой таймер: тики дисплея без телеметрии дольше ~5 с => M4 завис
 * (DMA-ошибка / потерянный конфиг) => перезапуск baseband-образа.
 * Телеметрия при живом M4 идёт ~50 раз/с - ложных срабатываний не бывает. */
void ZigbeeRxView::on_framesync() {
    ++framesync_since_status_;
    if (framesync_since_status_ >= 300) {
        framesync_since_status_ = 0;
        restart_baseband();
    }
}

void ZigbeeRxView::restart_baseband() {
    baseband::shutdown();
    baseband::run_image(zigbee::kM4Tag);     /* waits for baseband_ready */
    framesync_since_status_ = 0;
    send_config();                            /* short retries, see above */
}

/* ------------------------------------------------------------------ */
/* chip-table learning (port of zigbee_demod.py solve_beacon_all)     */
/*                                                                    */
/* The 24 captured raw words of a CRC-FAIL Beacon Request map to the   */
/* fixed layout: SFD(7,10) LEN(10,0) FCF(1,0,8,0) seq(?) PAN(15x8)    */
/* cmd(7,0) FCS(?x4). Words of equally-pinned positions are majority- */
/* merged (max Hamming 6), the seq nibbles are enumerated over all    */
/* 256 values and the FCS nibbles are derived from the CRC of the     */
/* assumed PSDU - consistent solutions are counted; a unique one      */
/* extends the learned table (symbol -> chip word).                   */
/* ------------------------------------------------------------------ */

bool ZigbeeRxView::solve_beacon(const uint32_t words[24]) {
    static const int8_t layout[24] = {
        7, 10,   /* SFD */
        10, 0,   /* length nibbles of phy len 0x0A */
        1, 0, 8, 0,   /* FCF 01 08 */
        -1, -1,       /* seq nibbles: unknown */
        15, 15, 15, 15, 15, 15, 15, 15,   /* PAN ID broadcast FF FF FF FF */
        7, 0,   /* command Beacon Request 07 */
        -2, -2, -2, -2 /* FCS nibbles: unknown */
    };

    /* 1) majority-merge the words of every pinned symbol */
    uint32_t word_of[16];
    uint16_t wo_valid = 0;
    for (uint8_t s = 0; s < 16; ++s) {
        uint32_t rows[8];
        uint8_t nr = 0;
        for (uint8_t i = 0; i < 24; ++i) {
            if (layout[i] == (int8_t)s && nr < 8) {
                rows[nr++] = words[i];
            }
        }
        if (!nr) {
            continue;
        }
        uint32_t m = 0;
        for (uint8_t b = 0; b < 32; ++b) {
            uint8_t ones = 0;
            for (uint8_t r = 0; r < nr; ++r) {
                ones = (uint8_t)(ones + ((rows[r] >> b) & 1u));
            }
            if (ones * 2u >= nr) {
                m |= (1u << b);
            }
        }
        for (uint8_t r = 0; r < nr; ++r) {
            if (hamming32(rows[r], m) > kLearnHam) {
                return false; /* group scatter too large */
            }
        }
        word_of[s] = m;
        wo_valid |= (uint16_t)(1u << s);
    }

    /* 2) word -> symbol map (`val`): pinned entries, then learned entries */
    uint32_t val_w[24];
    int8_t val_s[24];
    uint8_t n_val = 0;
    for (uint8_t s = 0; s < 16; ++s) {
        if (!((wo_valid >> s) & 1u)) {
            continue;
        }
        const int8_t hit = val_find(val_w, n_val, word_of[s]);
        if (hit >= 0) {
            val_s[hit] = (int8_t)s; /* same word: last wins, as in the ref */
        } else {
            val_w[n_val] = word_of[s];
            val_s[n_val] = (int8_t)s;
            ++n_val;
        }
    }
    /* symbol -> word (`inv`), first wins */
    uint32_t inv_w[16];
    uint16_t inv_valid = 0;
    for (uint8_t s = 0; s < 16; ++s) {
        if (!((wo_valid >> s) & 1u)) {
            continue;
        }
        inv_w[s] = word_of[s];
        inv_valid |= (uint16_t)(1u << s);
    }
    for (uint8_t s = 0; s < 16; ++s) {
        if (!((learn_mask_ >> s) & 1u)) {
            continue;
        }
        const int8_t hit = val_find(val_w, n_val, learn_w_[s]);
        if (hit >= 0) {
            val_s[hit] = (int8_t)s;
        } else {
            val_w[n_val] = learn_w_[s];
            val_s[n_val] = (int8_t)s;
            ++n_val;
        }
        if (!((inv_valid >> s) & 1u)) {
            inv_w[s] = learn_w_[s];
            inv_valid |= (uint16_t)(1u << s);
        }
    }

    /* 3) enumerate the seq nibbles, derive FCS from the CRC */
    const int8_t v_sl = val_sym(val_w, val_s, n_val, words[8]);
    const int8_t v_sh = val_sym(val_w, val_s, n_val, words[9]);
    const bool same_fc = (words[22] == words[20]);

    uint8_t cand_count = 0;
    uint16_t cand_mask = 0;
    uint32_t cand_w[16];

    const uint8_t lo8 = (v_sl >= 0) ? (uint8_t)v_sl : 0;
    const uint8_t hi8 = (v_sl >= 0) ? (uint8_t)v_sl : 15;
    const uint8_t lo9 = (v_sh >= 0) ? (uint8_t)v_sh : 0;
    const uint8_t hi9 = (v_sh >= 0) ? (uint8_t)v_sh : 15;

    for (uint8_t v8 = lo8; v8 <= hi8; ++v8) {
        for (uint8_t v9 = lo9; v9 <= hi9; ++v9) {
            const uint8_t seq = (uint8_t)(v8 | (v9 << 4));
            const uint8_t psdu[8] = {
                0x01, 0x08, seq, 0xFF, 0xFF, 0xFF, 0xFF, 0x07};
            uint16_t crc = 0;
            for (uint8_t i = 0; i < 8; ++i) {
                crc = crc_kermit(crc, psdu[i]);
            }
            const uint8_t fcl = (uint8_t)(crc & 0xFF);
            const uint8_t fch = (uint8_t)(crc >> 8);
            const uint8_t fv[4] = {(uint8_t)(fcl & 0xF), (uint8_t)(fcl >> 4),
                                   (uint8_t)(fch & 0xF), (uint8_t)(fch >> 4)};
            if (same_fc && fv[0] != fv[2]) {
                continue; /* fL1 and fH1 share one word */
            }
            /* exp: the seq words (positions 8/9) take the enumerated values,
             * the FCS words (20..23) take the crc-derived nibble values;
             * the LEN words (2/3) are already pinned by the layout itself */
            const uint32_t exp_w[6] = {words[8], words[9],
                                       words[20], words[21], words[22], words[23]};
            const uint8_t exp_v[6] = {v8, v9, fv[0], fv[1], fv[2], fv[3]};

            /* consistency + injectivity (python `seen` check) */
            uint32_t seen_w[16];
            uint16_t seen_valid = inv_valid;
            memcpy(seen_w, inv_w, sizeof(inv_w));
            bool good = true;
            for (uint8_t i = 0; i < 6 && good; ++i) {
                const int8_t vs = val_sym(val_w, val_s, n_val, exp_w[i]);
                if (vs >= 0 && vs != (int8_t)exp_v[i]) {
                    good = false; /* pin/map contradicts the CRC */
                }
                if ((seen_valid >> exp_v[i]) & 1u) {
                    if (seen_w[exp_v[i]] != exp_w[i]) {
                        good = false; /* value already mapped elsewhere */
                    }
                } else {
                    seen_w[exp_v[i]] = exp_w[i];
                    seen_valid |= (uint16_t)(1u << exp_v[i]);
                }
            }

            /* candidate table: learned + pinned + seq/FCS, ham-checked */
            if (good) {
                uint32_t new_w[16];
                uint16_t new_valid = learn_mask_;
                memcpy(new_w, learn_w_, sizeof(new_w));
                for (uint8_t s = 0; s < 16 && good; ++s) {
                    if (!((wo_valid >> s) & 1u)) {
                        continue;
                    }
                    if ((new_valid >> s) & 1u) {
                        if (hamming32(new_w[s], word_of[s]) > kLearnHam) {
                            good = false;
                        }
                    }
                    new_w[s] = word_of[s];
                    new_valid |= (uint16_t)(1u << s);
                }
                for (uint8_t i = 0; i < 6 && good; ++i) {
                    const uint8_t s = exp_v[i];
                    if ((new_valid >> s) & 1u) {
                        if (hamming32(new_w[s], exp_w[i]) > kLearnHam) {
                            good = false;
                        }
                    }
                    new_w[s] = exp_w[i];
                    new_valid |= (uint16_t)(1u << s);
                }
                if (good) {
                    ++cand_count;
                    cand_mask = new_valid;
                    memcpy(cand_w, new_w, sizeof(new_w));
                }
            }
        }
    }

    if (cand_count != 1) {
        return false; /* no or ambiguous solution: keep the table */
    }
    learn_mask_ = cand_mask;
    memcpy(learn_w_, cand_w, sizeof(learn_w_));
    return true;
}

void ZigbeeRxView::learn_frame(const uint32_t words[24]) {
    ++learn_frames_;
    const uint16_t prev_mask = learn_mask_;
    uint32_t prev_w[16];
    memcpy(prev_w, learn_w_, sizeof(prev_w));
    if (solve_beacon(words)) {
        if (learn_applied_) {
            /* extension of the applied table: crc-consistent with it.
             * Only resend the config when the table actually changed; every
             * CRC-failing Beacon Request would otherwise hit the baseband
             * mailbox on the UI thread. */
            learn_fail_ = 0;
            if (learn_mask_ != prev_mask ||
                memcmp(prev_w, learn_w_, sizeof(prev_w)) != 0) {
                send_config();
            }
        } else if (!cand_valid_) {
            /* first solution: hold it until a second frame agrees - a false
             * candidate is tied to one frame's seq/FCS words and will not
             * reproduce on the next Beacon Request */
            cand_valid_ = true;
        } else {
            /* second agreeing solve: apply the confirmed table */
            cand_valid_ = false;
            learn_fail_ = 0;
            apply_learned();
        }
    } else {
        if (cand_valid_) {
            /* pending solution contradicted by this frame: discard */
            cand_valid_ = false;
            learn_mask_ = 0;
        } else if (learn_applied_ && ++learn_fail_ >= 2) {
            revert_learned();
        }
    }
}

void ZigbeeRxView::apply_learned() {
    learn_applied_ = true;
    send_config();
}

void ZigbeeRxView::revert_learned() {
    learn_applied_ = false;
    learn_fail_ = 0;
    learn_mask_ = 0; /* restart learning from scratch */
    send_config();
}

} /* namespace ui::external_app::zigbee_rx */
