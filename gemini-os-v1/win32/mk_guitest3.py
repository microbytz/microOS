import sys, struct
sys.path.insert(0, 'win32')
import build_pe

build_pe.IMPORTS = [
    ("user32.dll", [
        "RegisterClassA", "CreateWindowExA", "ShowWindow", "UpdateWindow",
        "GetMessageA", "TranslateMessage", "DispatchMessageA",
        "DefWindowProcA", "PostQuitMessage", "SendMessageA",
        "LoadMenuA", "SetMenu", "LoadAcceleratorsA", "TranslateAcceleratorA",
        "SetFocus", "MoveWindow",
        "IsDialogMessageA", "GetDlgItemTextA", "SetDlgItemTextA",
    ]),
    ("msvcrt.dll", ["printf"]),
    ("kernel32.dll", ["ExitProcess", "LocalAlloc", "LocalSize",
                      "DialogBoxParamA", "EndDialog", "GetDlgItem",
                      "DialogBoxIndirectParamA"]),
]

def dlg_item(style, x, y, cx, cy, id, cls, text):
    b = struct.pack('<IIhhhhh', style, 0, x, y, cx, cy, id)
    b += struct.pack('<HH', 0xFFFF, cls)
    b += text.encode('utf-16le') + b'\0\0'
    b += struct.pack('<H', 0)
    while len(b) % 4: b += b'\0'
    return b

# v1 DLGTEMPLATE: style, exstyle, 3 items, x,y,cx,cy; menu/class/title; font
dlg = struct.pack('<IIHhhhh', 0x90C800C0, 0, 3, 0, 0, 120, 60)
dlg += b'\0\0' + b'\0\0' + 'dlg\0'.encode('utf-16le')
dlg += struct.pack('<H', 8) + 'MS Shell Dlg\0'.encode('utf-16le')
while len(dlg) % 4: dlg += b'\0'
dlg += dlg_item(0x50000000, 8, 8, 60, 8, 100, 0x82, 'lbl')
dlg += dlg_item(0x50010000, 8, 20, 60, 10, 101, 0x81, '')
dlg += dlg_item(0x50010000, 8, 36, 30, 10, 102, 0x80, 'OK')

# v0 MENUTEMPLATE: {ver=0,off=0} + popup File{New=1001, Exit=1002|END}
menu = struct.pack('<HH', 0, 0)
menu += struct.pack('<H', 0x10) + 'File\0'.encode('utf-16le')
menu += struct.pack('<HH', 0x00, 1001) + 'New\0'.encode('utf-16le')
menu += struct.pack('<HH', 0x80, 1002) + 'Exit\0'.encode('utf-16le')

# ACCEL[]: {BYTE fVirt, pad, WORD key, WORD cmd, WORD pad2}; last |= 0x80
accel = struct.pack('<BBHHH', 0, 0, ord('n'), 1001, 0)
accel += struct.pack('<BBHHH', 0x80, 0, ord('x'), 1002, 0)

build_pe.build(sys.argv[1], sys.argv[2], 2,
               resources=[(4, 1, menu), (9, 1, accel), (5, 2, dlg)])
