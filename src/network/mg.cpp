#include "mg.hpp"

#include <algorithm>
#include <atomic>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>
#include "remote_connection.hpp"
#include "wss_auth.hpp"
#include "../util/config.hpp"
#include "../util/log.h"
#include "../util/settings.h"

#ifdef _WIN32
#include "../util/obs_util.hpp"
#else
#include <util/threading.h>
#endif

extern "C" {
#include <mongoose.h>
}

namespace mg {

/* Limits that keep a misbehaving or hostile client from using up memory */
constexpr size_t max_clients = 16;
constexpr size_t max_queued_messages = 4096;
constexpr size_t max_send_backlog = 1024 * 1024; /* bytes waiting for a client that doesn't read */
constexpr size_t max_token_length = 128;

/* Flags kept in mg_connection::data */
enum conn_flag : char {
    flag_none = 0,
    flag_ws = 1,           /* passed the auth check and was upgraded to a websocket */
    flag_remote_input = 2, /* sends input (io_client); doesn't receive events */
};

struct mg_mgr mgr{};
std::mutex poll_mutex; /* guards web_sockets and message_queue */
std::vector<struct mg_connection *> web_sockets;
std::deque<std::string> message_queue;
std::atomic<size_t> client_count{0};
std::thread thread_handle;
std::atomic<bool> thread_flag;

static bool is_loopback(const struct mg_addr &a)
{
    if (!a.is_ip6)
        return a.addr.ip[0] == 127;
    static const uint8_t v6_loopback[16] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1};
    static const uint8_t v4_mapped[12] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0xff, 0xff};
    if (std::memcmp(a.addr.ip, v6_loopback, sizeof(v6_loopback)) == 0)
        return true;
    return std::memcmp(a.addr.ip, v4_mapped, sizeof(v4_mapped)) == 0 && a.addr.ip[12] == 127;
}

static std::string peer_name(struct mg_connection *c)
{
    char buf[64]{};
    mg_snprintf(buf, sizeof(buf), "%M", mg_print_ip, &c->rem);
    return buf;
}

static void handle_handshake(struct mg_connection *c, struct mg_http_message *hm)
{
    if (!mg_match(hm->uri, mg_str("/"), nullptr)) {
        mg_http_reply(c, 404, "Content-Type: text/plain\r\n", "Not found\n");
        c->is_draining = 1;
        return;
    }

    wss_auth::request req;
    req.peer_is_loopback = is_loopback(c->rem);
    if (auto *origin = mg_http_get_header(hm, "Origin")) {
        req.has_origin = true;
        req.origin.assign(origin->buf, origin->len);
    }
    char token[max_token_length + 1]{};
    if (mg_http_get_var(&hm->query, "token", token, sizeof(token)) > 0)
        req.token = token;

    const auto result = wss_auth::check(req, io_config::get_wss_token(), io_config::wss_require_token);
    if (result != wss_auth::decision::allow) {
        bwarn("Websocket connection from %s %s%s%.200s", peer_name(c).c_str(), wss_auth::describe(result),
              req.has_origin ? ", origin: " : "", req.has_origin ? req.origin.c_str() : "");
        mg_http_reply(c, 403, "Content-Type: text/plain\r\n", "Forbidden\n");
        c->is_draining = 1;
        return;
    }

    if (client_count >= max_clients) {
        bwarn("Websocket connection from %s rejected: too many clients", peer_name(c).c_str());
        mg_http_reply(c, 503, "Content-Type: text/plain\r\n", "Too many clients\n");
        c->is_draining = 1;
        return;
    }

    mg_ws_upgrade(c, hm, nullptr);
    if (!c->is_websocket)
        return; /* not an upgrade request: mongoose has replied 426 and is closing it */
    c->data[0] = flag_ws;

    std::lock_guard<std::mutex> lock(poll_mutex);
    if (web_sockets.empty()) // we don't want stale events
        message_queue.clear();
    web_sockets.emplace_back(c);
    client_count = web_sockets.size();
    bdebug("Websocket client %s connected", peer_name(c).c_str());
}

