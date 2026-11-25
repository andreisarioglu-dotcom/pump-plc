#!/bin/bash
# ============================================================================
# update_over_lan.sh — put 2.x on a controller that still runs 1.x, with no USB
# cable and without publishing anything.
#
#   tools/update_over_lan.sh        (Mac on the same network as the controller)
#
# Why: 1.x has the WiFi and mailbox passwords compiled in. The public firmware on
# GitHub has none, so a 1.x controller updated straight from GitHub could come up
# with no WiFi. This serves the PRIVATE build (your config.h inside) from this Mac
# over HTTPS; on its first start 2.x copies the passwords into the controller's own
# memory, and from then on it updates itself from GitHub.
#
# The private build never leaves this Mac and the controller.
# ============================================================================
set -euo pipefail
cd "$(dirname "$0")/.."
PIO="$(command -v pio || echo "$HOME/.platformio/penv/bin/pio")"
PORT=8443
DIR=ota-private
VER=$(grep -E '^#define FW_VERSION' src/config.h | sed -E 's/[^"]*"([^"]*)".*/\1/')
IP=$(ipconfig getifaddr en0 2>/dev/null || ipconfig getifaddr en1 2>/dev/null || true)
[ -n "$IP" ] || { echo "This Mac has no network address (WiFi off?)."; exit 1; }

echo ">> Build (private: your passwords inside, stays on this Mac)"
"$PIO" run -e esp32s3_relay
mkdir -p "$DIR"
cp "$HOME/.pio-build/pump-plc/build/esp32s3_relay/firmware.bin" "$DIR/firmware.bin"
MD5=$(md5 -q "$DIR/firmware.bin")
SIZE=$(wc -c < "$DIR/firmware.bin" | tr -d ' ')
printf '%s\n%s\n%s\n' "$VER" "$MD5" "$SIZE" > "$DIR/version.txt"
[ -f "$DIR/key.pem" ] || openssl req -x509 -newkey rsa:2048 -nodes -days 30 -subj "/CN=pump-plc-update" \
    -keyout "$DIR/key.pem" -out "$DIR/cert.pem" >/dev/null 2>&1

cat <<MSG

Serving v$VER at  https://$IP:$PORT

On the controller's page (http://192.168.1.84), card "Firmware (Remote OTA)":
  1. Update URL:   https://$IP:$PORT
  2. Save OTA Settings
  3. Check for Update Now
The pump goes OFF, the controller restarts (about a minute) and comes back as $VER.
If macOS asks whether Python may accept incoming connections: Allow.
When the page shows $VER, come back here and press Ctrl+C.

MSG
python3 - "$DIR" "$PORT" <<'PY'
import http.server, ssl, sys, os, functools
d, port = sys.argv[1], int(sys.argv[2])
class H(http.server.SimpleHTTPRequestHandler):
    def do_GET(self):
        # only the two files the controller asks for (never the key)
        name = self.path.split('?')[0].lstrip('/')
        if name not in ('version.txt', 'firmware.bin'):
            self.send_error(404); return
        super().do_GET()
ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
ctx.load_cert_chain(os.path.join(d, 'cert.pem'), os.path.join(d, 'key.pem'))
srv = http.server.ThreadingHTTPServer(('0.0.0.0', port), functools.partial(H, directory=d))
srv.socket = ctx.wrap_socket(srv.socket, server_side=True)
try: srv.serve_forever()
except KeyboardInterrupt: print('\nstopped')
PY
