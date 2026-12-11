"""
LED UI - pick which LEDs are on, over USB or Wi-Fi.

Run:   python led_ui.py        (needs:  python -m pip install pyserial)

USB:   talks to the board on its COM port (close the PlatformIO Serial Monitor
       first: only one program can use the port at a time).
Wi-Fi: talks to http://<board IP>. The laptop must be on the same hotspot.
       Connecting over USB once fills in the board's IP for you.
"""
import json
import random
import threading
import time
import tkinter as tk
import urllib.request
from tkinter import ttk

import serial
import serial.tools.list_ports

NUM_LEDS = 2
GPIOS = (25, 26)


# ---------------------------------------------------------------- transports
class UsbLink:
    def __init__(self, port):
        s = serial.Serial()
        s.port, s.baudrate, s.timeout = port, 115200, 0.3
        s.dtr = s.rts = False          # don't reset the board when opening
        s.open()
        self.s = s
        self.lock = threading.Lock()

    def send(self, cmd):
        """Send one command, return (levels, ip) from the STATE reply."""
        with self.lock:
            self.s.reset_input_buffer()
            self.s.write((cmd + "\n").encode())
            end = time.time() + 1.5
            while time.time() < end:
                line = self.s.readline().decode(errors="replace").strip()
                if line.startswith("STATE"):         # skip log lines
                    p = line.split()
                    return [int(p[1]), int(p[2])], p[3]
        raise IOError("no reply from board")

    def set(self, led, pct):
        return self.send(f"{led} {pct}")

    def state(self):
        return self.send("?")

    def close(self):
        self.s.close()


class WifiLink:
    def __init__(self, ip):
        self.base = "http://" + ip.strip()

    def _get(self, path):
        with urllib.request.urlopen(self.base + path, timeout=2) as r:
            d = json.load(r)
        return d["leds"], d["ip"]

    def set(self, led, pct):
        return self._get(f"/set?led={led}&b={pct}")

    def state(self):
        return self._get("/state")

    def close(self):
        pass


def find_board_port():
    for p in serial.tools.list_ports.comports():
        if "CH340" in (p.description or "") or p.vid == 0x1A86:
            return p.device
    return ""


# ------------------------------------------------------------------------ UI
BG, CARD, TEXT, DIM = "#16161d", "#23232d", "#eeeeee", "#8a8a99"


