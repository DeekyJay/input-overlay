/*
 * Tests for the websocket auth policy and the remote input parser.
 * Neither needs OBS or Qt; build with tests/CMakeLists.txt.
 */

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>
#include <remote_protocol.hpp>
#include "../src/network/wss_auth.hpp"

static int failures = 0;
#define CHECK(cond)                                                       \
    do {                                                                  \
        if (!(cond)) {                                                    \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);   \
            failures++;                                                   \
        }                                                                 \
    } while (0)

using bytes = std::vector<unsigned char>;

template<class T> static void put(bytes &b, const T &v)
{
    auto *p = reinterpret_cast<const unsigned char *>(&v);
    b.insert(b.end(), p, p + sizeof(T));
}

static bytes header(const char *name)
{
    bytes b(remote_protocol::name_field_size, 0);
    std::memcpy(b.data(), name, std::min(std::strlen(name), b.size()));
    return b;
}

static void add_key(bytes &b, uint16_t type, uint16_t keycode)
{
    uiohook_event e{};
    e.type = type;
    e.data.keyboard.keycode = keycode;
    put<uint8_t>(b, 0);
    put(b, e);
}

static void add_sdl(bytes &b, const SDL_Event &e)
{
    put<uint8_t>(b, 1);
    put(b, e);
}

static void test_auth()
{
    using namespace wss_auth;
    const std::string token = "0123456789abcdef0123456789abcdef";

    auto req = [](bool loopback, const char *origin, const char *tok) {
        request r;
        r.peer_is_loopback = loopback;
        r.has_origin = origin != nullptr;
        r.origin = origin ? origin : "";
        r.token = tok ? tok : "";
        return r;
    };

    /* Local overlays and native clients get in without a token */
    CHECK(check(req(true, nullptr, nullptr), token, false) == decision::allow);
    CHECK(check(req(true, "http://absolute", nullptr), token, false) == decision::allow);
    CHECK(check(req(true, "file://", nullptr), token, false) == decision::allow);
    CHECK(check(req(true, "http://localhost:8080", nullptr), token, false) == decision::allow);
    CHECK(check(req(true, "HTTP://LOCALHOST", nullptr), token, false) == decision::allow);
    CHECK(check(req(true, "http://127.0.0.1:5500", nullptr), token, false) == decision::allow);
    CHECK(check(req(true, "https://[::1]:443", nullptr), token, false) == decision::allow);

    /* Websites in a normal browser are refused, including look-alikes */
    CHECK(check(req(true, "https://evil.example", nullptr), token, false) == decision::deny_origin);
    CHECK(check(req(true, "http://localhost.evil.example", nullptr), token, false) == decision::deny_origin);
    CHECK(check(req(true, "http://localhost:80.evil.example", nullptr), token, false) == decision::deny_origin);
    CHECK(check(req(true, "http://127.0.0.1.nip.io", nullptr), token, false) == decision::deny_origin);
    CHECK(check(req(true, "http://localhost:1234567", nullptr), token, false) == decision::deny_origin);
    CHECK(check(req(true, "http://absolute.evil.example", nullptr), token, false) == decision::deny_origin);
    CHECK(check(req(true, "", nullptr), token, false) == decision::deny_origin);
    /* Opaque origins (sandboxed iframes, data: URLs) can come from any website */
    CHECK(check(req(true, "null", nullptr), token, false) == decision::deny_origin);
    CHECK(check(req(true, "NULL", nullptr), token, false) == decision::deny_origin);
    /* ...unless they have the token */
    CHECK(check(req(true, "https://evil.example", token.c_str()), token, false) == decision::allow);
    CHECK(check(req(true, "null", token.c_str()), token, false) == decision::allow);

    /* Other machines always need the right token */
    CHECK(check(req(false, nullptr, nullptr), token, false) == decision::deny_token);
    CHECK(check(req(false, "http://absolute", nullptr), token, false) == decision::deny_token);
    CHECK(check(req(false, nullptr, "wrong"), token, false) == decision::deny_token);
    CHECK(check(req(false, nullptr, "0123456789abcdef0123456789abcdeX"), token, false) == decision::deny_token);
    CHECK(check(req(false, nullptr, token.c_str()), token, false) == decision::allow);

    /* An empty configured token never matches an empty client token */
    CHECK(check(req(false, nullptr, ""), "", false) == decision::deny_token);

    /* Strict mode: even local clients need it */
    CHECK(check(req(true, nullptr, nullptr), token, true) == decision::deny_token);
    CHECK(check(req(true, "http://absolute", nullptr), token, true) == decision::deny_token);
    CHECK(check(req(true, nullptr, token.c_str()), token, true) == decision::allow);

    CHECK(constant_time_equals("abc", "abc"));
    CHECK(!constant_time_equals("abc", "abd"));
    CHECK(!constant_time_equals("abc", "abcd"));
}

