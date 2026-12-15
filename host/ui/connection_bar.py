"""The bar across the top of the window: port, Connect, status line, text size."""
import tkinter as tk
from tkinter import ttk

from ui.theme import BG, DIM


class ConnectionBar(tk.Frame):
    """
    Shows the connection and reports button clicks. It knows nothing about the
    serial link: the owner passes in callbacks and calls the set_ methods.

    port            port name selected at first, or ""
    ports           port names to list
    dot_font        font for the coloured status dot
    on_connect      called when Connect / Disconnect is clicked
    on_refresh      called when the ↻ button is clicked
    on_toggle_text  called when "Larger text" / "Normal text" is clicked
    """

    def __init__(self, parent, *, port, ports, dot_font, on_connect, on_refresh,
                 on_toggle_text):
        super().__init__(parent, bg=BG)
        ttk.Label(self, text="Port").pack(side="left")
        self._port_var = tk.StringVar(master=self, value=port)
        self._port_box = ttk.Combobox(self, textvariable=self._port_var, width=10,
                                      values=ports, style="Port.TCombobox")
        self._port_box.pack(side="left", padx=(6, 2))
        ttk.Button(self, text="↻", width=3, command=on_refresh).pack(side="left")
        self._connect_btn = ttk.Button(self, text="Connect", command=on_connect)
        self._connect_btn.pack(side="left", padx=(6, 12))
        self._dot = tk.Label(self, text="●", bg=BG, fg=DIM, font=dot_font)
        self._dot.pack(side="left")
        self._text_btn = ttk.Button(self, text="Larger text", command=on_toggle_text)
        self._text_btn.pack(side="right")
        self._status = ttk.Label(self, text="Not connected", foreground=DIM)
        self._status.pack(side="left", padx=6)

    def get_port(self):
        """The port name in the box, exactly as picked or typed."""
        return self._port_var.get()

    def set_port(self, port):
        self._port_var.set(port)

    def set_ports(self, ports):
        """Replace the list of ports offered in the dropdown."""
        self._port_box["values"] = ports

    def set_connected(self, connected):
        """Switch the button between Connect and Disconnect; lock the port while connected."""
        self._connect_btn.config(text="Disconnect" if connected else "Connect")
        self._port_box.state(["disabled" if connected else "!disabled"])

    def set_status(self, text, colour):
        """Set the status line; the dot takes the same colour."""
        self._status.config(text=text, foreground=colour)
        self._dot.config(fg=colour)

    def set_large_text(self, large):
        """Make the text size button offer the other size."""
        self._text_btn.config(text="Normal text" if large else "Larger text")
