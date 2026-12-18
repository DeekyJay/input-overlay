## input-overlay client
headless application which runs in the background and sends
input events to obs over the network.

### Setting up the plugin
In OBS, open the input-overlay settings and on the WebSocket server tab:

1. Turn on the websocket server.
2. Turn on **Accept input from io_client (remote input)**. It's off by default,
   and the plugin ignores input from clients until it's on.
3. If the client runs on another computer, change the address from `127.0.0.1`
   to this computer's LAN address (or `0.0.0.0`), and copy the access token.

### Running the client
```
io_client -a ws://192.168.0.10:16899/ -n my-pc -t <access token> -k -m -g
```

Clients on other computers must send the access token; without it the plugin
refuses the connection. A client on the same computer as OBS doesn't need it,
unless "Require the token from local overlays too" is on.

Traffic is NOT encrypted, so the token and your input can be read by anyone
on the same network. Only use this on networks you trust, or tunnel the
connection (for example over SSH or a VPN such as WireGuard/Tailscale) and
keep the plugin listening on `127.0.0.1`.