static void test_parser_valid()
{
    bytes b = header("my-pc");
    add_key(b, EVENT_KEY_PRESSED, 30);
    add_key(b, EVENT_KEY_RELEASED, 30);

    SDL_Event added{};
    added.type = SDL_EVENT_GAMEPAD_ADDED;
    added.gdevice.which = 7;
    add_sdl(b, added);
    const char pad[] = "Pad\nwith\x1b[31mcontrol";
    put<uint8_t>(b, sizeof(pad) - 1);
    b.insert(b.end(), pad, pad + sizeof(pad) - 1);

    SDL_Event button{};
    button.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    button.gbutton.which = 7;
    button.gbutton.button = SDL_GAMEPAD_BUTTON_COUNT - 1;
    button.gbutton.down = true;
    add_sdl(b, button);

    SDL_Event axis{};
    axis.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
    axis.gaxis.axis = SDL_GAMEPAD_AXIS_COUNT - 1;
    axis.gaxis.value = 1000;
    add_sdl(b, axis);

    remote_protocol::packet p;
    CHECK(remote_protocol::parse(b.data(), b.size(), p));
    CHECK(p.client_name == "my-pc");
    CHECK(p.events.size() == 5);
    if (p.events.size() == 5) {
        CHECK(p.events[0].kind == remote_protocol::event_kind::uiohook);
        CHECK(p.events[0].uiohook.data.keyboard.keycode == 30);
        CHECK(p.events[2].gamepad_name == "Padwith[31mcontrol"); /* control characters removed */
        CHECK(p.events[3].sdl.gbutton.button == SDL_GAMEPAD_BUTTON_COUNT - 1);
    }

    /* A name filling all 64 bytes, with no NUL, is cut at 64 */
    bytes full(remote_protocol::name_field_size, 'A');
    add_key(full, EVENT_KEY_PRESSED, 1);
    CHECK(remote_protocol::parse(full.data(), full.size(), p));
    CHECK(p.client_name.size() == remote_protocol::name_field_size);

    /* Header only: valid, no events */
    bytes only = header("pc");
    CHECK(remote_protocol::parse(only.data(), only.size(), p));
    CHECK(p.events.empty());
}

