r"""A fake TotalMix FX for trying TotalMix Access without an RME interface.

It answers OSC page 1 (the Mixer tab and control surfaces) like TotalMix FX: three rows (16 inputs,
16 playbacks, 6 stereo outputs) in banks of 8, a submix per output with its own sends, volume, pan,
mute, solo, cue, select, the Main out volume, and dim, talkback, mono, speaker B, global mute and
global solo. Channel Settings, FX, snapshots, undo and Room EQ (pages 2 to 4) are not faked: the
app's commands there time out.

It listens on UDP 7002 and sends to 9001 on this computer: in TotalMix Access, TotalMix > OSC
Settings must say host 127.0.0.1, send port 7002, receive port 9001, 8 faders per bank. --layout
prints a <Layout> element for settings.xml, so that the app does not try to learn the submix names
(which needs page 2).

While the real TotalMix FX is running, use other ports (--ports 17002 19001) and give the app a settings
file of its own with them, in the environment variable TOTALMIX_SETTINGS, so that the real mix is safe.

Run: python -I tools\fake-totalmix.py [--ports in out] [--log file]    Stop with Ctrl+C.
"""
import math
import socket, struct, sys, threading, time

BANK = 8
IN_PORT, OUT_PORT = 7002, 9001  # --ports changes them
ROWS = {
    0: [f"AN {n}" for n in range(1, 9)] + [f"ADAT {n}" for n in range(1, 9)],
    1: [f"PB {n}" for n in range(1, 17)],
    2: ["AN 1/2", "AN 3/4", "AN 5/6", "AN 7/8", "Phones 1/2", "Phones 3/4"],
}
ROW_ADDR = ["/1/busInput", "/1/busPlayback", "/1/busOutput"]
SUBMIXES = [(2 * i, name) for i, name in enumerate(ROWS[2])]  # /setSubmix value, name
FLAGS = ["globalMute", "globalSolo", "mainDim", "mainTalkback", "mainMono", "mainSpeakerB"]


# Pages 2 to 4, the settings that are not switches: name -> (lowest, highest, step, decimals, value). Q, gains and so on
# are linear; "hz" ones are logarithmic from 20 Hz to 20 kHz.
def value_params():
    p2 = {"gain": (0, 75, 1, 0, 50), "width": (-1, 1, .01, 2, 1), "reverbSend": (-65, 6, .1, 1, -65),
          "reverbReturn": (-65, 6, .1, 1, -65), "compTrsh": (-60, 0, .5, 1, -30), "compRatio": (1, 10, .1, 1, 1),
          "expTrsh": (-99, -20, .5, 1, -60), "expRatio": (1, 10, .1, 1, 1), "compexpAttack": (0, 200, 1, 0, 10),
          "compexpRelease": (100, 999, 1, 0, 300), "compexpGain": (-30, 30, .5, 1, 0), "alevMaxgain": (0, 18, .5, 1, 6),
          "alevHeadroom": (3, 12, .5, 1, 6), "alevRisetime": (.1, 9.9, .1, 1, 5), "lowcutFreq": ("hz", 20, 500, 0, 20)}
    for b, hz in ((1, 80), (2, 1000), (3, 5000)):
        p2[f"eqGain{b}"] = (-20, 20, .5, 1, 0); p2[f"eqQ{b}"] = (.4, 9.9, .1, 1, 1); p2[f"eqFreq{b}"] = ("hz", 20, 20000, 0, hz)
    p3 = {"reverbPredelay": (0, 999, 1, 0, 35), "reverbLowcut": ("hz", 20, 500, 0, 80), "reverbHighcut": ("hz", 5000, 20000, 0, 18000),
          "reverbRoomscale": (.5, 3, .01, 2, 1.35), "reverbSmooth": (0, 100, 1, 0, 100), "reverbWidth": (0, 1, .01, 2, .6),
          "reverbVolume": (-65, 6, .1, 1, -5), "echoFeedback": (0, 100, 1, 0, 11), "echoWidth": (0, 1, .01, 2, .8),
          "echoVolume": (-65, 6, .1, 1, -2.5),
          "echoDelaytime": (0, 4, .01, 2, 1.24)}  # not the range the app assumes, to test that it notices
    p4 = {"reqDelay": (0, 42, .01, 2, 0), "reqVolumeCorr": (-24, 3, .1, 1, 0)}
    for b, hz in enumerate((50, 100, 150, 200, 250, 300, 400, 600, 800), 1):
        p4[f"reqGain{b}"] = (-20, 20, .1, 1, 0); p4[f"reqQ{b}"] = (.4, 9.9, .1, 1, 5); p4[f"reqFreq{b}"] = ("hz", 20, 20000, 0, hz)
    return {2: p2, 3: p3, 4: p4}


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


