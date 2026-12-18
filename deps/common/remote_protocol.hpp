/*************************************************************************
 * This file is part of input-overlay
 * git.vrsal.cc/alex/input-overlay
 * Copyright 2025 univrsal <uni@vrsal.xyz>.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, version 2 of the License.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 *************************************************************************/

#pragma once

/*
 * Validating parser for the binary packets io_client sends to the plugin.
 *
 * Packet layout (all produced by client/src/network_helper.cpp):
 *   char    name[64]          client name, NUL-padded (not always NUL-terminated)
 *   repeated:
 *     uint8_t type            0 = uiohook_event, 1 = SDL_Event
 *     uiohook_event | SDL_Event
 *     if SDL_EVENT_GAMEPAD_ADDED:
 *       uint8_t len, char name[len]   (not NUL-terminated)
 *
 * Packets come from the network, so nothing in them is trusted: every
 * read is bounds-checked, structs are copied out with memcpy (the data is
 * not aligned), indexes are checked against the sizes of the arrays they
 * are used with, and strings are cut to their declared length and stripped
 * of control characters. A packet with any malformed part is rejected whole.
 */

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <uiohook.h>
#include <SDL3/SDL.h>

namespace remote_protocol {

constexpr size_t name_field_size = 64;
/* More than any real client sends in one poll; bounds the work per packet */
constexpr size_t max_events_per_packet = 1024;
/* Highest mouse button id accepted from a client (uiohook defines 1-5) */
constexpr uint16_t max_mouse_button = 32;

enum class event_kind : uint8_t { uiohook = 0, sdl = 1 };

struct event {
    event_kind kind{event_kind::uiohook};
    uiohook_event uiohook{};
    SDL_Event sdl{};
    std::string gamepad_name; /* only set for SDL_EVENT_GAMEPAD_ADDED */
};

struct packet {
    std::string client_name;
    std::vector<event> events;
};

/* Keeps printable characters only, so names can't break log lines or UI */
inline std::string sanitize(const char *data, size_t max_len)
{
    std::string out;
    out.reserve(max_len);
    for (size_t i = 0; i < max_len && data[i] != '\0'; i++) {
        auto c = static_cast<unsigned char>(data[i]);
        if (c >= 0x20 && c != 0x7f)
            out.push_back(static_cast<char>(c));
    }
    return out;
}

inline bool valid_uiohook_event(const uiohook_event &e)
{
    switch (e.type) {
    case EVENT_KEY_TYPED:
    case EVENT_KEY_PRESSED:
    case EVENT_KEY_RELEASED:
    case EVENT_MOUSE_MOVED:
    case EVENT_MOUSE_DRAGGED:
    case EVENT_MOUSE_WHEEL:
        return true;
    case EVENT_MOUSE_CLICKED:
    case EVENT_MOUSE_PRESSED:
    case EVENT_MOUSE_RELEASED:
        return e.data.mouse.button <= max_mouse_button;
    default:
        return false;
    }
}

inline bool valid_sdl_event(const SDL_Event &e)
{
    switch (e.type) {
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        return e.gaxis.axis < SDL_GAMEPAD_AXIS_COUNT;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        return e.gbutton.button < SDL_GAMEPAD_BUTTON_COUNT;
    case SDL_EVENT_GAMEPAD_ADDED:
    case SDL_EVENT_GAMEPAD_REMOVED:
        return true;
    default:
        return false;
    }
}

/* Bounds-checked reader over untrusted bytes */
class reader {
    const unsigned char *m_data;
    size_t m_len, m_pos{0};

public:
    reader(const unsigned char *data, size_t len) : m_data(data), m_len(data ? len : 0) {}

    size_t left() const { return m_len - m_pos; }

    const unsigned char *take(size_t n)
    {
        if (n > left())
            return nullptr;
        auto *p = m_data + m_pos;
        m_pos += n;
        return p;
    }

    template<class T> bool copy(T &out)
    {
        auto *p = take(sizeof(T));
        if (!p)
            return false;
        std::memcpy(&out, p, sizeof(T));
        return true;
    }
};

/* Returns false, and leaves out.events empty, if any part of the packet is malformed */
inline bool parse(const unsigned char *data, size_t len, packet &out)
{
    out = {};
    reader r(data, len);

    auto *name = r.take(name_field_size);
    if (!name)
        return false;
    out.client_name = sanitize(reinterpret_cast<const char *>(name), name_field_size);
    if (out.client_name.empty())
        return false;

    bool ok = true;
    while (ok && r.left() > 0) {
        if (out.events.size() >= max_events_per_packet) {
            ok = false;
            break;
        }

        uint8_t kind{};
        event ev;
        ok = r.copy(kind);
        if (ok && kind == static_cast<uint8_t>(event_kind::uiohook)) {
            ev.kind = event_kind::uiohook;
            ok = r.copy(ev.uiohook) && valid_uiohook_event(ev.uiohook);
        } else if (ok && kind == static_cast<uint8_t>(event_kind::sdl)) {
            ev.kind = event_kind::sdl;
            ok = r.copy(ev.sdl) && valid_sdl_event(ev.sdl);
            if (ok && ev.sdl.type == SDL_EVENT_GAMEPAD_ADDED) {
                uint8_t name_len{};
                const unsigned char *gp_name = nullptr;
                ok = r.copy(name_len) && (gp_name = r.take(name_len)) != nullptr;
                if (ok)
                    ev.gamepad_name = sanitize(reinterpret_cast<const char *>(gp_name), name_len);
            }
        } else {
            ok = false;
        }

        if (ok)
            out.events.push_back(std::move(ev));
    }

    if (!ok) {
        out.events.clear();
        return false;
    }
    return true;
}

}