static void test_parser_rejects()
{
    remote_protocol::packet p;

    /* The out-of-bounds writes the old code allowed */
    {
        bytes b = header("pc");
        SDL_Event e{};
        e.type = SDL_EVENT_GAMEPAD_BUTTON_DOWN;
        e.gbutton.button = 200;
        add_sdl(b, e);
        CHECK(!remote_protocol::parse(b.data(), b.size(), p));
        CHECK(p.events.empty());
    }
    {
        bytes b = header("pc");
        SDL_Event e{};
        e.type = SDL_EVENT_GAMEPAD_AXIS_MOTION;
        e.gaxis.axis = SDL_GAMEPAD_AXIS_COUNT;
        add_sdl(b, e);
        CHECK(!remote_protocol::parse(b.data(), b.size(), p));
    }
    /* Gamepad name longer than what's left in the packet */
    {
        bytes b = header("pc");
        SDL_Event e{};
        e.type = SDL_EVENT_GAMEPAD_ADDED;
        add_sdl(b, e);
        put<uint8_t>(b, 200);
        b.push_back('x');
        CHECK(!remote_protocol::parse(b.data(), b.size(), p));
    }
    /* Gamepad added with its length byte missing */
    {
        bytes b = header("pc");
        SDL_Event e{};
        e.type = SDL_EVENT_GAMEPAD_ADDED;
        add_sdl(b, e);
        CHECK(!remote_protocol::parse(b.data(), b.size(), p));
    }
    /* Truncated event, trailing type byte, unknown type */
    {
        bytes b = header("pc");
        add_key(b, EVENT_KEY_PRESSED, 1);
        b.resize(b.size() - 1);
        CHECK(!remote_protocol::parse(b.data(), b.size(), p));
    }
    {
        bytes b = header("pc");
        add_key(b, EVENT_KEY_PRESSED, 1);
        b.push_back(0);
        CHECK(!remote_protocol::parse(b.data(), b.size(), p));
        CHECK(p.events.empty()); /* nothing from a bad packet is used */
    }
    {
        bytes b = header("pc");
        b.push_back(9);
        CHECK(!remote_protocol::parse(b.data(), b.size(), p));
    }
    /* Unknown uiohook and SDL event types, absurd mouse button */
    {
        bytes b = header("pc");
        add_key(b, 0x77, 1);
        CHECK(!remote_protocol::parse(b.data(), b.size(), p));
    }
    {
        bytes b = header("pc");
        SDL_Event e{};
        e.type = SDL_EVENT_QUIT;
        add_sdl(b, e);
        CHECK(!remote_protocol::parse(b.data(), b.size(), p));
    }
    {
        bytes b = header("pc");
        uiohook_event e{};
        e.type = EVENT_MOUSE_PRESSED;
        e.data.mouse.button = 60000;
        put<uint8_t>(b, 0);
        put(b, e);
        CHECK(!remote_protocol::parse(b.data(), b.size(), p));
    }
    /* Short header, empty name, no data at all */
    {
        bytes b(10, 'a');
        CHECK(!remote_protocol::parse(b.data(), b.size(), p));
        bytes empty = header("");
        CHECK(!remote_protocol::parse(empty.data(), empty.size(), p));
        CHECK(!remote_protocol::parse(nullptr, 0, p));
        bytes ctrl = header("\x01\x02\x03");
        CHECK(!remote_protocol::parse(ctrl.data(), ctrl.size(), p));
    }
    /* Too many events in one packet */
    {
        bytes b = header("pc");
        for (size_t i = 0; i <= remote_protocol::max_events_per_packet; i++)
            add_key(b, EVENT_KEY_PRESSED, 1);
        CHECK(!remote_protocol::parse(b.data(), b.size(), p));
    }
}

/* Random and mutated packets must never crash or read out of bounds
 * (run under AddressSanitizer to catch the latter) */
static void test_parser_fuzz()
{
    std::mt19937 rng(12345);
    bytes seed = header("fuzz");
    add_key(seed, EVENT_KEY_PRESSED, 30);
    SDL_Event added{};
    added.type = SDL_EVENT_GAMEPAD_ADDED;
    add_sdl(seed, added);
    put<uint8_t>(seed, 3);
    seed.insert(seed.end(), {'a', 'b', 'c'});

    size_t accepted = 0;
    for (int i = 0; i < 200000; i++) {
        bytes b;
        if (i % 2) {
            b = seed;
            int flips = 1 + rng() % 8;
            for (int f = 0; f < flips; f++)
                b[rng() % b.size()] = static_cast<unsigned char>(rng());
            b.resize(rng() % (b.size() + 1));
        } else {
            b.resize(rng() % 600);
            for (auto &c : b)
                c = static_cast<unsigned char>(rng());
        }
        /* Copy into an exact-size heap block so ASan sees any overread */
        auto *heap = static_cast<unsigned char *>(std::malloc(b.size() ? b.size() : 1));
        if (!b.empty())
            std::memcpy(heap, b.data(), b.size());
        remote_protocol::packet p;
        if (remote_protocol::parse(heap, b.size(), p)) {
            accepted++;
            for (auto &e : p.events) {
                if (e.kind == remote_protocol::event_kind::sdl) {
                    if (e.sdl.type == SDL_EVENT_GAMEPAD_AXIS_MOTION)
                        CHECK(e.sdl.gaxis.axis < SDL_GAMEPAD_AXIS_COUNT);
                    if (e.sdl.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN || e.sdl.type == SDL_EVENT_GAMEPAD_BUTTON_UP)
                        CHECK(e.sdl.gbutton.button < SDL_GAMEPAD_BUTTON_COUNT);
                }
            }
            CHECK(p.client_name.size() <= remote_protocol::name_field_size);
        }
        std::free(heap);
    }
    std::printf("fuzz: %zu of 200000 inputs parsed as valid\n", accepted);
}

int main()
{
    test_auth();
    test_parser_valid();
    test_parser_rejects();
    test_parser_fuzz();
    if (failures) {
        std::printf("%d check(s) failed\n", failures);
        return 1;
    }
    std::printf("all checks passed\n");
    return 0;
}