def db(v):  # TotalMix FX's fader law, roughly: 0.0 = -inf, 1.0 = +6 dB
    return "-oo" if v <= 0.0 else "%.1f" % (v * 71 - 65)


class Fake:
    def __init__(self, log=None):
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind(("127.0.0.1", IN_PORT))
        self.sock.settimeout(0.2)
        self.log = log
        self.row, self.submix, self.page = 0, 0, 1
        self.start = {0: 0, 1: 0, 2: 0}         # bank start per row
        self.send = {}                          # (row, channel, submix) -> send level, inputs and playbacks
        self.outvol = {}                        # output channel -> volume
        self.state = {}                         # (row, channel, what) -> value: pan, mute, solo, cue, select
        self.flags = {f: 0.0 for f in FLAGS}
        self.master = 0.7
        self.params = value_params()
        self.values = {(p, n): d[4] for p, names in self.params.items() for n, d in names.items()}

    def out(self, addr, *args):
        try: self.sock.sendto(osc(addr, *args), ("127.0.0.1", OUT_PORT))
        except OSError: pass  # the app is not running yet

    def note(self, text):
        if self.log:
            self.log.write(time.strftime("%H:%M:%S ") + text + "\n"); self.log.flush()

    def channel(self, strip):  # strip 1..8 -> channel index on the current row, or None
        c = self.start[self.row] + strip - 1
        return c if c < len(ROWS[self.row]) else None

    def volume(self, c):
        if self.row == 2: return self.outvol.get(c, 0.82)
        return self.send.get((self.row, c, self.submix), 0.0 if self.row == 0 else 0.82)

    def send_strip(self, n):
        c = self.channel(n)
        name = ROWS[self.row][c] if c is not None else ""
        self.out(f"/1/trackname{n}", name)
        v = self.volume(c) if c is not None else 0.0
        self.out(f"/1/volume{n}", v)
        self.out(f"/1/volume{n}Val", db(v) if c is not None else "")
        self.out(f"/1/pan{n}", self.state.get((self.row, c, "pan"), 0.5))
        for what in ("mute", "solo", "cue", "select"):
            self.out(f"/1/{what}/1/{n}", self.state.get((self.row, c, what), 0.0))

    def send_page(self):
        for r, a in enumerate(ROW_ADDR): self.out(a, 1.0 if r == self.row else 0.0)
        for n in range(1, BANK + 1): self.send_strip(n)
        self.out("/1/labelSubmix", SUBMIXES[self.submix][1])
        self.out("/1/mastervolume", self.master)
        for f in FLAGS: self.out(f"/1/{f}", self.flags[f])

    def send_value(self, page, name):
        lo, hi, step, decimals, _ = self.params[page][name]; x = self.values[(page, name)]
        v = math.log(x / 20) / math.log(1000) if lo == "hz" else (x - lo) / (hi - lo)
        self.out(f"/{page}/{name}", float(v))
        self.out(f"/{page}/{name}Val", "-oo" if lo == -65 and x <= -65 else f"{x:.{decimals}f}")

    def set_value(self, page, name, v):
        lo, hi, step, decimals, _ = self.params[page][name]; v = min(max(v, 0.0), 1.0)
        if lo == "hz": x = min(max(round(20 * 1000 ** v), hi), step)  # here hi and step are the limits
        else: x = lo + round(v * (hi - lo) / step) * step
        if name == "gain" and 0 < x < 8: x = 8  # there is nothing between 0 and 8 dB
        self.values[(page, name)] = x; self.send_value(page, name); self.note(f"{name} {x:.{decimals}f}")

    def strip_of(self, addr, prefix):
        try: n = int(addr[len(prefix):])
        except ValueError: return None
        return n if 1 <= n <= BANK else None

    def handle(self, addr, args):
        if addr == "/loadQuickWorkspace": self.note(f"load Quick Workspace {args[0]:.0f}")
        x = args[0] if args and isinstance(args[0], (int, float)) else None
        if addr in ("/1", "/2", "/3", "/4"):
            self.page = int(addr[1])
            if self.page == 1: self.send_page()
            for name in self.params.get(self.page, {}): self.send_value(self.page, name)
            if self.page == 2: self.out("/2/trackname", ROWS[self.row][self.start[self.row]])
            return
        if addr[1:2] in "234" and addr[3:] in self.params.get(int(addr[1]), {}) and x is not None:
            self.set_value(int(addr[1]), addr[3:], x); return
        if not addr.startswith("/1/") and addr not in ("/setSubmix", "/setBankStart"): return
        if addr in ROW_ADDR:
            if x is None or x >= 0.5:
                self.row = ROW_ADDR.index(addr); self.send_page(); self.note(f"row {self.row}")
        elif addr in ("/1/bank+", "/1/bank-", "/1/track+", "/1/track-"):
            if x is not None and x < 0.5: return
            step = BANK if "bank" in addr else 1
            last = max(0, len(ROWS[self.row]) - BANK)
            s = self.start[self.row] + (step if addr.endswith("+") else -step)
            self.start[self.row] = min(max(s, 0), last); self.send_page()
            self.note(f"bank start {self.start[self.row] + 1}")
        elif addr == "/setBankStart" and x is not None:
            self.start[self.row] = min(max(int(x), 0), max(0, len(ROWS[self.row]) - BANK)); self.send_page()
        elif addr == "/setSubmix" and x is not None:
            idx = [i for i, (v, _) in enumerate(SUBMIXES) if v == int(x)]
            if idx: self.submix = idx[0]; self.send_page(); self.note(f"submix {SUBMIXES[self.submix][1]}")
        elif addr == "/1/mastervolume" and x is not None:
            self.master = float(x); self.out(addr, self.master); self.note(f"main out {db(self.master)} dB")
        elif addr.startswith("/1/volume") and x is not None and (n := self.strip_of(addr, "/1/volume")):
            c = self.channel(n)
            if c is None: return
            if self.row == 2: self.outvol[c] = float(x)
            else: self.send[(self.row, c, self.submix)] = float(x)
            self.out(addr, float(x)); self.out(addr + "Val", db(float(x)))
            self.note(f"{ROWS[self.row][c]} volume {db(float(x))} dB")
        elif addr.startswith("/1/pan") and x is not None and (n := self.strip_of(addr, "/1/pan")):
            c = self.channel(n)
            if c is None: return
            self.state[(self.row, c, "pan")] = float(x); self.out(addr, float(x))
        elif addr.split("/")[2] in ("mute", "solo", "cue", "select") and x is not None:
            what = addr.split("/")[2]
            n = self.strip_of(addr, f"/1/{what}/1/")
            c = self.channel(n) if n else None
            if c is None: return
            self.state[(self.row, c, what)] = 1.0 if x >= 0.5 else 0.0
            self.out(addr, self.state[(self.row, c, what)])
            self.note(f"{ROWS[self.row][c]} {what} {'on' if x >= 0.5 else 'off'}")
        elif addr[3:] in FLAGS and x is not None and x >= 0.5:
            f = addr[3:]
            self.flags[f] = 0.0 if self.flags[f] else 1.0  # a press toggles, as in TotalMix FX
            self.out(addr, self.flags[f]); self.note(f"{f} {'on' if self.flags[f] else 'off'}")

    def meters(self):
        # Real TotalMix FX sends level meters all the time; without them the app soon says that
        # TotalMix FX stopped sending.
        while True:
            time.sleep(0.25)
            for n in range(1, BANK + 1):
                self.out(f"/1/level{n}Left", 0.0); self.out(f"/1/level{n}Right", 0.0)

    def run(self):
        print(f"Fake TotalMix FX listening on UDP {IN_PORT}, sending to {OUT_PORT}. Ctrl+C stops it.", flush=True)
        threading.Thread(target=self.meters, daemon=True).start()
        while True:
            try: data, _ = self.sock.recvfrom(65536)
            except socket.timeout: continue
            except ConnectionResetError: continue  # the app was closed: Windows reports it here
            try:
                for addr, args in parse_osc(data): self.handle(addr, args)
            except (ValueError, IndexError, struct.error):
                pass  # not OSC


def layout_xml():
    rows = []
    for r in range(3):
        strips = "".join(f'<Strip name="{n}"/>' for n in ROWS[r])
        rows.append(f'    <Row row="{r}" last="{ROWS[r][-1]}">{strips}</Row>')
    subs = "".join(f'<Submix index="{v}" name="{n}"/>' for v, n in SUBMIXES)
    return "  <Layout>\n" + "\n".join(rows) + f"\n    {subs}\n  </Layout>"


if __name__ == "__main__":
    if "--ports" in sys.argv:
        at = sys.argv.index("--ports"); IN_PORT, OUT_PORT = int(sys.argv[at + 1]), int(sys.argv[at + 2])
    if "--layout" in sys.argv:
        print(layout_xml()); sys.exit()
    log = None
    if "--log" in sys.argv:
        log = open(sys.argv[sys.argv.index("--log") + 1], "a", encoding="utf-8")
    try: Fake(log).run()
    except KeyboardInterrupt: pass
