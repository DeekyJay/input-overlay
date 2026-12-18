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

#include "remote_connection.hpp"
#include "websocket_server.hpp"
#include "../util/log.h"
#include "../util/config.hpp"
#include <remote_protocol.hpp>
#include <obs-module.h>
#include <util/platform.h>
#include <thread>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>

#if __linux__
#include <ifaddrs.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#elif _WIN32
#include <winsock2.h>
#include <iphlpapi.h>
#pragma comment(lib, "iphlpapi.lib")
#pragma comment(lib, "ws2_32.lib")
namespace network {
void iterate_ips(char *buf, DWORD buflen);
}
#endif

namespace network {
/* Caps on what a remote client can make the plugin keep in memory */
constexpr size_t max_remote_clients = 32;
constexpr size_t max_remote_gamepads = 16;

bool local_input = false; /* True if either of the local hooks is running */
std::mutex remote_data_map_mutex;
std::unordered_map<std::string, std::shared_ptr<input_data>> remote_data;

QString get_local_ip()
{
    char local_ip[64] = "127.0.0.1\0";
    /* Get ip of first interface */
#if _WIN32
    iterate_ips(local_ip, 64);
#elif __linux__
    struct ifaddrs *addrs = nullptr;
    if (getifaddrs(&addrs) != 0)
        return local_ip;
    struct ifaddrs *tmp = addrs;
    while (tmp) {
        if (tmp->ifa_addr && tmp->ifa_addr->sa_family == AF_INET) {
            struct sockaddr_in *p_addr = (struct sockaddr_in *)tmp->ifa_addr;
            if (tmp->ifa_name != std::string("lo")) {
                snprintf(local_ip, sizeof(local_ip), "%s", inet_ntoa(p_addr->sin_addr));
                break;
            }
        }
        tmp = tmp->ifa_next;
    }
    freeifaddrs(addrs);
#endif
    return local_ip;
}

/* Looks up without inserting, so made-up device ids can't grow the map */
static std::string gamepad_name_for(input_data *data, SDL_JoystickID id)
{
    auto it = data->remote_gamepad_names.find(id);
    return it == data->remote_gamepad_names.end() ? std::string() : it->second;
}

void process_remote_event(struct mg_connection *ws, unsigned char *bytes, size_t len)
{
    remote_protocol::packet packet;
    if (!remote_protocol::parse(bytes, len, packet)) {
        bwarn("Dropping malformed input packet from remote client '%s'", packet.client_name.c_str());
        return;
    }

    using entry = decltype(remote_data)::value_type;
    entry *client{};

    // A connection is bound to the client name in its first packet: fn_data
    // keeps a pointer to that remote_data entry, which also saves a map lookup
    // for every packet. Entries are never erased and unordered_map nodes don't
    // move on rehash, so the pointer outlives the connection. If remote_data
    // is ever cleaned up we'd have to make sure the websocket is gone first.
    if (ws->fn_data) {
        client = static_cast<entry *>(ws->fn_data);
    } else {
        std::lock_guard<std::mutex> lock(remote_data_map_mutex);
        auto data = remote_data.find(packet.client_name);
        if (data == remote_data.end()) {
            if (remote_data.size() >= max_remote_clients) {
                bwarn("Ignoring remote client '%s': already tracking %zu clients", packet.client_name.c_str(),
                      remote_data.size());
                return;
            }
            data = remote_data.emplace(packet.client_name, std::make_shared<input_data>()).first;
        }
        client = &*data;
        ws->fn_data = client;
    }

    /* Events are attributed by name, so one connection can't speak for other clients */
    if (packet.client_name != client->first) {
        bwarn("Closing connection from remote client '%s': it switched its name to '%s'", client->first.c_str(),
              packet.client_name.c_str());
        ws->is_draining = 1;
        return;
    }

    input_data *client_data = client->second.get();
    auto const blocked = io_config::io_window_filters.input_blocked();
    const auto &client_name = client->first;

    for (auto &event : packet.events) {
        if (event.kind == remote_protocol::event_kind::uiohook) {
            auto *ev = &event.uiohook;
            std::lock_guard<std::mutex> lock(client_data->m_mutex);
            client_data->dispatch_uiohook_event(ev);

            if (!blocked)
                wss::dispatch_uiohook_event(ev, client_name);
            continue;
        }

        /* The parser has checked the event type and that axis and button
         * indexes fit the arrays they are stored in */
        auto *ev = &event.sdl;
        switch (ev->type) {
        case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
            std::lock_guard<std::mutex> lock(client_data->m_mutex);
            auto name = gamepad_name_for(client_data, ev->gdevice.which);
            client_data->gamepad_axis[name][ev->gaxis.axis] = static_cast<float>(ev->gaxis.value) / INT16_MAX;
        } break;
        case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
        case SDL_EVENT_GAMEPAD_BUTTON_UP: {
            std::lock_guard<std::mutex> lock(client_data->m_mutex);
            auto name = gamepad_name_for(client_data, ev->gdevice.which);
            client_data->gamepad_buttons[name][ev->gbutton.button] = ev->gbutton.down;
        } break;
        case SDL_EVENT_GAMEPAD_ADDED: {
            std::lock_guard<std::mutex> lock(client_data->m_mutex);
            if (client_data->remote_gamepad_names.size() >= max_remote_gamepads &&
                !client_data->remote_gamepad_names.count(ev->gdevice.which)) {
                bwarn("Ignoring gamepad from '%s': too many gamepads", client_name.c_str());
                continue;
            }
            binfo("Gamepad '%s' connected to '%s'", event.gamepad_name.c_str(), client_name.c_str());
            client_data->remote_gamepad_names[ev->gdevice.which] = event.gamepad_name;
            break;
        }
        case SDL_EVENT_GAMEPAD_REMOVED: {
            std::lock_guard<std::mutex> lock(client_data->m_mutex);
            auto gamepad_name = gamepad_name_for(client_data, ev->gdevice.which);
            binfo("Gamepad '%s' disconnected from '%s'", gamepad_name.c_str(), client_name.c_str());
            client_data->remote_gamepad_names.erase(ev->gdevice.which);
            client_data->gamepad_buttons.erase(gamepad_name);
            client_data->gamepad_axis.erase(gamepad_name);
            break;
        }
        default:
            continue;
        }

        if (!blocked) {
            std::lock_guard<std::mutex> lock(client_data->m_mutex);
            wss::dispatch_sdl_event(ev, client_name, client_data);
        }
    }
}

