import os
import sys
from threading import Thread
from http.server import BaseHTTPRequestHandler,ThreadingHTTPServer
from http.client import HTTPConnection
class Relay(BaseHTTPRequestHandler):
    def forward(self):
        size=int(self.headers.get('Content-Length','0'))
        if self.client_address[0]!='172.18.0.2' or not 0<=size<=1048576:
            self.send_response(403)
            self.end_headers()
            return
        c=HTTPConnection('127.0.0.1',18773,timeout=4)
        try:
            headers={k:v for k,v in self.headers.items() if k.lower() in {'content-type','x-forgejo-event','x-forgejo-event-type','x-forgejo-delivery','x-forgejo-signature','x-gitea-delivery','x-github-delivery'}}
            c.request(self.command,self.path,self.rfile.read(size) if size else None,headers)
            r=c.getresponse()
            b=r.read()
            self.send_response(r.status)
            self.send_header('Content-Type',r.getheader('Content-Type','application/json'))
            self.end_headers()
            self.wfile.write(b)
        finally:
            c.close()
    do_GET=do_POST=forward
    def log_message(self,*args):
        pass
def exit_on_disconnect():
    sys.stdin.buffer.read()
    os._exit(0)

Thread(target=exit_on_disconnect, daemon=True).start()
ThreadingHTTPServer(('172.18.0.1', 18774), Relay).serve_forever()
