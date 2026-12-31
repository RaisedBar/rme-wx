"""MIDI monitor: prints one plain line per message from every MIDI input whose name contains a given
text (default: all inputs), and appends the same lines to a log file if one is given.

Run: python -I tools\\midi-monitor.py [name-part] [log-file]
     python -I tools\\midi-monitor.py --list
Stop with Ctrl+C.
"""
import ctypes, ctypes.wintypes as wt, sys, threading, time

winmm = ctypes.WinDLL("winmm")
class MIDIHDR(ctypes.Structure):
    _fields_ = [("lpData", ctypes.c_void_p), ("dwBufferLength", wt.DWORD), ("dwBytesRecorded", wt.DWORD),
                ("dwUser", ctypes.c_size_t), ("dwFlags", wt.DWORD), ("lpNext", ctypes.c_void_p),
                ("reserved", ctypes.c_size_t), ("dwOffset", wt.DWORD), ("dwReserved", ctypes.c_size_t * 8)]
class INCAPS(ctypes.Structure):
    _fields_ = [("m", wt.WORD), ("p", wt.WORD), ("v", wt.UINT), ("name", wt.WCHAR * 32), ("s", wt.DWORD)]
class OUTCAPS(ctypes.Structure):
    _fields_ = [("m", wt.WORD), ("p", wt.WORD), ("v", wt.UINT), ("name", wt.WCHAR * 32), ("t", wt.WORD),
                ("voices", wt.WORD), ("notes", wt.WORD), ("mask", wt.WORD), ("s", wt.DWORD)]

def ports(kind):
    caps = INCAPS() if kind == "in" else OUTCAPS()
    n = winmm.midiInGetNumDevs() if kind == "in" else winmm.midiOutGetNumDevs()
    out = []
    for i in range(n):
        (winmm.midiInGetDevCapsW if kind == "in" else winmm.midiOutGetDevCapsW)(i, ctypes.byref(caps), ctypes.sizeof(caps))
        out.append((i, caps.name))
    return out

NOTES = ["C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"]
def note_name(n): return f"{NOTES[n % 12]}{n // 12 - 1}"

def describe(b):
    s, ch = b[0] & 0xF0, (b[0] & 0x0F) + 1
    if s == 0x90 and b[2] > 0: return f"note on {b[1]} ({note_name(b[1])}) velocity {b[2]}, channel {ch}"
    if s in (0x80, 0x90): return f"note off {b[1]} ({note_name(b[1])}), channel {ch}"
    if s == 0xA0: return f"aftertouch note {b[1]} value {b[2]}, channel {ch}"
    if s == 0xB0: return f"control change {b[1]} value {b[2]}, channel {ch}"
    if s == 0xC0: return f"program change {b[1]}, channel {ch}"
    if s == 0xD0: return f"channel pressure {b[1]}, channel {ch}"
    if s == 0xE0: return f"pitch bend {(b[1] | (b[2] << 7)) - 8192}, channel {ch}"
    names = {0xF8: "clock", 0xFA: "start", 0xFB: "continue", 0xFC: "stop", 0xFE: "active sensing"}
    return names.get(b[0], "system message " + " ".join(f"{x:02X}" for x in b))

LENGTH = {0x80: 3, 0x90: 3, 0xA0: 3, 0xB0: 3, 0xC0: 2, 0xD0: 2, 0xE0: 3}
log = None
lock = threading.Lock()
start = time.time()
def emit(port, text):
    line = f"{time.time() - start:7.2f} {port}: {text}"
    with lock:
        print(line, flush=True)
        if log: log.write(line + "\n"); log.flush()

MIDIINPROC = ctypes.WINFUNCTYPE(None, wt.HANDLE, wt.UINT, ctypes.c_size_t, ctypes.c_size_t, ctypes.c_size_t)
opened, keep = [], []
def open_port(idx, name):
    h = wt.HANDLE()
    def cb(hin, msg, inst, p1, p2):
        if msg == 0x3C3:  # MIM_DATA
            st = p1 & 0xFF
            if st in (0xF8, 0xFE): return  # clock and active sensing would flood the log
            b = [st, (p1 >> 8) & 0xFF, (p1 >> 16) & 0xFF][:LENGTH.get(st & 0xF0, 1)]
            emit(name, describe(b))
        elif msg == 0x3C4:  # MIM_LONGDATA (system exclusive)
            hdr = ctypes.cast(p1, ctypes.POINTER(MIDIHDR)).contents
            if hdr.dwBytesRecorded:
                data = ctypes.string_at(hdr.lpData, hdr.dwBytesRecorded)
                emit(name, "system exclusive " + " ".join(f"{x:02X}" for x in data))
            if not stopping:
                threading.Thread(target=lambda: winmm.midiInAddBuffer(h, ctypes.c_void_p(p1), ctypes.sizeof(MIDIHDR))).start()
    f = MIDIINPROC(cb); keep.append(f)
    r = winmm.midiInOpen(ctypes.byref(h), idx, ctypes.cast(f, ctypes.c_void_p), 0, 0x30000)
    if r != 0:
        print(f"Could not open {name} (error {r}). Close any other program using it and try again.")
        return
    for _ in range(4):
        mem = ctypes.create_string_buffer(4096)
        hdr = MIDIHDR(ctypes.cast(mem, ctypes.c_void_p), 4096); keep.append((mem, hdr))
        winmm.midiInPrepareHeader(h, ctypes.byref(hdr), ctypes.sizeof(hdr))
        winmm.midiInAddBuffer(h, ctypes.byref(hdr), ctypes.sizeof(hdr))
    winmm.midiInStart(h)
    opened.append(h)
    print(f"Listening to {name}")

stopping = False
if __name__ == "__main__":
    if "--list" in sys.argv:
        for i, n in ports("in"): print(f"Input {i}: {n}")
        for i, n in ports("out"): print(f"Output {i}: {n}")
        sys.exit()
    part = sys.argv[1].lower() if len(sys.argv) > 1 else ""
    if len(sys.argv) > 2: log = open(sys.argv[2], "a", encoding="utf-8")
    for i, n in ports("in"):
        if part in n.lower(): open_port(i, n)
    if not opened: sys.exit(f"No MIDI input has {part!r} in its name. Run with --list to see them.")
    print("Press Ctrl+C to stop.", flush=True)
    try:
        while True: time.sleep(0.5)
    except KeyboardInterrupt:
        stopping = True
        for h in opened: winmm.midiInStop(h); winmm.midiInReset(h); winmm.midiInClose(h)