#ifdef _WIN32
void iterate_ips(char *buf, DWORD buflen)
{
    // Initialize Winsock
    WSADATA wsaData;
    int result = WSAStartup(MAKEWORD(2, 2), &wsaData);
    if (result != 0) {
        printf("WSAStartup failed: %d\n", result);
        return;
    }

    // Call GetAdaptersAddresses to retrieve the network interface information
    ULONG family = AF_INET;
    ULONG flags = GAA_FLAG_INCLUDE_PREFIX | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    PIP_ADAPTER_ADDRESSES addresses = nullptr;
    ULONG size = 0;
    result = GetAdaptersAddresses(family, flags, nullptr, addresses, &size);
    if (result == ERROR_BUFFER_OVERFLOW) {
        addresses = (PIP_ADAPTER_ADDRESSES)malloc(size);
        result = GetAdaptersAddresses(family, flags, nullptr, addresses, &size);
    }
    if (result != NO_ERROR) {
        printf("GetAdaptersAddresses failed: %d\n", result);
        free(addresses);
        WSACleanup();
        return;
    }

    // Iterate over the list of IP_ADAPTER_ADDRESSES structures and print the IP addresses
    for (PIP_ADAPTER_ADDRESSES addr = addresses; addr != nullptr; addr = addr->Next) {
        for (PIP_ADAPTER_UNICAST_ADDRESS unicast = addr->FirstUnicastAddress; unicast != nullptr;
             unicast = unicast->Next) {
            sockaddr *sa = unicast->Address.lpSockaddr;

            result = WSAAddressToStringA(sa, unicast->Address.iSockaddrLength, nullptr, buf, &buflen);
            if (result == 0) {
                goto end; // accept first ip
            }
        }
    }
end:

    // Free the memory allocated by GetAdaptersAddresses
    free(addresses);

    // Clean up Winsock
    WSACleanup();
}
#endif
}