class App(tk.Tk):
    def __init__(self):
        super().__init__()
        self.title("LED control")
        self.configure(bg=BG, padx=20, pady=16)
        self.resizable(False, False)
        self.link = None
        self.levels = [0] * NUM_LEDS
        self.disco = False
        self._busy = False

        style = ttk.Style(self)
        style.theme_use("clam")
        style.configure("TRadiobutton", background=BG, foreground=TEXT)
        style.configure("TLabel", background=BG, foreground=TEXT)
        style.configure("Card.TLabel", background=CARD, foreground=TEXT, font=("Segoe UI", 11))

        # connection row
        conn = tk.Frame(self, bg=BG)
        conn.pack(fill="x", pady=(0, 12))
        self.mode = tk.StringVar(value="usb")
        ttk.Radiobutton(conn, text="USB", variable=self.mode, value="usb").grid(row=0, column=0, sticky="w")
        self.port = tk.StringVar(value=find_board_port() or "COM5")
        ttk.Entry(conn, textvariable=self.port, width=16).grid(row=0, column=1, padx=6)
        ttk.Radiobutton(conn, text="Wi-Fi", variable=self.mode, value="wifi").grid(row=1, column=0, sticky="w", pady=4)
        self.ip = tk.StringVar(value="")
        ttk.Entry(conn, textvariable=self.ip, width=16).grid(row=1, column=1, padx=6)
        ttk.Button(conn, text="Connect", command=self.connect).grid(row=0, column=2, rowspan=2, sticky="ns")

        # one card per LED
        cards = tk.Frame(self, bg=BG)
        cards.pack()
        self.bulbs, self.sliders = [], []
        for i in range(NUM_LEDS):
            card = tk.Frame(cards, bg=CARD, padx=16, pady=14)
            card.grid(row=0, column=i, padx=6)
            c = tk.Canvas(card, width=96, height=96, bg=CARD, highlightthickness=0, cursor="hand2")
            c.pack()
            c.create_oval(8, 8, 88, 88, fill="#333", outline="", tags="bulb")
            c.bind("<Button-1>", lambda e, i=i: self.toggle(i))
            ttk.Label(card, text=f"LED {i + 1}  (GPIO {GPIOS[i]})", style="Card.TLabel").pack(pady=(6, 4))
            s = tk.Scale(card, from_=0, to=100, orient="horizontal", length=150, bg=CARD, fg=TEXT,
                         troughcolor="#333", highlightthickness=0, bd=0,
                         command=lambda v, i=i: self.slide(i, int(float(v))))
            s.pack()
            self.bulbs.append(c)
            self.sliders.append(s)

        # buttons
        row = tk.Frame(self, bg=BG)
        row.pack(pady=12)
        ttk.Button(row, text="All on", command=lambda: self.set_all(100)).pack(side="left", padx=4)
        ttk.Button(row, text="All off", command=lambda: self.set_all(0)).pack(side="left", padx=4)
        self.disco_btn = ttk.Button(row, text="Disco!", command=self.toggle_disco)
        self.disco_btn.pack(side="left", padx=4)

        self.status = ttk.Label(self, text="Not connected", foreground=DIM)
        self.status.pack()
        self.protocol("WM_DELETE_WINDOW", self.quit_app)
        self.after(200, self.connect)

    # -- connection
    def connect(self):
        if self.link:
            self.link.close()
            self.link = None
        try:
            if self.mode.get() == "usb":
                self.link = UsbLink(self.port.get())
            else:
                ip = self.ip.get().strip().removeprefix("http://").strip("/")
                if not ip:
                    raise IOError("no board IP yet. Connect over USB first: the board must be on "
                                  "your iPhone hotspot (Maximize Compatibility ON) before it has an IP")
                self.ip.set(ip)
                self.link = WifiLink(ip)
            levels, ip = self.link.state()
            if ip != "--":
                self.ip.set(ip)
            self.show(levels)
            how = f"USB {self.port.get()}" if self.mode.get() == "usb" else f"Wi-Fi {self.ip.get()}"
            extra = (f"   (board IP {ip})" if ip != "--"
                     else "   (board NOT on Wi-Fi yet: check the iPhone hotspot)")
            self.status.config(text=f"Connected over {how}{extra}", foreground="#6fdc8c")
        except Exception as e:
            if self.link:
                self.link.close()
            self.link = None
            self.status.config(text=f"Couldn't connect: {e}", foreground="#ff7a7a")

    # -- LED actions
    def send(self, led, pct):
        if not self.link:
            return
        try:
            levels, _ = self.link.set(led + 1, pct)
            self.show(levels)
        except Exception as e:
            self.status.config(text=f"Lost connection: {e}", foreground="#ff7a7a")

    def toggle(self, i):
        self.send(i, 0 if self.levels[i] else 100)

    def slide(self, i, pct):
        if not self._busy and pct != self.levels[i]:
            self.send(i, pct)

    def set_all(self, pct):
        self.disco = False
        for i in range(NUM_LEDS):
            self.send(i, pct)

    def toggle_disco(self):
        self.disco = not self.disco
        if self.disco:
            self.disco_step()

    def disco_step(self):
        if not self.disco or not self.link:
            return
        i = random.randrange(NUM_LEDS)
        self.send(i, random.choice((0, 0, 30, 100, 100)))
        self.after(150, self.disco_step)

    # -- drawing
    def show(self, levels):
        self.levels = list(levels)
        self._busy = True                      # don't echo slider moves back
        for i, v in enumerate(self.levels):
            self.sliders[i].set(v)
            if v:
                light = 30 + v * 0.35          # brighter yellow for higher %
                col = hls_to_hex(45 / 360, light / 100, 1.0)
            else:
                col = "#333333"
            self.bulbs[i].itemconfig("bulb", fill=col)
        self._busy = False

    def quit_app(self):
        self.disco = False
        if self.link:
            self.link.close()
        self.destroy()


def hls_to_hex(h, l, s):
    import colorsys
    r, g, b = colorsys.hls_to_rgb(h, l, s)
    return "#%02x%02x%02x" % (int(r * 255), int(g * 255), int(b * 255))


if __name__ == "__main__":
    App().mainloop()
