import sys, time, os
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import qemu_drive as qd

# reuse persistent connection hack from langtest
import socket
_sock = None
def persistent_mon(cmd, wait=0.12):
    global _sock
    for attempt in range(4):
        try:
            if _sock is None:
                _sock = socket.create_connection(qd.MON, 5)
                _sock.settimeout(0.3)
                time.sleep(0.2)
            _sock.sendall((cmd + '\n').encode())
            if wait:
                time.sleep(wait)
                try:
                    while _sock.recv(65536):
                        break
                except socket.timeout:
                    pass
            return
        except OSError:
            try:
                _sock.close()
            except Exception:
                pass
            _sock = None
            time.sleep(0.5)
qd.mon = persistent_mon

x, y = int(sys.argv[1]), int(sys.argv[2])
name = sys.argv[3] if len(sys.argv) > 3 else 'clicktest'
if len(sys.argv) > 4:
    for ch in sys.argv[4]:
        pass
qd.click(x, y)
time.sleep(1.5)
qd.dump(name)
print('clicked %d,%d -> %s' % (x, y, name))
