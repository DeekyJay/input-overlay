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
 * Decides whether a websocket client may connect. Kept free of OBS, Qt and
 * mongoose so it can be unit tested on its own.
 *
 * Policy:
 *  - A client that presents the right token (?token=... in the URL) is let in.
 *  - Otherwise, when "require token" is off, a client is let in only if it
 *    connects from this machine (loopback) AND either sends no Origin header
 *    (native programs such as io_client) or an Origin that is a local page:
 *    an OBS browser source local file, a file:// page or a localhost page.
 *    This keeps the bundled HTML overlays working without a token, while a
 *    website open in a normal browser (Origin https://example.com) can't
 *    connect and read keystrokes, even through DNS rebinding.
 *  - Clients on other machines always need the token.
 */

#include <cctype>
#include <cstddef>
#include <string>

namespace wss_auth {

enum class decision {
    allow,
    deny_origin, /* local client, but the page's origin isn't a local one */
    deny_token,  /* token missing or wrong where one is needed */
};

struct request {
    bool peer_is_loopback{false};
    bool has_origin{false};
    std::string origin;
    std::string token; /* empty if the client sent none */
};

inline std::string to_lower(std::string s)
{
    for (auto &c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

/* Compares in time that depends only on the lengths, so a remote client can't
 * guess the token one character at a time by measuring response times */
inline bool constant_time_equals(const std::string &a, const std::string &b)
{
    if (a.size() != b.size())
        return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < a.size(); i++)
        diff |= static_cast<unsigned char>(a[i] ^ b[i]);
    return diff == 0;
}

inline bool is_port_suffix(const std::string &s)
{
    if (s.empty())
        return true;
    if (s[0] != ':' || s.size() < 2 || s.size() > 6)
        return false;
    for (size_t i = 1; i < s.size(); i++) {
        if (!std::isdigit(static_cast<unsigned char>(s[i])))
            return false;
    }
    return true;
}

inline bool is_trusted_local_origin(const std::string &raw_origin)
{
    const auto origin = to_lower(raw_origin);

    /* OBS browser sources with "Local file" checked use http://absolute,
     * Chromium reports file:// pages as "file://".
     * "null" is deliberately not trusted: any website can produce it with a
     * sandboxed iframe or a data: URL. Pages that send it (e.g. file:// pages
     * in Firefox) have to pass ?token= instead. */
    if (origin == "file://" || origin == "http://absolute")
        return true;

    std::string rest;
    if (origin.rfind("http://", 0) == 0)
        rest = origin.substr(7);
    else if (origin.rfind("https://", 0) == 0)
        rest = origin.substr(8);
    else
        return false;

    for (const char *host : {"localhost", "127.0.0.1", "[::1]"}) {
        const std::string h(host);
        if (rest.rfind(h, 0) == 0 && is_port_suffix(rest.substr(h.size())))
            return true;
    }
    return false;
}

inline decision check(const request &req, const std::string &configured_token, bool require_token)
{
    if (!configured_token.empty() && constant_time_equals(req.token, configured_token))
        return decision::allow;

    if (require_token || !req.peer_is_loopback)
        return decision::deny_token;

    if (req.has_origin && !is_trusted_local_origin(req.origin))
        return decision::deny_origin;

    return decision::allow;
}

inline const char *describe(decision d)
{
    switch (d) {
    case decision::allow:
        return "allowed";
    case decision::deny_origin:
        return "rejected: page origin is not a local page";
    case decision::deny_token:
        return "rejected: missing or wrong token";
    }
    return "rejected";
}

}
