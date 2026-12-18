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

#include "config.hpp"
#include "settings.h"
#include "log.h"
#include <QDir>
#include <QRandomGenerator>
#include <obs-frontend-api.h>

namespace io_config {
config_t *instance = nullptr;
input_filter io_window_filters; /* Global filters */
std::mutex filter_mutex;        /* Thread safety for writing/reading filters */
bool enable_input_control = false;
bool enable_websocket_server = false;
bool enable_gamepad_hook = true;
bool enable_uiohook = true;
bool enable_overlay_source = true;
bool regex = false;
bool log_flag = false;
bool ds_enhanced_mode = false;
int filter_mode = 0;
uint16_t server_refresh_rate = 250;
uint16_t server_port = 1608;
uint16_t wss_port = 16899;
std::string wss_bind_address;
std::atomic<bool> wss_accept_remote_input{false};
std::atomic<bool> wss_require_token{false};

namespace {
std::mutex wss_token_mutex;
std::string wss_token;

/* Bumped when a release changes websocket defaults for security reasons, so
 * existing installs are moved to the safer values once */
constexpr int64_t current_wss_security_version = 1;
}

std::string get_wss_token()
{
    std::lock_guard<std::mutex> lock(wss_token_mutex);
    return wss_token;
}

void set_wss_token(const std::string &token)
{
    std::lock_guard<std::mutex> lock(wss_token_mutex);
    wss_token = token;
}

std::string generate_wss_token()
{
    static const char hex[] = "0123456789abcdef";
    std::string token;
    token.reserve(64);
    auto *rng = QRandomGenerator::system(); /* backed by the OS secure generator */
    for (int i = 0; i < 32; i++) {
        auto byte = static_cast<uint8_t>(rng->bounded(256));
        token.push_back(hex[byte >> 4]);
        token.push_back(hex[byte & 0xf]);
    }
    return token;
}
std::atomic<uint16_t> last_keycode;
std::atomic<uint16_t> last_mouse_button;
std::atomic<uint16_t> last_sdl_gamepad_button;
std::atomic<uint16_t> last_sdl_gamepad_axis;

void set_defaults()
{
    instance = obs_frontend_get_app_config();
    CDEF_BOOL(S_UIOHOOK, enable_uiohook);
    CDEF_BOOL(S_GAMEPAD, enable_gamepad_hook);
    CDEF_BOOL(S_OVERLAY, enable_overlay_source);

    /* Only reachable from this machine unless the user changes it */
    CDEF_STR(S_WSS_ADDRESS, "127.0.0.1");
    CDEF_STR(S_WSS_TOKEN, "");
    CDEF_BOOL(S_WSS_REQUIRE_TOKEN, wss_require_token);
    CDEF_BOOL(S_WSS_REMOTE_INPUT, wss_accept_remote_input);
    CDEF_INT(S_WSS_SECURITY_VERSION, 0);
    CDEF_BOOL(S_LOGGING, log_flag);
    CDEF_INT(S_PORT, server_port);
    CDEF_INT(S_WSS_PORT, wss_port);
    CDEF_BOOL(S_ENABLE_WSS, enable_websocket_server);
    CDEF_INT(S_REFRESH, server_refresh_rate);
    CDEF_INT(S_FILTER_MODE, filter_mode);
    CDEF_BOOL(S_DS_ENHANCED_MODE, ds_enhanced_mode);
    CDEF_BOOL(S_CONTROL, enable_input_control);
    CDEF_BOOL(S_REGEX, regex);
}

void load()
{
    enable_uiohook = CGET_BOOL(S_UIOHOOK);
    enable_gamepad_hook = CGET_BOOL(S_GAMEPAD);
    enable_websocket_server = CGET_BOOL(S_ENABLE_WSS);
    enable_input_control = CGET_BOOL(S_CONTROL);
    filter_mode = static_cast<int>(CGET_INT(S_FILTER_MODE));

    server_port = static_cast<uint16_t>(CGET_INT(S_PORT));
    wss_port = static_cast<uint16_t>(CGET_INT(S_WSS_PORT));
    log_flag = CGET_BOOL(S_LOGGING);
    server_refresh_rate = static_cast<uint16_t>(CGET_INT(S_REFRESH));
    wss_bind_address = CGET_STR(S_WSS_ADDRESS);
    wss_require_token = CGET_BOOL(S_WSS_REQUIRE_TOKEN);
    wss_accept_remote_input = CGET_BOOL(S_WSS_REMOTE_INPUT);

    std::string token = CGET_STR(S_WSS_TOKEN);
    bool changed = false;
    if (token.size() < 32) {
        token = generate_wss_token();
        CSET_STR(S_WSS_TOKEN, token.c_str());
        changed = true;
    }
    set_wss_token(token);

    if (CGET_INT(S_WSS_SECURITY_VERSION) < current_wss_security_version) {
        /* Older versions listened on every network interface by default */
        if (wss_bind_address == "0.0.0.0") {
            wss_bind_address = "127.0.0.1";
            CSET_STR(S_WSS_ADDRESS, wss_bind_address.c_str());
            binfo("Websocket server now only listens on 127.0.0.1. Change the address in the "
                  "input-overlay settings to accept connections from other machines.");
        }
        CSET_INT(S_WSS_SECURITY_VERSION, current_wss_security_version);
        changed = true;
    }
    if (changed)
        config_save_safe(instance, "tmp", nullptr);
    regex = CGET_BOOL(S_REGEX);
    ds_enhanced_mode = CGET_BOOL(S_DS_ENHANCED_MODE);
}

void save()
{
    /* Window filters are directly saved in formAccept */
    CSET_BOOL(S_UIOHOOK, enable_uiohook);
    CSET_BOOL(S_GAMEPAD, enable_gamepad_hook);
    CSET_BOOL(S_CONTROL, enable_input_control);
    CSET_BOOL(S_OVERLAY, enable_overlay_source);
    CSET_INT(S_PORT, server_port);
    CSET_INT(S_REFRESH, server_refresh_rate);
    CSET_BOOL(S_LOGGING, log_flag);
    CSET_BOOL(S_REGEX, regex);
    CSET_INT(S_WSS_PORT, wss_port);
    CSET_BOOL(S_ENABLE_WSS, enable_websocket_server);
    CSET_STR(S_WSS_ADDRESS, wss_bind_address.c_str());
    CSET_BOOL(S_WSS_REQUIRE_TOKEN, wss_require_token);
    CSET_BOOL(S_WSS_REMOTE_INPUT, wss_accept_remote_input);
    CSET_STR(S_WSS_TOKEN, get_wss_token().c_str());
    CSET_INT(S_FILTER_MODE, filter_mode);
    CSET_BOOL(S_DS_ENHANCED_MODE, ds_enhanced_mode);
    /* OBS only writes its config on a clean exit, so save right away */
    config_save_safe(instance, "tmp", nullptr);
}

}
