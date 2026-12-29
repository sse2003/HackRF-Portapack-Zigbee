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

#include "proc_zigbee_rx.hpp"

#include "portapack_shared_memory.hpp"
#include "event_m4.hpp"

#include <cstring>

/*
 * IEEE 802.15.4 (Zigbee) 2.4 GHz OQPSK/MSK demodulator, 4 MSPS IQ.
 * Compact realtime port of zigbee_demod.py:
 *   d[k]  = angle(z[k+1] * conj(z[k])) = c[k]*pi/4 + CFO   (Q12 LUT atan2)
 *   sc[w] = d[2w+s] + d[2w+s+1]                          (clock phases s=0/1)
 *   sc[w] = (d[2w+s] + 2*d[2w+s+1] + d[2w+s+2]) / 4      (fractional f=1)
 *   CFO   = mean(d) over the 8 preamble symbols; the balanced +-1 chip
 *          templates reject the constant bias in the correlation anyway.
 *   despread: sliding 32-chip correlation, +-1 templates, argmax |corr|
 *          (abs() also covers inverted spectra, cf. "flip" in the reference)
 *   sync: 8 identical symbols (std: zeros) + SFD 7/0xA + length nibbles
 *   CRC-16/KERMIT (poly 0x8408, init 0) remainder of PSDU+FCS must be 0.
 */

namespace {
constexpr uint32_t chips_word(const char* const s) {
    uint32_t w = 0;
    for (uint32_t j = 0; j < 32; ++j) {
        w |= (uint32_t)(s[j] - '0') << j;
    }
    return w;
}
}  // namespace


/* IEEE 802.15.4 chip sequences, symbols 0..15 (bit j = chip j). */
constexpr uint32_t kStdWords[16] = {
    chips_word("11011001110000110101001000101110"),
    chips_word("11101101100111000011010100100010"),
    chips_word("00101110110110011100001101010010"),
    chips_word("00100010111011011001110000110101"),
    chips_word("01010010001011101101100111000011"),
    chips_word("00110101001000101110110110011100"),
    chips_word("11000011010100100010111011011001"),
    chips_word("10011100001101010010001011101101"),
    chips_word("10001100100101100000011101111011"),
    chips_word("10111000110010010110000001110111"),
    chips_word("01111011100011001001011000000111"),
    chips_word("01110111101110001100100101100000"),
    chips_word("00000111011110111000110010010110"),
    chips_word("01100000011101111011100011001001"),
    chips_word("10010110000001110111101110001100"),
    chips_word("11001001011000000111011110111000"),
};


ZigbeeRxProcessor::ZigbeeRxProcessor() {
    /* the standard template set is always active */
    set_valid_[0] = 0xFFFF;
    set_cnt_[0] = 16;
    for (uint8_t t = 0; t < 16; ++t) {
        tmpl_[0][t] = chips_word(
            t == 0 ? "11011001110000110101001000101110"
            : t == 1   ? "11101101100111000011010100100010"
            : t == 2   ? "00101110110110011100001101010010"
            : t == 3   ? "00100010111011011001110000110101"
            : t == 4   ? "01010010001011101101100111000011"
            : t == 5   ? "00110101001000101110110110011100"
            : t == 6   ? "11000011010100100010111011011001"
            : t == 7   ? "10011100001101010010001011101101"
            : t == 8   ? "10001100100101100000011101111011"
            : t == 9   ? "10111000110010010110000001110111"
            : t == 10  ? "01111011100011001001011000000111"
            : t == 11  ? "01110111101110001100100101100000"
            : t == 12  ? "00000111011110111000110010010110"
            : t == 13  ? "01100000011101111011100011001001"
            : t == 14  ? "10010110000001110111101110001100"
                       : "11001001011000000111011110111000");
    }
}

/* atan(i/32) * 4096, i = 0..32; ratio Q10 -> angle [0, pi/4] Q12. */
constexpr int16_t kAtanLut[33] = {
    0, 128, 256, 383, 509, 635, 759, 882, 1003, 1123, 1241, 1356, 1470,
    1581, 1689, 1795, 1899, 2000, 2099, 2195, 2288, 2379, 2467, 2553,
    2636, 2716, 2795, 2871, 2944, 3016, 3085, 3152, 3217};

constexpr int32_t kQ12Pi = 12868;
constexpr int32_t kQ12Pi2 = 6434; /* pi/2 */

