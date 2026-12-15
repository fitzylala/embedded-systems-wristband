"""The Log panel: timestamped lines, with ack results added to command lines."""
import time
import tkinter as tk
from tkinter import ttk

from config import LOG_MAX_LINES
from ui.card import Card
from ui.theme import BAD, CARD, DIM, GOOD, TEXT, WARN


class LogTable(Card):
    """
    Shows log lines, oldest first. The "show raw lines" checkbox only changes
    what is visible, so the panel handles it itself and needs no callbacks.

    Line tags: "ok", "warn" and "err" set the colour; "raw" lines are hidden
    unless the checkbox is ticked.

    font  font for the log text
    """

    def __init__(self, parent, *, font):
        super().__init__(parent, "Log")
        self._show_raw = tk.IntVar(master=self, value=0)
        ttk.Checkbutton(self, text="show raw lines", variable=self._show_raw,
                        style="Card.TCheckbutton", command=self._apply_raw_filter
                        ).place(relx=1.0, y=0, anchor="ne")
        self._text = tk.Text(self.body, height=9, bg=CARD, fg=TEXT, insertbackground=TEXT,
                             relief="flat", font=font, wrap="none", state="disabled")
        scroll = ttk.Scrollbar(self.body, command=self._text.yview)
        self._text.configure(yscrollcommand=scroll.set)
        scroll.pack(side="right", fill="y")
        self._text.pack(fill="both", expand=True)
        self._text.tag_configure("time", foreground=DIM)
        self._text.tag_configure("raw", foreground=DIM)
        self._text.tag_configure("ok", foreground=GOOD)
        self._text.tag_configure("warn", foreground=WARN)
        self._text.tag_configure("err", foreground=BAD)
        self._apply_raw_filter()

    def add_line(self, text, tag=None, ack_mark=None):
        """
        Append one line with the current time. `ack_mark` is a command id: it leaves
        a place at the end of the line for mark_ack() to fill in.
        """
        at_bottom = self._text.yview()[1] >= 0.999
        self._text.configure(state="normal")
        tags = (tag,) if tag else ()
        self._text.insert("end", time.strftime("%H:%M:%S "), ("time",) + tags)
        self._text.insert("end", text, tags)
        if ack_mark is not None:
            self._text.mark_set(f"ack{ack_mark}", "end-1c")
            self._text.mark_gravity(f"ack{ack_mark}", "left")
        self._text.insert("end", "\n", tags)
        lines = int(self._text.index("end-1c").split(".")[0])
        if lines > LOG_MAX_LINES:
            self._text.delete("1.0", f"{lines - LOG_MAX_LINES + 1}.0")
        self._text.configure(state="disabled")
        if at_bottom:
            self._text.see("end")

    def mark_ack(self, cmd_id, text, tag):
        """Write the ack result at the end of the command's log line."""
        mark = f"ack{cmd_id}"
        if mark not in self._text.mark_names():
            return
        self._text.configure(state="normal")
        self._text.insert(mark, text, (tag,))
        self._text.mark_unset(mark)
        self._text.configure(state="disabled")

    def _apply_raw_filter(self):
        self._text.tag_configure("raw", elide=not self._show_raw.get())
        self._text.see("end")
