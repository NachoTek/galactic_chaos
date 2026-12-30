import os
import sys
from threading import Thread
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from http.client import HTTPConnection


class Relay(BaseHTTPRequestHandler):
    def forward(self):
        size = int(self.headers.get("Content-Length", "0"))
        allowed = os.environ.get("FORGEJO_CONTAINER_ADDRESS", "172.18.0.2")
        if self.client_address[0] != allowed or not 0 <= size <= 1048576:
            self.send_response(403)
            self.end_headers()
            return
        connection = HTTPConnection("127.0.0.1", 18776, timeout=4)
        try:
            headers = {
                key: value for key, value in self.headers.items()
                if key.lower() in {
                    "content-type", "x-forgejo-event", "x-forgejo-event-type",
                    "x-forgejo-delivery", "x-forgejo-signature",
                    "x-gitea-delivery", "x-github-delivery",
                }
            }
            connection.request(
                self.command, self.path,
                self.rfile.read(size) if size else None, headers)
            response = connection.getresponse()
            body = response.read()
            self.send_response(response.status)
            self.send_header("Content-Type", response.getheader("Content-Type", "application/json"))
            self.end_headers()
            self.wfile.write(body)
        finally:
            connection.close()

    do_GET = do_POST = forward

    def log_message(self, *args):
        pass


def exit_on_disconnect():
    sys.stdin.buffer.read()
    os._exit(0)


Thread(target=exit_on_disconnect, daemon=True).start()
bind = os.environ.get("FORGEJO_RELAY_BIND", "172.18.0.1")
port = int(os.environ.get("FORGEJO_RELAY_PORT", "18775"))
ThreadingHTTPServer((bind, port), Relay).serve_forever()