inline int16_t atan2_q12(const int32_t y, const int32_t x) {
    if ((x | y) == 0) {
        return 0;
    }
    const int32_t ay = (y < 0) ? -y : y;
    const int32_t ax = (x < 0) ? -x : x;
    const bool swap = ay > ax;
    const uint32_t mx = swap ? (uint32_t)ay : (uint32_t)ax;
    const uint32_t mn = swap ? (uint32_t)ax : (uint32_t)ay;
    const uint32_t r = (mn << 10) / mx; /* Q10, 0..1024 */
    const uint32_t idx = r >> 5;        /* 0..32 */
    const uint32_t frac = r & 31;
    int32_t a = ((int32_t)kAtanLut[idx] * (int32_t)(32 - frac) +
                 (int32_t)kAtanLut[idx + 1] * (int32_t)frac) >>
                5;
    if (swap) {
        a = kQ12Pi2 - a;
    }
    if (x < 0) {
        a = kQ12Pi - a;
    }
    return (int16_t)((y < 0) ? -a : a);
}

inline uint16_t crc_step(const uint16_t crc, const uint8_t b) {
    uint16_t c = crc ^ b;
    for (uint8_t k = 0; k < 8; ++k) {
        c = (c & 1) ? (uint16_t)((c >> 1) ^ 0x8408) : (uint16_t)(c >> 1);
    }
    return c;
}

inline uint8_t popc16(const uint16_t v) {
    uint8_t n = 0;
    uint16_t x = v;
    while (x) {
        n += (uint8_t)(x & 1);
        x >>= 1;
    }
    return n;
}

inline int32_t corr_argmax(
    const uint16_t valid_mask,
    const int32_t* acc,
    uint8_t& sym_out) {
    int32_t best = -1;
    uint8_t bi = 0;
    for (uint8_t t = 0; t < 16; ++t) {
        if (!((valid_mask >> t) & 1)) {
            continue;
        }
        int32_t a = acc[t];
        if (a < 0) {
            a = -a;
        }
        if (a > best) {
            best = a;
            bi = t;
        }
    }
    sym_out = bi;
    return best;
}

inline uint8_t qual_u8(const int32_t best_abs) {
    int32_t q = best_abs >> 9;
    if (q > 255) {
        q = 255;
    }
    return (uint8_t)q;
}

/* Shift the newest (sym, qua) into the 12-slot sync window and test the
 * preamble + SFD + length pattern (reference: find_sync / find_sync_custom).
 * Returns true on a match with length and min-header-quality output. */
bool feed_and_check(
    const bool std_set,
    uint8_t sym[12],
    uint8_t qua[12],
    const uint8_t new_sym,
    const uint8_t new_qua,
    uint8_t& len_out,
    int16_t& score_out) {
    memmove(sym, sym + 1, 11);
    memmove(qua, qua + 1, 11);
    sym[11] = new_sym;
    qua[11] = new_qua;

    const uint8_t b0 = sym[0];
    if (qua[0] < ZigbeeRxProcessor::kQualThr) {
        return false;
    }
    for (uint8_t i = 0; i < 7; ++i) {
        if (sym[i] != b0 || qua[i] < ZigbeeRxProcessor::kQualThr) {
            return false;
        }
    }
    if (std_set) {
        if (b0 != 0) {
            return false;
        }
        /* стандарт: SFD 0xA7, нибблы lo-first (7,10) */
        if (sym[8] != 7 || qua[8] < ZigbeeRxProcessor::kQualThr ||
            sym[9] != 10 || qua[9] < ZigbeeRxProcessor::kQualThr) {
            return false;
        }
    } else {
        /* custom: значение преамбулы зависит от фазы кадра (слово читается
         * повёрнутым), а SFD-байт может быть не 0xA7 (наблюдён 0xD5 = пара
         * (5,13)). Качество символов + разумная длина + CRC как арбитр. */
        if (qua[8] < ZigbeeRxProcessor::kQualThr ||
            qua[9] < ZigbeeRxProcessor::kQualThr) {
            return false;
        }
    }
    if (qua[10] < ZigbeeRxProcessor::kQualThr ||
        qua[11] < ZigbeeRxProcessor::kQualThr || sym[11] > 7) {
        return false;
    }
    const uint8_t len = (uint8_t)(sym[10] | (uint8_t)(sym[11] << 4));
    if (len < 2 || (!std_set && len > 40)) {
        return false;
    }
    int16_t mn = qua[0];
    for (uint8_t i = 1; i < 12; ++i) {
        if (qua[i] < mn) {
            mn = qua[i];
        }
    }
    len_out = len;
    score_out = mn;
    return true;
}

