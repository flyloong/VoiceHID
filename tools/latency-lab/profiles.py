"""Short, exclusive UART transactions; no reset, capture command, or HID injection."""
import re,time,zlib,threading
import serial
from serial.tools import list_ports
LOCK=threading.Lock()
NAMES=['FAST','BALANCED','SENSITIVE','STRICT']
def ports():return [dict(port=p.device,description=p.description) for p in list_ports.comports()]
def validate_port(port):
    if not isinstance(port,str) or not re.fullmatch(r'COM[1-9][0-9]*',port):raise ValueError('串口应为 COM6 等格式')
def transact(port,mode=None):
    validate_port(port)
    if mode is not None and (type(mode) is not int or not 0<=mode<4):raise ValueError('无效的识别模式')
    if not LOCK.acquire(blocking=False):raise ValueError('正在设置，请稍后重试')
    try:
        s=serial.Serial(port=None,baudrate=921600,timeout=.05,write_timeout=.5)
        s.dtr=False;s.rts=False;s.port=port
        with s:
            s.reset_input_buffer();s.write(b'?' if mode is None else bytes([ord('2')+mode]));s.flush()
            pending=bytearray();deadline=time.monotonic()+2
            while time.monotonic()<deadline:
                pending.extend(s.read(max(1,s.in_waiting)))
                while b'\n' in pending:
                    i=pending.index(10);line=bytes(pending[:i]).strip();del pending[:i+1]
                    try:
                        if not line.startswith(b'@'):continue
                        body,crc=line[1:].rsplit(b'*',1)
                        if zlib.crc32(body)!=int(crc,16):continue
                        fields=body.decode('ascii').split(',')
                        if fields[1]!='PROFILE':continue
                        ident=int(fields[2])
                        if not 0<=ident<4 or fields[3]!=NAMES[ident]:continue
                        if mode is not None and ident!=mode:continue
                        return dict(port=port,id=ident,name=fields[3],parameters=fields[4:],confirmed=True)
                    except (ValueError,UnicodeError,IndexError):continue
            raise ValueError('未收到新版固件的模式确认。请检查端口、接线和固件；若串口中断，请重新连接串口模块。')
    except serial.SerialException as e:
        raise ValueError('串口无法打开或通信失败；请关闭占用该端口的串口助手。'+str(e)) from e
    finally:LOCK.release()
