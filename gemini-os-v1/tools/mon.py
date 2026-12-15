# mon.py — QEMU monitor driver: sendkey + screendump over tcp:4444.
# Usage: python tools/mon.py key a b c enter
#        python tools/mon.py text "echo hi"
#        python tools/mon.py enter
#        python tools/mon.py dump out.ppm
import socket, sys, time

def mon(cmd, wait=0.25):
    s = socket.create_connection(('127.0.0.1', 4444), timeout=5)
    s.sendall((cmd + '\n').encode())
    time.sleep(wait)
    try:
        data = s.recv(8192).decode(errors='replace')
    except socket.timeout:
        data = ''
    s.close()
    return data

def sendkey(key, wait=0.12):
    return mon('sendkey ' + key, wait)

def send_text(text):
    # type a string char by char through sendkey
    for ch in text:
        if ch == ' ':
            sendkey('spc')
        elif ch == '.':
            sendkey('dot')
        elif ch == '/':
            sendkey('slash')
        elif ch == '-':
            sendkey('minus')
        elif ch == '=':
            sendkey('equal')
        elif ch == '$':
            sendkey('shift-4')
        elif ch == '(':
            sendkey('shift-9')
        elif ch == ')':
            sendkey('shift-0')
        elif ch == ';':
            sendkey('semicolon')
        elif ch == ':':
            sendkey('shift-semicolon')
        elif ch == '*':
            sendkey('shift-8')
        elif ch == '|':
            sendkey('shift-backslash')
        elif ch == '>':
            sendkey('shift-dot')
        elif ch == '<':
            sendkey('shift-comma')
        elif ch == '"':
            sendkey('shift-apostrophe')
        elif ch == "'":
            sendkey('apostrophe')
        elif ch == '_':
            sendkey('shift-minus')
        elif ch.isupper():
            sendkey('shift-' + ch.lower())
        else:
            sendkey(ch)

def screendump(path):
    mon('screendump ' + path.replace('\\', '/'), wait=0.8)

if __name__ == '__main__':
    args = sys.argv[1:]
    if not args:
        print(__doc__)
        sys.exit(1)
    if args[0] == 'key':
        for k in args[1:]:
            sendkey(k)
    elif args[0] == 'text':
        send_text(' '.join(args[1:]))
    elif args[0] == 'enter':
        sendkey('ret')
    elif args[0] == 'dump':
        screendump(args[1])
        print('dumped', args[1])
    elif args[0] == 'cmd':
        print(mon(' '.join(args[1:]), wait=0.6))