void ZigbeeRxProcessor::on_message(const Message* const message) {
    if ((uint32_t)message->id == zigbee::kMessageId) {
        const auto& cfg = *reinterpret_cast<const zigbee::ZigbeeRxConfigureMessage*>(message);
        channel_ = cfg.channel;
        custom_count_ = cfg.custom_count;
        mode_ = cfg.mode;
        for (uint8_t t = 0; t < 2; ++t) {
            const uint8_t set = 1 + t;
            set_valid_[set] = cfg.mask[t];
            set_cnt_[set] = popc16(cfg.mask[t]);
            for (uint8_t sym = 0; sym < 16; ++sym) {
                tmpl_[set][sym] = (set_valid_[set] >> sym & 1) ? cfg.word[t][sym] : 0;
            }
        }
    }
}

void ZigbeeRxProcessor::execute(const buffer_c8_t& buffer) {
    const int8_t* src = reinterpret_cast<const int8_t*>(buffer.p);
    const size_t n = buffer.count;
    uint8_t prev_i = prev_i_;
    uint8_t prev_q = prev_q_;

    ++bufs_since_status_;

    for (size_t k = 0; k < n; ++k) {
        const int32_t ii = src[2 * k];
        const int32_t qq = src[2 * k + 1];
        const uint32_t N = (uint32_t)(sample_idx_ + k);

        /* ---- envelope / burst edge ---- */
        const int32_t mg = ii * ii + qq * qq;
        sum_mag2_ += (uint64_t)mg;
        ++mag_count_;
        if (mg > (int32_t)env_pk_) {
            env_pk_ = (uint32_t)mg;
        }
        if ((N & 7u) == 7u) {
            env_fast_ += ((int32_t)env_pk_ - env_fast_) >> 3;
            /* Q8 fixed point: with plain mg units the >>9 EMA rounded every
             * small delta to zero, so in quiet air (< sqrt(512) amplitude)
             * env_slow_ never converged and the first burst saw floor == 0.
             * Keeping 8 fractional bits makes the floor track real noise at
             * any gain. */
            env_slow_q_ += (((int32_t)env_pk_ << 8) - env_slow_q_) >> 9;
            /* VU source: peak of the SMOOTHED envelope - a single glitch
             * sample moves it by ~1/8 (bar stays sane), a real burst (many
             * samples) drives it fully */
            if ((uint32_t)env_fast_ > peak_mag2_) {
                peak_mag2_ = (uint32_t)env_fast_;
            }
            env_pk_ = 0;
            quiet_ += 8;
            const int32_t slow_mg = env_slow_q_ >> 8;
            if (!calib_wait_ && quiet_ > 15000 && !collecting_ &&
                env_fast_ > slow_mg + (slow_mg >> 1) + 2000) {
                calib_wait_ = 1000; /* snapshot after ~250 us */
                quiet_ = 0;
            }
        }

        /* ---- frequency discriminator ---- */
        const int32_t pr = ii * prev_i + qq * prev_q;
        const int32_t pi = qq * prev_i - ii * prev_q;
        prev_i = src[2 * k];
        prev_q = src[2 * k + 1];
        const int16_t d = atan2_q12(pi, pr);
        ring_[head_] = d;
        head_ = (head_ + 1) & kRingMask;

        /* ---- chip sampling on the locked clock phase ---- */
        if ((N & 1u) != parity_req()) {
            continue;
        }
        const int16_t dn1 = ring_[(head_ + kRingMask - 1) & kRingMask];
        const int16_t dn2 = ring_[(head_ + kRingMask - 2) & kRingMask];
        int32_t sc = ph_f_ ? ((((int32_t)dn2 + 2 * dn1 + d) >> 2) - bias_)
                           : ((int32_t)dn1 + d - 2 * bias_);
        /* defensive clamp: bias_ from a bogus calibration (e.g. on a Wi-Fi
         * burst) could push sc far beyond int16 range; keep the correlator
         * input bounded so acc_ can never reach int32 saturation */
        if (sc > 8192) {
            sc = 8192;
        } else if (sc < -8192) {
            sc = -8192;
        }
        const uint32_t c = (N - 1u - ph_s_ - ph_f_) >> 1;

        if (pipe_state_ == kSeedIdle) {
            if (c == seed_target_) {
                pipe_state_ = kSeedRec;
                seed_cnt_ = 0;
            } else {
                continue;
            }
        }
        if (pipe_state_ == kSeedRec) {
            sc_[(uint8_t)(c & 31u)] = (int16_t)sc;
            if (++seed_cnt_ == 32) {
                for (uint8_t set = 0; set < kSets; ++set) {
                    for (uint8_t t = 0; t < 16; ++t) {
                        if (!((set_valid_[set] >> t) & 1)) {
                            continue;
                        }
                        const uint32_t tw = tmpl_[set][t];
                        int32_t a = 0;
                        for (uint8_t j = 0; j < 32; ++j) {
                            const int16_t sv = sc_[(uint8_t)((seed_target_ + j) & 31u)];
                            a += (tw >> j & 1) ? sv : -sv;
                        }
                        acc_[set][t] = a;
                    }
                }
                pipe_state_ = kRun;
                for (uint8_t set = 0; set < kSets; ++set) {
                    decision(set, N, seed_target_);
                }
            }
            continue;
        }

        /* ---- sliding despread (enter = chip31, exit = chip0) ---- */
        const uint8_t e = (uint8_t)(c & 31u);
        const int32_t scx = sc_[e];
        sc_[e] = (int16_t)sc;
        for (uint8_t set = 0; set < kSets; ++set) {
            const uint16_t vm = set_valid_[set];
            if (!vm) {
                continue;
            }
            for (uint8_t t = 0; t < 16; ++t) {
                if (!((vm >> t) & 1)) {
                    continue;
                }
                const uint32_t tw = tmpl_[set][t];
                acc_[set][t] += ((int32_t)(tw >> 31 & 1) * 2 - 1) * sc -
                                ((int32_t)(tw & 1) * 2 - 1) * scx;
                /* threshold recompute: if this accumulator drifted beyond the
                 * PHYSICAL correlation max (32 chips x clamp 8192 = 262144),
                 * rebuild it from the ring - kills enter/exit pairing drift.
                 * NB: threshold must stay ABOVE the physical max, else the
                 * 32-op recompute fires on every real peak at high gain and
                 * the M4 misses its real-time budget (receiver goes deaf). */
                int32_t av = acc_[set][t];
                if (av < 0) {
                    av = -av;
                }
                if (av > 270000) {
                    int32_t a = 0;
                    for (uint8_t j = 0; j < 32; ++j) {
                        const int16_t sv = sc_[(uint8_t)((c - 31u + j) & 31u)];
                        a += (tw >> j & 1) ? sv : -sv;
                    }
                    acc_[set][t] = a;
                }
            }
        }
        for (uint8_t set = 0; set < kSets; ++set) {
            decision(set, N, c);
        }
        /* every 64 chips (~128 us) recompute acc_ from the ring AFTER the
         * decisions: restores the exact window sum and cancels any
         * enter/exit pairing drift across calibration/grid changes */
        if ((c & 63u) == 63u) {
            for (uint8_t set = 0; set < kSets; ++set) {
                for (uint8_t t = 0; t < 16; ++t) {
                    if (!((set_valid_[set] >> t) & 1)) {
                        continue;
                    }
                    const uint32_t tw = tmpl_[set][t];
                    int32_t a = 0;
                    for (uint8_t j = 0; j < 32; ++j) {
                        const int16_t sv = sc_[(uint8_t)((c - 31u + j) & 31u)];
                        a += (tw >> j & 1) ? sv : -sv;
                    }
                    acc_[set][t] = a;
                }
            }
        }
    }

    prev_i_ = prev_i;
    prev_q_ = prev_q;
    sample_idx_ += n;

    samples_since_status_ += n;
    if (samples_since_status_ >= kStatusIntervalSamples) {
        push_status();
        /* keep the ASCII phase exact (50 Hz mean instead of ~48.8 Hz) */
        samples_since_status_ -= kStatusIntervalSamples;
        /* denominator for the next bar reading = ambient level at this
         * boundary, so a burst sitting right at the end of the current 20 ms
         * window cannot suppress that window's own reading */
        env_floor_ = env_slow_q_ >> 8;
        bufs_since_status_ = 0;
        sum_mag2_ = 0;
        mag_count_ = 0;
        peak_mag2_ = 0;
        peak_corr_ = 0;
        for (uint32_t& h : hist_) {
            h = 0;
        }
    }

    if (calib_wait_ && --calib_wait_ == 0) {
        do_calib();
    }
}

