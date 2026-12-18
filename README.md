![logo](./docs/io.png)

[![Push to main](https://github.com/DeekyJay/input-overlay/actions/workflows/push.yaml/badge.svg)](https://github.com/DeekyJay/input-overlay/actions/workflows/push.yaml)
[![Security tests](https://github.com/DeekyJay/input-overlay/actions/workflows/security-tests.yaml/badge.svg)](https://github.com/DeekyJay/input-overlay/actions/workflows/security-tests.yaml)

> **This is DeekyJay's security-hardened fork of
> [univrsal/input-overlay](https://github.com/univrsal/input-overlay).**
> input-overlay was created by univrsal; this fork is maintained by Derek Jensen
> ([DeekyJay](https://github.com/DeekyJay)) and adds the security changes described
> [below](#security). Problems with this fork's builds should not be reported upstream.

Show keyboard, mouse and gamepad input on stream.\
Available for OBS Studio on Windows and Linux (64bit).
Head over to [releases](https://github.com/DeekyJay/input-overlay/releases) for this fork's binaries
(upstream releases are [here](https://github.com/univrsal/input-overlay/releases)).

## [Wiki](https://github.com/univrsal/input-overlay/wiki)
## [Installation](https://github.com/univrsal/input-overlay/wiki/Installation)
## Security
input-overlay reads all keyboard, mouse and gamepad input on the computer, the same
way a keylogger does; that's how it can show your input. It doesn't send that input
anywhere unless you turn on the **websocket server** in its settings (off by default).

When the websocket server is on:
- It listens on `127.0.0.1` (this computer only) unless you change the address.
- Overlays on this computer (OBS browser sources, pages served from localhost, local
  HTML files opened in Chrome or Edge) connect without a token. Websites open in a
  browser can't connect, so they can't read your keystrokes. Local HTML files opened in
  Firefox report no origin (`null`), which websites can fake, so they need the token.
- Anything else, including every client on another computer, needs the access token
  shown in the settings: add `?token=<access token>` to the websocket address.
  The bundled HTML overlays pass `?token=` from their own address through.
- Input sent by io_client is ignored unless "Accept input from io_client" is on.
- Traffic is not encrypted. Only listen on a LAN address on networks you trust, or
  tunnel the connection (SSH, WireGuard, Tailscale) and keep `127.0.0.1`.

Release downloads come with a `SHA256SUMS` file and a signed build provenance
attestation. To check a file was built by this repository's GitHub Actions:
```
gh attestation verify input-overlay-<version>-windows-x64-Installer.exe --repo <owner>/input-overlay
```
The Windows installer isn't Authenticode signed, so Windows SmartScreen may warn about it.
The bundled SDL3 binaries are the official release files, checked at build time; see
[deps/sdl3/PROVENANCE.md](deps/sdl3/PROVENANCE.md).

## Credits
input-overlay depends on [libuiohook](https://github.com/kwhat/libuiohook) by [kwhat](https://github.com/kwhat) (through [TolikPylypchuk's fork](https://github.com/TolikPylypchuk/libuiohook), pinned to a commit) licensed under the [GNU General Public License v3.0](https://www.gnu.org/licenses/gpl-3.0.txt), [mongoose](https://github.com/cesanta/mongoose) licensed under the [GNU General Public License v2.0](https://www.gnu.org/licenses/gpl-2.0.txt), [SDL3](https://libsdl.org) licensed under the [zlib license](https://www.zlib.net/zlib_license.html).

## More Information:
- [OBS resource page](https://obsproject.com/forum/resources/input-overlay.552/)
- [Config creation tool](https://univrsal.github.io/input-overlay/cct/)
- [Convert old *.ini presets to JSON (WIP)](https://univrsal.github.io/input-overlay/converter/)
