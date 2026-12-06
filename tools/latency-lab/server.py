"""Loopback-only latency recorder. Audio stays on this computer."""
from pathlib import Path
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json, uuid, datetime, urllib.parse, io, wave, threading
import profiles
from rf_capture import monitor
ROOT=Path(__file__).resolve().parent
SESSIONS=ROOT/'sessions';SESSIONS.mkdir(exist_ok=True)
LOCK=threading.RLock()
def session_path(ident):
    if len(ident)!=32 or any(c not in '0123456789abcdef' for c in ident):raise ValueError('invalid session id')
    return SESSIONS/ident
class Handler(BaseHTTPRequestHandler):
    def log_message(self,*args):pass
    def send(self,code,body,kind='application/json; charset=utf-8'):
        if not isinstance(body,bytes):body=json.dumps(body,ensure_ascii=False).encode()
        self.send_response(code);self.send_header('Content-Type',kind);self.send_header('Content-Length',str(len(body)))
        self.send_header('Cache-Control','no-store');self.end_headers();self.wfile.write(body)
    def body(self,limit):
        n=int(self.headers.get('Content-Length','0'))
        if not 0<n<=limit:raise ValueError('invalid request size')
        return self.rfile.read(n)
    def do_GET(self):
        u=urllib.parse.urlparse(self.path)
        if u.path=='/api/ports':return self.send(200,profiles.ports())
        static={'/':('index.html','text/html; charset=utf-8'),'/app.js':('app.js','text/javascript; charset=utf-8'),'/analysis.mjs':('analysis.mjs','text/javascript; charset=utf-8'),'/processor.js':('processor.js','text/javascript; charset=utf-8'),'/style.css':('style.css','text/css; charset=utf-8')}
        if u.path in static:
            name,kind=static[u.path];return self.send(200,(ROOT/name).read_bytes(),kind)
        if u.path=='/api/sessions':
            rows=[]
            with LOCK:
                for p in SESSIONS.glob('*/session.json'):
                    try:
                        d=json.loads(p.read_text(encoding='utf-8'))
                        if (p.parent/'audio.wav').exists():rows.append(dict(id=p.parent.name,created=d['created'],duration=d['duration'],demo=d.get('demo',False)))
                    except (ValueError,KeyError):continue
            return self.send(200,sorted(rows,key=lambda r:r['created'],reverse=True))
        if u.path in ['/api/session','/api/audio']:
            try:
                folder=session_path(urllib.parse.parse_qs(u.query).get('id',[''])[0])
                name,kind=('session.json','application/json; charset=utf-8') if u.path.endswith('session') else ('audio.wav','audio/wav')
                if (folder/name).exists():return self.send(200,(folder/name).read_bytes(),kind)
            except ValueError:pass
        return self.send(404,dict(error='not found'))
    def do_POST(self):
        try:
            if self.path in ('/api/rf/start', '/api/rf/stop'):
                if self.headers.get('X-VoiceHID-Test') != '1':
                    return self.send(403, {})
                d=json.loads(self.body(2048))
                if self.path == '/api/rf/start':
                    return self.send(200, dict(id=monitor.start(d.get('port', 'COM6'))))
                return self.send(200,monitor.finish(d.get('id')))
            if self.path=='/api/profile':
                d=json.loads(self.body(2048))
                return self.send(200,profiles.transact(d.get('port'),d.get('mode')))
            if self.path!='/api/session':return self.send(404,{})
            d=json.loads(self.body(16*1024*1024))
            if not isinstance(d,dict) or d.get('version')!=1 or not 0<=d.get('duration',-1)<=305:raise ValueError('invalid recording')
            if len(d.get('events',[]))>100000 or len(d.get('bins',[]))>31000:raise ValueError('too many events')
            ident=uuid.uuid4().hex;folder=session_path(ident)
            d['created']=datetime.datetime.now().astimezone().isoformat();d['id']=ident
            with LOCK:
                folder.mkdir();(folder/'session.json').write_text(json.dumps(d,ensure_ascii=False),encoding='utf-8')
            return self.send(200,dict(id=ident))
        except (ValueError,TypeError,KeyError,OSError) as e:return self.send(400,dict(error=str(e)))
    def do_PUT(self):
        try:
            u=urllib.parse.urlparse(self.path);folder=session_path(urllib.parse.parse_qs(u.query).get('id',[''])[0])
            if not (folder/'session.json').exists():return self.send(404,dict(error='unknown session'))
            if u.path=='/api/audio':
                data=self.body(64*1024*1024)
                with wave.open(io.BytesIO(data),'rb') as w:
                    if w.getnchannels()!=1 or w.getsampwidth()!=2 or not 8000<=w.getframerate()<=192000 or w.getnframes()/w.getframerate()>305:raise ValueError('invalid audio')
                with LOCK:(folder/'audio.wav').write_bytes(data)
                return self.send(200,dict(ok=True))
            if u.path=='/api/annotations':
                d=json.loads(self.body(2*1024*1024))
                if not isinstance(d.get('segments'),list) or len(d['segments'])>5000:raise ValueError('invalid annotations')
                with LOCK:
                    file=folder/'session.json';old=json.loads(file.read_text(encoding='utf-8'))
                    for k in ['segments','threshold','correctionMs']:old[k]=d[k]
                    temp=folder/'session.tmp';temp.write_text(json.dumps(old,ensure_ascii=False),encoding='utf-8');temp.replace(file)
                return self.send(200,dict(ok=True))
            return self.send(404,{})
        except (ValueError,TypeError,KeyError,wave.Error) as e:return self.send(400,dict(error=str(e)))
if __name__=='__main__':
    import argparse
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--port',type=int,default=8771)
    args=parser.parse_args()
    with ThreadingHTTPServer(('127.0.0.1',args.port),Handler) as http:
        print(f'VoiceHID Latency Lab: http://127.0.0.1:{http.server_port}/',flush=True)
        http.serve_forever()