/* Argmax decision of one template set + sync detection + frame collection.
 * The 12 decision windows are ordinal: the collector just consumes the
 * stream after the sync match, so no window bookkeeping is needed here. */
void ZigbeeRxProcessor::decision(
    const uint8_t set,
    const uint32_t now_n,
    const uint32_t chip_c) {
    if (!set_cnt_[set]) {
        return;
    }
    /* table routing (see zigbee::ZigbeeRxConfigureMessage::mode):
     * auto   - custom tables take priority; the IEEE set is muted while
     *          custom tables are loaded (devices with non-IEEE chip tables
     *          otherwise lose their frames to standard-set noise matches) */
    if (set == 0 && mode_ <= 1u && custom_count_ > 0u) {
        return;
    }
    if (set > 0 && mode_ == 3u) {
        return;
    }
    uint8_t bi = 0;
    int32_t best = corr_argmax(set_valid_[set], acc_[set], bi);
    /* -INT32_MIN negation is UB and would feed garbage downstream */
    if (best == (int32_t)0x80000000u) {
        best = (int32_t)0x7FFFFFFFu;
    }
    if (best > (int32_t)(1u << 20)) {
        best = (int32_t)(1u << 20); /* clamp: real peaks are <= ~206000 */
    }
    const uint8_t qua = qual_u8(best);

    /* raw 32-chip sign word of this decision window: bit j = chip (c-31+j),
     * '1' = sc > 0 - the same bit/chip convention as the templates. Kept for
     * the table-learning capture path (see learn_hist_ / kLearnWords). */
    uint32_t raw = 0;
    for (uint8_t j = 0; j < 32; ++j) {
        if (sc_[(uint8_t)((chip_c - 31u + j) & 31u)] > 0) {
            raw |= (1u << j);
        }
    }
    /* slide the 4-word header history: on the next sync match its slots
     * [0..3] are exactly the SFD + length symbols (decision windows 8..11) */
    learn_hist_[set][0] = learn_hist_[set][1];
    learn_hist_[set][1] = learn_hist_[set][2];
    learn_hist_[set][2] = learn_hist_[set][3];
    learn_hist_[set][3] = raw;

    /* telemetry: peak correlation and noise-floor histogram */
    if ((uint32_t)best > peak_corr_) {
        peak_corr_ = (uint32_t)best;
    }
    const uint32_t hbin = (uint32_t)best >> 11;
    if (hbin < 64) {
        ++hist_[hbin];
    }

    const bool was_collecting = collecting_;
    uint8_t len = 0;
    int16_t score = 0;
    if (!was_collecting &&
        feed_and_check(set == 0, dec_sym_[set], dec_qua_[set], bi, qua, len, score)) {
        collecting_ = true;
        col_set_ = set;
        col_len_ = len;
        col_sym_ = 0;
        col_nib_ = 0;
        col_byte_ = 0;
        col_crc_ = 0;
        col_qsum_ = 0;
        col_t0_ = now_n >> 2;
        /* arm the learning capture for Beacon Request frames (phy len 10) */
        if (len == 10) {
            for (uint8_t hh = 0; hh < 4; ++hh) {
                learn_words_[hh] = learn_hist_[set][hh];
            }
            learn_cnt_ = 4;
        } else {
            learn_cnt_ = 0;
        }
    }
    if (was_collecting && set == col_set_) {
        collect_symbol(bi, qua, raw);
    }
}

