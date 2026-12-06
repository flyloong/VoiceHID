import unittest,tempfile,threading,json,urllib.request,urllib.error,io,wave
from pathlib import Path
import server
class ServerTest(unittest.TestCase):
    def test_roundtrip(self):
        original=server.SESSIONS
        with tempfile.TemporaryDirectory() as tmp:
            server.SESSIONS=Path(tmp)
            http=server.ThreadingHTTPServer(('127.0.0.1',0),server.Handler)
            thread=threading.Thread(target=http.serve_forever,daemon=True);thread.start()
            base=f'http://127.0.0.1:{http.server_address[1]}'
            def request(path,method='GET',data=None):
                body=data if isinstance(data,bytes) else json.dumps(data).encode() if data is not None else None
                with urllib.request.urlopen(urllib.request.Request(base+path,data=body,method=method)) as response:return response.read()
            try:
                d=dict(version=1,duration=.1,sampleRate=48000,bins=[],events=[],segments=[],threshold=-35,correctionMs=0,demo=True)
                ident=json.loads(request('/api/session','POST',d))['id']
                self.assertEqual(json.loads(request('/api/sessions')),[])
                buffer=io.BytesIO()
                with wave.open(buffer,'wb') as w:w.setparams((1,2,48000,0,'NONE',''));w.writeframes(b'\0'*9600)
                request('/api/audio?id='+ident,'PUT',buffer.getvalue())
                self.assertEqual(request('/api/audio?id='+ident),buffer.getvalue())
                self.assertEqual(len(json.loads(request('/api/sessions'))),1)
                d['segments']=[dict(start=.01,end=.08,expected='ArrowUp',downId=None)]
                request('/api/annotations?id='+ident,'PUT',d)
                self.assertEqual(json.loads(request('/api/session?id='+ident))['segments'],d['segments'])
                with self.assertRaises(urllib.error.HTTPError):request('/api/audio?id=../server.py')
                with self.assertRaises(urllib.error.HTTPError):request('/api/audio?id='+ident,'PUT',b'invalid wav')
            finally:http.shutdown();http.server_close();server.SESSIONS=original
if __name__=='__main__':unittest.main()