void event_handler(struct mg_connection *c, int ev, void *ev_data)
{
    if (ev == MG_EV_HTTP_MSG) {
        handle_handshake(c, static_cast<struct mg_http_message *>(ev_data));
    } else if (ev == MG_EV_WS_MSG) {
        auto *wm = static_cast<struct mg_ws_message *>(ev_data);
        if ((wm->flags & 0x0F) != WEBSOCKET_OP_BINARY)
            return; /* text messages from clients have no meaning */

        if (!io_config::wss_accept_remote_input) {
            if (!(c->data[0] & flag_remote_input))
                bwarn("Ignoring input sent by %s: remote input is turned off in the settings",
                      peer_name(c).c_str());
            c->data[0] |= flag_remote_input;
            return;
        }
        c->data[0] |= flag_remote_input;
        network::process_remote_event(c, reinterpret_cast<unsigned char *>(wm->data.buf), wm->data.len);
    } else if (ev == MG_EV_CLOSE) {
        if (c->data[0] & flag_ws) {
            std::lock_guard<std::mutex> lock(poll_mutex);
            web_sockets.erase(std::remove(web_sockets.begin(), web_sockets.end(), c), web_sockets.end());
            client_count = web_sockets.size();
        }
    }
}

void thread_method()
{
    os_set_thread_name("inputovrly-mg");

    while (thread_flag) {
        mg_mgr_poll(&mgr, 5);
        std::lock_guard<std::mutex> lock(poll_mutex);
        while (!message_queue.empty()) {
            const auto &msg = message_queue.front(); /* oldest first */
            for (auto *socket : web_sockets) {
                // Remote input clients only send events and shouldn't receive any
                if (socket->is_draining || socket->is_closing || (socket->data[0] & flag_remote_input))
                    continue;
                if (socket->send.len > max_send_backlog) {
                    bwarn("Dropping websocket client %s: it isn't reading events", peer_name(socket).c_str());
                    socket->is_closing = 1;
                    continue;
                }
                mg_ws_send(socket, msg.c_str(), msg.length(), WEBSOCKET_OP_TEXT);
            }
            message_queue.pop_front();
        }
    }
}

static void log_char(char ch, void *)
{
    static thread_local std::string line;
    if (ch == '\n') {
        if (!line.empty())
            bdebug("%s", line.c_str());
        line.clear();
    } else if (line.size() < 512) {
        line.push_back(ch);
    }
}

bool start(const std::string &addr)
{
    if (thread_flag)
        return true;
    /* Errors only: debug output would include request lines, and with them tokens */
    mg_log_set(MG_LL_ERROR);
    mg_log_set_fn(log_char, nullptr);
    mg_mgr_init(&mgr);
    auto *nc = mg_http_listen(&mgr, addr.c_str(), event_handler, nullptr);
    if (!nc) {
        berr("Failed to start mongoose listener");
        mg_mgr_free(&mgr);
        return false;
    }
    binfo("Websocket server listening on %s", addr.c_str());

    thread_flag = true;
    thread_handle = std::thread(thread_method);
    return true;
}

void stop()
{
    if (!thread_flag)
        return;
    binfo("Stopping web socket server running on %ld", CGET_INT(S_WSS_PORT));
    thread_flag = false;
    if (thread_handle.joinable())
        thread_handle.join();
    mg_mgr_free(&mgr);
    std::lock_guard<std::mutex> lock(poll_mutex);
    web_sockets.clear();
    message_queue.clear();
    client_count = 0;
}

void queue_message(const std::string &msg)
{
    if (msg.empty())
        return;
    if (message_queue.size() >= max_queued_messages)
        message_queue.pop_front();
    message_queue.emplace_back(msg);
}

bool can_queue_message()
{
    return thread_flag && client_count > 0;
}
}
