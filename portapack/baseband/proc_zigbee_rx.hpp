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

#ifndef __PROC_ZIGBEE_RX_H__
#define __PROC_ZIGBEE_RX_H__

#include <cstdint>
#include <cstddef>

#include "baseband_processor.hpp"
#include "baseband_thread.hpp"
#include "message.hpp"
#include "zigbee_messages.hpp"

/*
 * IEEE 802.15.4 (Zigbee, 2.4 GHz OQPSK/MSK) receiver, 4 MSPS IQ.
 * Compact realtime port of the reference demodulator (zigbee_demod.py):
 * frequency discriminator -> chip sampling on a 4-phase clock grid ->
 * sliding despread with 16 (+ custom) +-1 templates -> sync (8x sym0,
 * SFD 7/0xA, length) -> frame assembly -> CRC-16/KERMIT -> message.
 */
class ZigbeeRxProcessor : public BasebandProcessor {
   public:
    ZigbeeRxProcessor();

    void execute(const buffer_c8_t& buffer) override;
    void on_message(const Message* const message) override;

    static constexpr int16_t kQualThr = 114; /* ~0.45 normalized quality */

   private:
    static constexpr uint32_t kFs = 4000000;
    static constexpr uint32_t kRing = 4096; /* discriminator ring, int16 Q12 */
    static constexpr uint32_t kRingMask = kRing - 1;
    static constexpr uint32_t kMaxChip = 2045; /* last chip fully in ring */
    static constexpr uint32_t kMaxWin = kMaxChip - 31;
    static constexpr int32_t kScanLo = 1300; /* sync search window range */
    static constexpr int32_t kScanHi = 1790;
    static constexpr uint8_t kMaxFrameBytes = 127;
    static constexpr uint8_t kSets = 3; /* std + up to 2 custom */

    enum PipeState : uint8_t { kSeedIdle = 0, kSeedRec = 1, kRun = 2 };

    struct ScanCand {
        bool have{false};
        uint8_t s{0}, f{0};
        uint16_t p{0};   /* frame start window (chip index) */
        uint8_t l{0};    /* frame length, bytes */
        int16_t score{0}; /* min symbol quality of the 12 header symbols */
    };

    /* --- streaming state --------------------------------------------------- */
    int16_t ring_[kRing]{};
    int16_t snap_[kRing]{};
    uint32_t head_{0};        /* ring write index */
    uint64_t sample_idx_{0};  /* absolute samples since start */
    uint8_t prev_i_{0}, prev_q_{0};
    uint8_t ph_s_{0};         /* locked clock phase: sample offset 0/1 */
    uint8_t ph_f_{0};         /* half-sample fractional flag */
    uint8_t pipe_state_{kSeedIdle};
    uint32_t seed_target_{0}; /* absolute chip index where recording starts */
    uint8_t seed_cnt_{0};
    int32_t acc_[kSets][16]{};
    uint32_t tmpl_[kSets][16]{};  /* bit j = chip j */
    uint16_t set_valid_[kSets]{}; /* bit s = symbol s has a template */
    uint8_t set_cnt_[kSets]{};    /* number of valid templates */
    int16_t sc_[32]{};            /* soft-chip ring for despread exits */
    uint8_t dec_sym_[kSets][12]{};
    uint8_t dec_qua_[kSets][12]{};

    /* --- frame collection --------------------------------------------------- */
    bool collecting_{false};
    uint8_t col_set_{0};
    uint8_t col_len_{0};
    uint16_t col_sym_{0};
    uint8_t col_nib_{0};
    uint8_t col_nib_lo_{0};
    uint8_t col_byte_{0};
    uint16_t col_crc_{0};
    uint32_t col_qsum_{0};
    uint64_t col_t0_{0};
    uint8_t frame_buf_[kMaxFrameBytes]{};

    /* --- table learning capture --------------------------------------------
     * On a sync match with phy length 10 (Beacon Request: SFD2+LEN2+8 PSDU
     * +4 FCS = 24 symbols) the raw 32-chip sign word of every symbol is
     * captured and shipped to the M0 app on CRC failure. The M0 runs the
     * Beacon-Request structure solver on it and pushes the rebuilt chip
     * table back via ZigbeeRxConfigureMessage. */
    static constexpr uint8_t kLearnWords = 24;
    uint32_t learn_hist_[kSets][4]{}; /* last 4 decision raw words */
    uint32_t learn_words_[kLearnWords]{};
    uint8_t learn_cnt_{0}; /* 0 = disarmed, 4..24 = header+symbols captured */

    /* --- envelope / burst trigger / calibration ----------------------------- */
    uint32_t env_pk_{0};
    int32_t env_fast_{0};
    int32_t env_slow_q_{0}; /* ambient floor EMA, Q8 (>>8 = mean I^2+Q^2) */
    int32_t env_floor_{0};  /* ambient floor power at the previous status boundary */
    uint32_t quiet_{0};
    uint16_t calib_wait_{0};
    bool calibrated_{false};
    int16_t bias_{0}; /* CFO estimate, Q12 rad/sample */
    uint32_t snap_chip0_{0};
    uint8_t channel_{11};
    uint8_t custom_count_{0}; /* embedded custom tables applied */
    uint8_t mode_{0}; /* 0=auto 1=custom 2=both 3=std */

    /* --- telemetry ---------------------------------------------------------- */
    /* 80k samples = 20 ms @4 MSPS -> 50 status messages/s.  The old 500k
     * (125 ms, 8 Hz) made the level bar visibly sluggish: it could only move
     * 8 times per second and held each window's peak for the full 125 ms. */
    static constexpr uint64_t kStatusIntervalSamples = 80000; /* 20 ms @4 MSPS */
    uint64_t samples_since_status_{0};
    uint32_t bufs_since_status_{0};
    uint64_t sum_mag2_{0};      /* sum of I^2+Q^2 in the window */
    uint32_t mag_count_{0};     /* samples in the window */
    uint32_t peak_mag2_{0};     /* peak smoothed envelope (VU source) */
    uint32_t peak_corr_{0};     /* max |best correlation| in the window */
    uint32_t hist_[64]{};       /* |best correlation| histogram for median */

    /* --- scratch for scan1 (avoids large stack frames) ---------------------- */
    int32_t s_acc_[kSets][16]{};
    int16_t s_sc_[32]{};
    uint8_t s_sym_[kSets][12]{};
    uint8_t s_qua_[kSets][12]{};

    BasebandThread baseband_thread{
        kFs,
        this,
        baseband::Direction::Receive};

    void decision(const uint8_t set, const uint32_t now_n, const uint32_t chip_c);
    void collect_symbol(const uint8_t sym, const uint8_t qua, const uint32_t raw_word);
    void finish_frame(const bool crc_ok);
    void push_status();
    void do_calib();
    void scan_phase(const uint8_t s, const uint8_t f, ScanCand out[kSets]);
    int16_t snap_sc(const int32_t w, const uint8_t s, const uint8_t f, const int16_t bias) const;
    uint32_t next_chip_abs() const;
    void reset_pipe(const uint32_t seed_w_abs);
    uint32_t parity_req() const { return (ph_s_ ^ ph_f_) ^ 1u; }
};

#endif /*__PROC_ZIGBEE_RX_H__*/