void ZigbeeRxProcessor::collect_symbol(
    const uint8_t sym,
    const uint8_t qua,
    const uint32_t raw_word) {
    if (learn_cnt_ && learn_cnt_ < kLearnWords) {
        learn_words_[learn_cnt_++] = raw_word;
    }
    if (col_nib_ == 0) {
        col_nib_ = 1;
        col_nib_lo_ = (uint8_t)(sym & 0x0F);
    } else {
        col_nib_ = 0;
        const uint8_t b = (uint8_t)(col_nib_lo_ | ((sym & 0x0F) << 4));
        frame_buf_[col_byte_++] = b;
        col_crc_ = crc_step(col_crc_, b);
        col_qsum_ += qua;
    }
    if (++col_sym_ >= (uint16_t)(2u * col_len_)) {
        finish_frame(col_crc_ == 0);
    }
}

void ZigbeeRxProcessor::finish_frame(const bool crc_ok) {
    collecting_ = false;
    zigbee::ZigbeeFrameMessage msg{};
    msg.timestamp_us = col_t0_;
    msg.channel = channel_;
    msg.length = col_len_;
    msg.crc_ok = crc_ok ? 1 : 0;
    msg.quality = (uint8_t)(col_qsum_ / (2u * col_len_));
    msg.cfo_khz = (int16_t)(((int32_t)bias_ * 155 + 500) / 1000);
    memcpy(msg.data, frame_buf_, col_len_);
    if (!crc_ok && learn_cnt_ == kLearnWords) {
        memcpy(msg.sym_words, learn_words_, sizeof(learn_words_));
        msg.sym_count = kLearnWords;
    }
    learn_cnt_ = 0;
    shared_memory.application_queue.push(msg);
}

