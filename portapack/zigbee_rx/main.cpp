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

#include "ui.hpp"
#include "ui_zigbee_rx.hpp"
#include "ui_navigation.hpp"
#include "external_app.hpp"
#include "zigbee_messages.hpp"

namespace ui::external_app::zigbee_rx {
void initialize_app(ui::NavigationView& nav) {
    nav.push<ZigbeeRxView>();
}
}  // namespace ui::external_app::zigbee_rx

extern "C" {

__attribute__((section(".external_app.app_zigbee_rx.application_information"), used)) application_information_t _application_information_zigbee_rx = {
    /*.memory_location = */ (uint8_t*)0x00000000,
    /*.externalAppEntry = */ ui::external_app::zigbee_rx::initialize_app,
    /*.header_version = */ CURRENT_HEADER_VERSION,
    /*.app_version = */ VERSION_MD5,

    /*.app_name = */ "Zigbee RX",
    /*.bitmap_data = */ {
        /* "Z" glyph, bit0 = leftmost pixel */
        0xFC,
        0x3F,
        0x00,
        0x10,
        0x00,
        0x08,
        0x00,
        0x04,
        0x00,
        0x02,
        0x00,
        0x01,
        0x80,
        0x00,
        0x40,
        0x00,
        0x20,
        0x00,
        0x10,
        0x00,
        0x08,
        0x00,
        0x04,
        0x00,
        0xFC,
        0x3F,
        0x00,
        0x00,
        0x00,
        0x00,
        0x00,
        0x00,
    },
    /*.icon_color = */ ui::Color::cyan().v,
    /*.menu_location = */ app_location_t::RX,
    /*.desired_menu_position = */ -1,

    /*.m4_app_tag = */ {'P', 'Z', 'B', 'X'},  // brace-init: constexpr ctor -> values baked into the binary
    /*.m4_app_offset = */ 0x00000000,  // will be filled at compile time
};
}
