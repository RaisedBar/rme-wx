r"""End-to-end test of TotalMix Access's Mackie Control support, without hardware.

Plays a fake TotalMix FX (OSC on UDP: listens on 7002, sends to 9001) and a fake Mackie Control
surface (sends on the loopMIDI port MCU2DAW, listens on DAW2MCU). Starts the app with a test
settings.xml (the real one is backed up next to this script and put back afterwards) and
TOTALMIX_SPEECH_LOG, drives the surface, and checks what the app sends to TotalMix FX, sends back
to the surface, and says.

Needs: a Debug build, loopMIDI ports named MCU2DAW and DAW2MCU, nothing else on UDP port 7002,
and TotalMix FX and vSurface closed. Run: python -I tools\surface-test.py
"""
import ctypes, ctypes.wintypes as wt, os, shutil, socket, struct, subprocess, sys, threading, time

APP = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "bin", "x64", "Debug", "TotalMixAccess.exe")
HERE = os.path.join(os.environ.get("TEMP", "."), "TotalMixAccessSurfaceTest")
os.makedirs(HERE, exist_ok=True)
SPEECH = os.path.join(HERE, "speech.txt")
SETTINGS = os.path.join(os.environ["APPDATA"], "TotalMixAccess", "settings.xml")
BACKUP = os.path.join(HERE, "settings.xml.bak")

# ---- OSC -------------------------------------------------------------------------------
def pad(b): return b + b"\0" * (4 - len(b) % 4)
def osc(addr, *args):
    tags, data = ",", b""
    for a in args:
        if isinstance(a, float): tags += "f"; data += struct.pack(">f", a)
        elif isinstance(a, int): tags += "i"; data += struct.pack(">i", a)
        else: tags += "s"; data += pad(a.encode())
    return pad(addr.encode()) + pad(tags.encode()) + data