/* integer sqrt, no division (safe for the -Os baseband build) */
static uint32_t isqrt32(uint32_t num) {
    uint32_t res = 0;
    uint32_t bit = 1u << 30;
    while (bit > num) {
        bit >>= 2;
    }
    while (bit) {
        if (num >= res + bit) {
            num -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return res;
}

void ZigbeeRxProcessor::push_status() {
    zigbee::ZigbeeFrameMessage msg{};
    msg.timestamp_us = sample_idx_;
    msg.channel = channel_;
    msg.length = zigbee::kStatusLength;
    msg.crc_ok = 1;

    const uint32_t magic = zigbee::kStatusMagic;
    msg.data[0] = (uint8_t)magic;
    msg.data[1] = (uint8_t)(magic >> 8);
    msg.data[2] = (uint8_t)(magic >> 16);
    msg.data[3] = (uint8_t)(magic >> 24);

    const uint32_t bufs = bufs_since_status_;
    msg.data[4] = (uint8_t)bufs;
    msg.data[5] = (uint8_t)(bufs >> 8);
    msg.data[6] = (uint8_t)(bufs >> 16);
    msg.data[7] = (uint8_t)(bufs >> 24);

    const uint32_t peak = peak_corr_;
    msg.data[8] = (uint8_t)peak;
    msg.data[9] = (uint8_t)(peak >> 8);
    msg.data[10] = (uint8_t)(peak >> 16);
    msg.data[11] = (uint8_t)(peak >> 24);
    /* table status: did the embedded custom tables actually register? */
    msg.data[16] = custom_count_;
    msg.data[17] = set_cnt_[1];
    msg.data[18] = set_cnt_[2];
    msg.data[19] = (uint8_t)pipe_state_;
    msg.data[20] = mode_;

    /* noise floor = median bin of the |best corr| histogram (bin value = b<<11) */
    uint32_t total = 0;
    for (const uint32_t h : hist_) {
        total += h;
    }
    uint16_t noise = 0;
    if (total) {
        uint32_t acc = 0;
        for (uint8_t b = 0; b < 64; ++b) {
            acc += hist_[b];
            if (acc * 2 >= total) {
                noise = (uint16_t)(b << 11);
                break;
            }
        }
    }
    msg.data[12] = (uint8_t)noise;
    msg.data[13] = (uint8_t)(noise >> 8);

    /* mean sample amplitude proxy = isqrt(mean I^2+Q^2) */
    uint32_t amp = 0;
    if (mag_count_) {
        amp = isqrt32((uint32_t)(sum_mag2_ / mag_count_));
    }
    msg.data[14] = (uint8_t)amp;
    msg.data[15] = (uint8_t)(amp >> 8);

    /* VU bar source: peak envelope amplitude of this 20 ms window relative to
     * the ambient floor measured at the previous window boundary (env_floor_).
     * Using the boundary value (with the current floor as fallback for the
     * very first status) removes the dropouts when a burst happens to sit at
     * the very end of the status window.  Mapped linearly in dB over 9..36 dB
     * (9 steps of 3 dB): gain-independent and full-scale dynamic; falls to 0
     * in pauses at any gain. */
    const uint32_t pk = isqrt32(peak_mag2_);
    int32_t floor_mg = env_floor_ > 0 ? env_floor_ : (env_slow_q_ >> 8);
    if (floor_mg < 1) {
        floor_mg = 1; /* mg < 1 rounds to 0 in totally silent air */
    }
    const uint32_t ns = isqrt32((uint32_t)floor_mg);
    uint32_t lvl = 0;
    if (ns > 0u && pk > ns) {
        /* ratio = pk / ns in Q8 (256 == 0 dB) */
        const uint32_t r = (pk << 8) / ns;
        /* round(256 * 10^(dB/20)) for dB = 9, 12, 15, ..., 36 */
        static const uint32_t kThr[10] = {
            722u, 1019u, 1440u, 2033u, 2872u,
            4057u, 5731u, 8095u, 11435u, 16153u};
        if (r >= kThr[9]) {
            lvl = 255u;
        } else if (r >= kThr[0]) {
            uint8_t i = 0;
            while (i < 8u && r >= kThr[i + 1u]) {
                ++i;
            }
            const uint32_t span = kThr[i + 1u] - kThr[i];
            lvl = (i * 255u + ((r - kThr[i]) * 255u) / span) / 9u;
        }
    }
    msg.data[21] = (uint8_t)lvl;
    msg.data[22] = (uint8_t)(lvl >> 8);

    shared_memory.application_queue.push(msg);
}

int16_t ZigbeeRxProcessor::snap_sc(
    const int32_t w, const uint8_t s, const uint8_t f, const int16_t bias) const {
    const int32_t i0 = 2 * w + s;
    if (f) {
        return (int16_t)((((int32_t)snap_[i0] + 2 * (int32_t)snap_[i0 + 1] +
                           (int32_t)snap_[i0 + 2]) >>
                          2) -
                         bias);
    }
    return (int16_t)((int32_t)snap_[i0] + snap_[i0 + 1] - 2 * (int32_t)bias);
}

/* Reference demod_window(): stream windows over the snapshot at one clock
 * phase, run the sync detector for every template set, keep the best hit. */
void ZigbeeRxProcessor::scan_phase(const uint8_t s, const uint8_t f, ScanCand out[kSets]) {
    for (uint8_t set = 0; set < kSets; ++set) {
        out[set].have = false;
        out[set].score = -1;
    }
    memset(s_sym_, 0, sizeof(s_sym_));
    memset(s_qua_, 0, sizeof(s_qua_));

    for (int32_t w = kScanLo; w <= kScanHi + 11; ++w) {
        if (w == kScanLo) {
            for (uint8_t j = 0; j < 32; ++j) {
                s_sc_[((uint32_t)kScanLo + j) & 31u] = snap_sc(kScanLo + j, s, f, 0);
            }
            for (uint8_t set = 0; set < kSets; ++set) {
                for (uint8_t t = 0; t < 16; ++t) {
                    if (!((set_valid_[set] >> t) & 1)) {
                        continue;
                    }
                    const uint32_t tw = tmpl_[set][t];
                    int32_t a = 0;
                    for (uint8_t j = 0; j < 32; ++j) {
                        const int16_t sv = s_sc_[((uint32_t)kScanLo + j) & 31u];
                        a += (tw >> j & 1) ? sv : -sv;
                    }
                    s_acc_[set][t] = a;
                }
            }
        } else {
            const uint32_t c = (uint32_t)(w + 31);
            const int16_t sc = snap_sc(c, s, f, 0);
            const uint8_t e = (uint8_t)(c & 31u);
            const int32_t scx = s_sc_[e];
            s_sc_[e] = sc;
            for (uint8_t set = 0; set < kSets; ++set) {
                const uint16_t vm = set_valid_[set];
                if (!vm) {
                    continue;
                }
                for (uint8_t t = 0; t < 16; ++t) {
                    if (!((vm >> t) & 1)) {
                        continue;
                    }
                    const uint32_t tw = tmpl_[set][t];
                    s_acc_[set][t] += ((int32_t)(tw >> 31 & 1) * 2 - 1) * sc -
                                      ((int32_t)(tw & 1) * 2 - 1) * scx;
                }
            }
        }

        for (uint8_t set = 0; set < kSets; ++set) {
            if (!set_cnt_[set]) {
                continue;
            }
            uint8_t bi = 0;
            const int32_t best = corr_argmax(set_valid_[set], s_acc_[set], bi);
            const uint8_t qua = qual_u8(best);
            uint8_t len = 0;
            int16_t score = 0;
            if (feed_and_check(set == 0, s_sym_[set], s_qua_[set], bi, qua, len, score)) {
                if (!out[set].have || score > out[set].score) {
                    out[set].have = true;
                    out[set].s = s;
                    out[set].f = f;
                    out[set].p = (uint16_t)w;
                    out[set].l = len;
                    out[set].score = score;
                }
            }
        }
    }
}

void ZigbeeRxProcessor::do_calib() {
    if (collecting_) {
        /* already mid-frame: don't disturb the receiver */
        calib_wait_ = 0;
        quiet_ = 0;
        return;
    }
    calib_wait_ = 0;
    quiet_ = 0;

    const uint32_t N0 = (uint32_t)(sample_idx_ - kRing);
    memcpy(snap_, ring_, sizeof(snap_));

    ScanCand best[kSets];
    for (uint8_t set = 0; set < kSets; ++set) {
        best[set].have = false;
        best[set].score = -1;
    }

    ScanCand res[kSets];
    static constexpr uint8_t PH[4][2] = {{0, 0}, {0, 1}, {1, 0}, {1, 1}};
    const uint8_t np = calibrated_ ? 1 : 4;
    for (uint8_t pi = 0; pi < np; ++pi) {
        const uint8_t s = (np == 4) ? PH[pi][0] : ph_s_;
        const uint8_t f = (np == 4) ? PH[pi][1] : ph_f_;
        scan_phase(s, f, res);
        for (uint8_t set = 0; set < kSets; ++set) {
            if (res[set].have && res[set].score > best[set].score) {
                best[set] = res[set];
            }
        }
    }

    uint8_t chosen = 0xFF;
    for (uint8_t set = 0; set < kSets; ++set) {
        if (best[set].have) {
            chosen = set;
            break;
        }
    }

    calibrated_ = true;

    if (chosen == 0xFF) {
        /* nothing found: resume the hunt right away */
        reset_pipe(next_chip_abs());
        return;
    }

    ph_s_ = best[chosen].s;
    ph_f_ = best[chosen].f;
    const uint16_t p = best[chosen].p;
    const uint8_t L = best[chosen].l;

    /* ---- CFO estimate / correction from the preamble (refine_cfo) ---- */
    const uint32_t b0 = 2u * (uint32_t)p + ph_s_;
    int32_t sum = 0;
    for (uint16_t j = 0; j < 512; ++j) {
        sum += snap_[b0 + j];
    }
    bias_ = (int16_t)(sum >> 9);
    /* a calibration on pure noise/burst garbage must not shift the
     * correlator input into int16 overflow territory */
    if (bias_ > 4096) {
        bias_ = 4096;
    } else if (bias_ < -4096) {
        bias_ = -4096;
    }

    snap_chip0_ = (N0 - 1u - ph_f_) >> 1;

    /* ---- decode the frame; PSDU beyond the snapshot continues live ---- */
    collecting_ = true;
    col_set_ = chosen;
    col_len_ = L;
    col_sym_ = 0;
    col_nib_ = 0;
    col_byte_ = 0;
    col_crc_ = 0;
    col_qsum_ = 0;
    col_t0_ = (N0 + 2u * (uint32_t)p + ph_s_) >> 2;
    /* arm the learning capture (header words come from the snapshot) */
    if (L == 10) {
        for (uint8_t hh = 0; hh < 4; ++hh) {
            const uint32_t hw = (uint32_t)p + 8u + hh;
            uint32_t rv = 0;
            for (uint8_t j = 0; j < 32; ++j) {
                if (snap_sc((int32_t)(hw + j), ph_s_, ph_f_, bias_) > 0) {
                    rv |= (1u << j);
                }
            }
            learn_words_[hh] = rv;
        }
        learn_cnt_ = 4;
    } else {
        learn_cnt_ = 0;
    }

    uint8_t tail = (uint8_t)(2u * L);
    for (uint8_t k = 0; k < 2u * L; ++k) {
        const uint32_t w = (uint32_t)p + 12u + k;
        if (w + 31u > kMaxChip) {
            tail = k;
            break;
        }
        uint32_t raw = 0;
        for (uint8_t j = 0; j < 32; ++j) {
            if (snap_sc((int32_t)(w + j), ph_s_, ph_f_, bias_) > 0) {
                raw |= (1u << j);
            }
        }
        uint8_t bi = 0;
        int32_t best_c = -1;
        for (uint8_t t = 0; t < 16; ++t) {
            if (!((set_valid_[chosen] >> t) & 1)) {
                continue;
            }
            const uint32_t tw = tmpl_[chosen][t];
            int32_t a = 0;
            for (uint8_t j = 0; j < 32; ++j) {
                const int16_t sc = snap_sc((int32_t)(w + j), ph_s_, ph_f_, bias_);
                a += (tw >> j & 1) ? sc : -sc;
            }
            if (a < 0) {
                a = -a;
            }
            if (a > best_c) {
                best_c = a;
                bi = t;
            }
        }
        collect_symbol(bi, qual_u8(best_c), raw);
    }

    if (!collecting_) {
        /* whole frame was inside the snapshot and has been pushed */
        reset_pipe(next_chip_abs());
        return;
    }

    /* ---- partial frame: hand the tail over to the live stream ---- */
    col_sym_ = tail;
    col_byte_ = tail >> 1;
    col_nib_ = 0;
    seed_target_ = snap_chip0_ + (uint32_t)p + 12u + tail;
    seed_cnt_ = 0;
    pipe_state_ = kSeedIdle;
    memset(dec_sym_, 0, sizeof(dec_sym_));
    memset(dec_qua_, 0, sizeof(dec_qua_));

    /* backfill seed chips that already completed inside the snapshot */
    const uint32_t rel0 = seed_target_ - snap_chip0_;
    for (uint32_t r = rel0; r <= kMaxChip && (r - rel0) < 32u; ++r) {
        sc_[(uint8_t)((seed_target_ + (r - rel0)) & 31u)] =
            snap_sc((int32_t)r, ph_s_, ph_f_, bias_);
        ++seed_cnt_;
    }
}

uint32_t ZigbeeRxProcessor::next_chip_abs() const {
    uint32_t N = (uint32_t)sample_idx_;
    if ((N & 1u) != parity_req()) {
        N += 1;
    }
    return (N - 1u - ph_s_ - ph_f_) >> 1;
}

void ZigbeeRxProcessor::reset_pipe(const uint32_t seed_w_abs) {
    pipe_state_ = kSeedIdle;
    seed_target_ = seed_w_abs;
    seed_cnt_ = 0;
    memset(dec_sym_, 0, sizeof(dec_sym_));
    memset(dec_qua_, 0, sizeof(dec_qua_));
}

int main() {
    EventDispatcher event_dispatcher{std::make_unique<ZigbeeRxProcessor>()};
    event_dispatcher.run();
    return 0;
}
