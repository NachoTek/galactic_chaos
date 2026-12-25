from http.server import BaseHTTPRequestHandler,ThreadingHTTPServer
from http.client import HTTPConnection
import json,subprocess
hook=next(x['path'] for x in json.loads(subprocess.check_output(['t3','workflow','hooks','--json'])) if x['name']=='forgejo-ci-dry-run')
class Receiver(BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(204 if self.path=='/health' else 404)
        self.end_headers()
    def do_POST(self):
        size=int(self.headers.get('Content-Length','0'))
        if self.path!=hook or not 0<size<=1048576:
            self.send_response(404)
            self.end_headers()
            return
        connection=HTTPConnection('127.0.0.1',3773,timeout=4)
        try:
            headers={k:v for k,v in self.headers.items() if k.lower() in {'content-type','x-forgejo-event','x-forgejo-event-type','x-forgejo-delivery','x-forgejo-signature','x-gitea-delivery','x-github-delivery'}}
            connection.request('POST',hook,self.rfile.read(size),headers)
            response=connection.getresponse()
            body=response.read()
            self.send_response(response.status)
            self.send_header('Content-Type',response.getheader('Content-Type','application/json'))
            self.end_headers()
            self.wfile.write(body)
            print('T3 delivery result',response.status,flush=True)
        finally:
            connection.close()
    def log_message(self,*args):
        pass
ThreadingHTTPServer(('127.0.0.1',18773),Receiver).serve_forever()