def parse_osc(b):
    if b.startswith(b"#bundle"):
        out, i = [], 16
        while i < len(b):
            n = struct.unpack(">i", b[i:i+4])[0]; out += parse_osc(b[i+4:i+4+n]); i += 4 + n
        return out
    e = b.index(b"\0"); addr = b[:e].decode(); i = (e // 4 + 1) * 4
    if i >= len(b): return [(addr, [])]
    e = b.index(b"\0", i); tags = b[i+1:e].decode(); i = (e // 4 + 1) * 4
    args = []
    for t in tags:
        if t == "f": args.append(struct.unpack(">f", b[i:i+4])[0]); i += 4
        elif t == "i": args.append(struct.unpack(">i", b[i:i+4])[0]); i += 4
        elif t == "s": e = b.index(b"\0", i); args.append(b[i:e].decode()); i = (e // 4 + 1) * 4
    return [(addr, args)]

class FakeTotalMix:
    ROWS = {0: [f"AN {n}" for n in range(1, 9)], 1: [f"PB {n}" for n in range(1, 9)],
            2: ["AN 1/2", "AN 3/4", "Phones 1/2"]}
    SUBMIXES = [(0, "AN 1/2"), (2, "AN 3/4"), (4, "Phones 1/2")]
    def __init__(self):
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind(("127.0.0.1", 7002)); self.sock.settimeout(0.05)
        self.row, self.submix, self.page = 0, 0, 1
        self.vol, self.received, self.stop = {}, [], False
        threading.Thread(target=self.run, daemon=True).start()
    def out(self, addr, *args): self.sock.sendto(osc(addr, *args), ("127.0.0.1", 9001))
    def send_page(self):
        for r, a in enumerate(["/1/busInput", "/1/busPlayback", "/1/busOutput"]): self.out(a, 1.0 if r == self.row else 0.0)
        names = self.ROWS[self.row]
        for n in range(1, 9):
            self.out(f"/1/trackname{n}", names[n-1] if n <= len(names) else "")
            v = self.vol.get((self.row, self.submix, n), 0.5)
            self.out(f"/1/volume{n}", v)
            self.out(f"/1/mute/1/{n}", 0.0)
        self.out("/1/labelSubmix", self.SUBMIXES[self.submix][1])
        self.out("/1/mastervolume", 0.7)
    def run(self):
        while not self.stop:
            try: data, _ = self.sock.recvfrom(65536)
            except socket.timeout:
                continue
            for addr, args in parse_osc(data):
                self.received.append((addr, args))
                if addr in ("/1", "/2", "/3", "/4"):
                    self.page = int(addr[1])
                    if self.page == 1: self.send_page()
                elif addr in ("/1/busInput", "/1/busPlayback", "/1/busOutput"):
                    self.row = ["/1/busInput", "/1/busPlayback", "/1/busOutput"].index(addr); self.send_page()
                elif addr.startswith("/1/volume"):
                    n = int(addr[9:]); self.vol[(self.row, self.submix, n)] = args[0]
                    self.out(addr, args[0]); self.out(addr + "Val", "%.1f" % (args[0] * 71 - 65))
                elif addr.startswith("/1/mute/1/"): self.out(addr, args[0])
                elif addr.startswith("/1/pan"): self.out(addr, args[0])
                elif addr == "/setSubmix":
                    idx = [i for i, (v, _) in enumerate(self.SUBMIXES) if v == int(args[0])]
                    if idx: self.submix = idx[0]; self.send_page()
    def got(self, addr): return [a for (ad, a) in self.received if ad == addr]

# ---- MIDI (WinMM) -----------------------------------------------------------------------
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
def find(kind, name):
    caps = INCAPS() if kind == "in" else OUTCAPS()
    n = winmm.midiInGetNumDevs() if kind == "in" else winmm.midiOutGetNumDevs()
    for i in range(n):
        (winmm.midiInGetDevCapsW if kind == "in" else winmm.midiOutGetDevCapsW)(i, ctypes.byref(caps), ctypes.sizeof(caps))
        if caps.name == name: return i
    raise SystemExit(f"MIDI {kind} {name} not found")
MIDIINPROC = ctypes.WINFUNCTYPE(None, wt.HANDLE, wt.UINT, ctypes.c_size_t, ctypes.c_size_t, ctypes.c_size_t)
feedback, lcd = [], []
hin = wt.HANDLE()
bufs = []
def on_in(h, msg, inst, p1, p2):
    if msg == 0x3C3:  # MIM_DATA
        feedback.append(bytes([p1 & 0xFF, (p1 >> 8) & 0x7F, (p1 >> 16) & 0x7F]))
    elif msg == 0x3C4:  # MIM_LONGDATA
        hdr = ctypes.cast(p1, ctypes.POINTER(MIDIHDR)).contents
        if hdr.dwBytesRecorded: lcd.append(ctypes.string_at(hdr.lpData, hdr.dwBytesRecorded))
        if not stopping: threading.Thread(target=lambda: winmm.midiInAddBuffer(hin, ctypes.c_void_p(p1), ctypes.sizeof(MIDIHDR))).start()
stopping = False
cb = MIDIINPROC(on_in)
hout = wt.HANDLE()
def midi_open():
    assert winmm.midiOutOpen(ctypes.byref(hout), find("out", "MCU2DAW"), 0, 0, 0) == 0
    assert winmm.midiInOpen(ctypes.byref(hin), find("in", "DAW2MCU"), ctypes.cast(cb, ctypes.c_void_p), 0, 0x30000) == 0
    for _ in range(8):
        mem = ctypes.create_string_buffer(512); h = MIDIHDR(); h.lpData = ctypes.cast(mem, ctypes.c_void_p); h.dwBufferLength = 512
        bufs.append((mem, h)); winmm.midiInPrepareHeader(hin, ctypes.byref(h), ctypes.sizeof(h)); winmm.midiInAddBuffer(hin, ctypes.byref(h), ctypes.sizeof(h))
    winmm.midiInStart(hin)
def midi(*b): winmm.midiOutShortMsg(hout, b[0] | (b[1] << 8) | ((b[2] if len(b) > 2 else 0) << 16)); time.sleep(0.03)

# A second fake surface, "Booth", on the loopMIDI ports DAW2Display (it sends) and Display2DAW.
feedback2 = []
hin2, hout2 = wt.HANDLE(), wt.HANDLE()
def on_in2(h, msg, inst, p1, p2):
    if msg == 0x3C3: feedback2.append(bytes([p1 & 0xFF, (p1 >> 8) & 0x7F, (p1 >> 16) & 0x7F]))
cb2 = MIDIINPROC(on_in2)
def midi_open2():
    assert winmm.midiOutOpen(ctypes.byref(hout2), find("out", "DAW2Display"), 0, 0, 0) == 0
    assert winmm.midiInOpen(ctypes.byref(hin2), find("in", "Display2DAW"), ctypes.cast(cb2, ctypes.c_void_p), 0, 0x30000) == 0
    winmm.midiInStart(hin2)
def midi2(*b): winmm.midiOutShortMsg(hout2, b[0] | (b[1] << 8) | ((b[2] if len(b) > 2 else 0) << 16)); time.sleep(0.03)

# ---- Test -------------------------------------------------------------------------------
SETTINGS_XML = """<?xml version="1.0" encoding="UTF-8"?>
<TotalMixAccess version="1">
  <Osc host="127.0.0.1" sendPort="7002" receivePort="9001"/>
  <Mixer bankSize="8"/>
  <Log incoming="1" levels="0"/>
  <!-- The single-surface format of earlier versions: read as surface "Surface 1". -->
  <Surface enabled="1" input="MCU2DAW" output="DAW2MCU"/>
  <Layout>
    <Row row="0" last="AN 8">""" + "".join(f'<Strip name="AN {n}"/>' for n in range(1, 9)) + """</Row>
    <Row row="1" last="PB 8">""" + "".join(f'<Strip name="PB {n}"/>' for n in range(1, 9)) + """</Row>
    <Row row="2" last="Phones 1/2"><Strip name="AN 1/2"/><Strip name="AN 3/4"/><Strip name="Phones 1/2"/></Row>
    <Submix index="0" name="AN 1/2"/><Submix index="2" name="AN 3/4"/><Submix index="4" name="Phones 1/2"/>
  </Layout>
  <FeedbackPairs confirmed="1"/>
</TotalMixAccess>
"""
# The current format: two surfaces, both on the Mixer tab's bank.
SETTINGS_TWO = SETTINGS_XML.replace(
    '''  <!-- The single-surface format of earlier versions: read as surface "Surface 1". -->
  <Surface enabled="1" input="MCU2DAW" output="DAW2MCU"/>''',
    '''  <Surfaces>
    <Surface name="Desk" enabled="1" model="MackieControl" input="MCU2DAW" output="DAW2MCU" padInput=""/>
    <Surface name="Booth" enabled="1" model="MackieControl" input="DAW2Display" output="Display2DAW" padInput=""/>
    <Surface name="Spare" enabled="0" model="BeatStepPro" input="No such port" output="" padInput=""/>
  </Surfaces>''')
assert SETTINGS_TWO != SETTINGS_XML
failures = 0
def check(cond, what):
    global failures
    print(("ok    " if cond else "FAIL  ") + what)
    if not cond: failures += 1
def speech(): return open(SPEECH, encoding="utf-8").read().splitlines() if os.path.exists(SPEECH) else []
def wait_said(pred, timeout=3.0):
    end = time.time() + timeout
    while time.time() < end:
        for line in speech():
            if pred(line): return line
        time.sleep(0.05)
    return None

shutil.copyfile(SETTINGS, BACKUP)
proc = None
try:
    with open(SETTINGS, "w", encoding="utf-8") as f: f.write(SETTINGS_XML)
    if os.path.exists(SPEECH): os.remove(SPEECH)
    tm = FakeTotalMix()
    midi_open()
    proc = subprocess.Popen([APP], env=dict(os.environ, TOTALMIX_SPEECH_LOG=SPEECH))
    check(wait_said(lambda l: l == "Surface 1 connected", 8) is not None, "says the surface is connected")
    time.sleep(3)  # connection check and the saved names' check
    print("  speech so far:", speech())

    feedback.clear(); lcd.clear()
    with open(SPEECH, "w"): pass
    # Touch fader 1: channel and level.
    midi(0x90, 0x68, 0x7F)
    said = wait_said(lambda l: l.startswith("AN 1"))
    check(said is not None and "dB" in said, f"touching fader 1 says the channel and level: {said!r}")
    # Move it: sent to TotalMix FX, and the value is said once it settles.
    for v in (4000, 8000, 12000):
        midi(0xE0, v & 0x7F, v >> 7)
    time.sleep(0.2)
    vols = tm.got("/1/volume1")
    check(vols and abs(vols[-1][0] - 12000 / 16383) < 0.001, f"fader 1 moves reach TotalMix FX ({len(vols)} messages)")
    said = wait_said(lambda l: "Volume" in l)
    check(said is not None and said.startswith("AN 1 Volume"), f"the new level is said: {said!r}")
    midi(0x90, 0x68, 0x00)

    # Jog wheel: next submix.
    with open(SPEECH, "w"): pass
    midi(0xB0, 0x3C, 0x01)
    time.sleep(0.3)
    check(tm.got("/setSubmix") and tm.got("/setSubmix")[-1][0] == 2.0, "the jog wheel chooses the next submix")
    said = wait_said(lambda l: "Submix" in l)
    check(said is not None and "AN 3/4" in said, f"the new submix is said: {said!r}")

    # Name/Value: where am I.
    with open(SPEECH, "w"): pass
    midi(0x90, 0x34, 0x7F); midi(0x90, 0x34, 0x00)
    said = wait_said(lambda l: "row" in l)
    check(said == "Submix AN 3/4, Inputs row, channels AN 1 to AN 8", f"Name/Value says the position: {said!r}")

    # Cursor down: next row.
    with open(SPEECH, "w"): pass
    midi(0x90, 0x61, 0x7F); midi(0x90, 0x61, 0x00)
    time.sleep(0.5)
    check(tm.got("/1/busPlayback"), "cursor down selects the Playbacks row")
    said = wait_said(lambda l: "Playbacks row" in l)
    check(said is not None, f"the new row is said: {said!r}")

    # Mute 2.
    with open(SPEECH, "w"): pass
    midi(0x90, 0x11, 0x7F); midi(0x90, 0x11, 0x00)
    time.sleep(0.3)
    check(tm.got("/1/mute/1/2") and tm.got("/1/mute/1/2")[-1][0] == 1.0, "Mute 2 turns PB 2's mute on")
    said = wait_said(lambda l: "Mute" in l)
    check(said == "PB 2 Mute on", f"the mute is said: {said!r}")

    # An unused button.
    with open(SPEECH, "w"): pass
    midi(0x90, 0x50, 0x7F); midi(0x90, 0x50, 0x00)
    said = wait_said(lambda l: "not used" in l)
    check(said == "Save, not used", f"an unused button says its name: {said!r}")

    # Feedback to the surface: faders, LEDs and the display.
    time.sleep(0.5)
    tm.out("/1/volume3", 0.9)  # changed in TotalMix FX: the motor follows
    time.sleep(0.3)
    v = round(0.9 * 16383)
    check(bytes([0xE2, v & 0x7F, v >> 7]) in feedback, "a fader moved in TotalMix FX moves the motor fader")
    check(bytes([0x90, 0x40, 0x7F]) in feedback, "the Audio Tracks light shows the Playbacks row")
    check(bytes([0x90, 0x11, 0x7F]) in feedback, "the Mute 2 light comes on")
    text = b"".join(lcd)
    check(b"PB 1" in text and b"PB 8" in text, f"the display shows the channel names ({len(lcd)} messages)")
    print("  speech:", speech())

    # ---- Two surfaces: what one changes, the other follows ----
    proc.terminate(); proc.wait(5); proc = None
    with open(SETTINGS, "w", encoding="utf-8") as f: f.write(SETTINGS_TWO)
    with open(SPEECH, "w"): pass
    midi_open2()
    proc = subprocess.Popen([APP], env=dict(os.environ, TOTALMIX_SPEECH_LOG=SPEECH))
    check(wait_said(lambda l: l == "Desk connected", 8) is not None, "says Desk is connected")
    check(wait_said(lambda l: l == "Booth connected", 8) is not None, "says Booth is connected")
    check(wait_said(lambda l: "Spare" in l, 0.5) is None, "a surface that is off is not opened")
    time.sleep(3)
    feedback.clear(); feedback2.clear()
    with open(SPEECH, "w"): pass
    for v in (6000, 9000): midi2(0xE1, v & 0x7F, v >> 7)  # Booth: fader 2
    time.sleep(0.8)
    vols = tm.got("/1/volume2")
    check(vols and abs(vols[-1][0] - 9000 / 16383) < 0.001, "Booth's fader 2 reaches TotalMix FX")
    check(bytes([0xE1, 9000 & 0x7F, 9000 >> 7]) in feedback, "Desk's motor fader 2 follows")
    midi(0x90, 0x12, 0x7F); midi(0x90, 0x12, 0x00)  # Desk: Mute 3
    time.sleep(0.5)
    check(tm.got("/1/mute/1/3") and tm.got("/1/mute/1/3")[-1][0] == 1.0, "Desk's Mute 3 reaches TotalMix FX")
    check(bytes([0x90, 0x12, 0x7F]) in feedback2, "Booth's Mute 3 light comes on")
    said = wait_said(lambda l: "Mute" in l)
    check(said is not None and said.endswith("Mute on"), f"the mute is said once: {said!r}")
    check(sum(1 for l in speech() if "Mute" in l) == 1, "only one surface says it")
    print("  speech:", speech())
finally:
    stopping = True
    if 'tm' in globals(): tm.stop = True
    if proc:
        proc.terminate()
        proc.wait(5)
    shutil.copyfile(BACKUP, SETTINGS)
    print("settings restored")
print("failures:", failures)
sys.exit(1 if failures else 0)
