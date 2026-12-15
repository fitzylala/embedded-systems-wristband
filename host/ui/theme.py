"""Colours, fonts and ttk styles for the host app."""
import tkinter as tk
from tkinter import font as tkfont
from tkinter import ttk

# Colours
BG, CARD, TEXT, DIM, STALE = "#16161d", "#23232d", "#eeeeee", "#8a8a99", "#55555f"
BUTTON, BUTTON_HOVER, BORDER = "#34344a", "#44445e", "#4a4a5e"
GOOD, WARN, BAD, ACCENT = "#6fdc8c", "#ffc861", "#ff7a7a", "#5b8def"
STATE_COLOURS = {"IN": GOOD, "LEAVING": WARN, "OUT": BAD}
STATE_LOG_TAGS = {"IN": "ok", "LEAVING": "warn", "OUT": "err"}


def setup_fonts(root):
    """
    Return {name: Font}. Every font is a named font, so "Larger text" can resize
    them all at once. The caller must keep the dict: Tk deletes a named font when
    its Font object is garbage collected.
    """
    fonts = {name: tkfont.Font(root=root, name=name, exists=True) for name in
             ("TkDefaultFont", "TkTextFont", "TkHeadingFont")}
    fonts["title"] = tkfont.Font(root=root, family="Segoe UI", size=11, weight="bold")
    fonts["log"] = tkfont.Font(root=root, family="Consolas", size=9)
    fonts["dot"] = tkfont.Font(root=root, family="Segoe UI", size=13)
    return fonts


def row_height(fonts):
    """Table row height that fits the current text size."""
    return fonts["TkDefaultFont"].metrics("linespace") + 8


def setup_tick_indicator(root, style, fonts):
    """
    Checkboxes: a filled box with a tick, instead of the theme's ☒ cross.

    Returns {name: PhotoImage}. The caller must keep the dict: an image goes
    blank when its PhotoImage object is garbage collected.
    """
    tick_imgs = {k: tk.PhotoImage(master=root) for k in
                 ("off", "on", "off_dis", "on_dis")}
    draw_ticks(tick_imgs, fonts)
    style.element_create("Tick.indicator", "image", tick_imgs["off"],
                         ("disabled", "selected", tick_imgs["on_dis"]),
                         ("disabled", tick_imgs["off_dis"]),
                         ("selected", tick_imgs["on"]),
                         padding=(0, 0, 5, 0))
    style.layout("Card.TCheckbutton", [("Checkbutton.padding", {"sticky": "nswe", "children": [
        ("Tick.indicator", {"side": "left", "sticky": ""}),
        ("Checkbutton.label", {"side": "left", "sticky": "nswe"})]})])
    return tick_imgs


def draw_ticks(tick_imgs, fonts):
    """(Re)draw the checkbox images at a size that matches the current text."""
    size = max(12, round(fonts["TkDefaultFont"].metrics("linespace") * 0.8))
    thick = max(2, size // 7)
    looks = {"off": (CARD, BORDER, None), "on": (ACCENT, ACCENT, TEXT),
             "off_dis": (CARD, "#30303c", None), "on_dis": ("#30303c", "#30303c", STALE)}
    tick = ((0.22, 0.52), (0.42, 0.72), (0.78, 0.30))  # a ✓ as two strokes
    for key, (fill, edge, mark) in looks.items():
        img = tick_imgs[key]
        img.blank()
        img.configure(width=size, height=size)
        img.put(edge, to=(0, 0, size, size))
        img.put(fill, to=(1, 1, size - 1, size - 1))
        if not mark:
            continue
        for (x0, y0), (x1, y1) in zip(tick, tick[1:]):
            steps = size * 2
            for i in range(steps + 1):
                x = round((x0 + (x1 - x0) * i / steps) * size - thick / 2)
                y = round((y0 + (y1 - y0) * i / steps) * size - thick / 2)
                img.put(mark, to=(x, y, x + thick, y + thick))


def setup_style(root, fonts):
    """Apply the dark theme. Returns (style, tick_imgs); the caller must keep tick_imgs."""
    style = ttk.Style(root)
    style.theme_use("clam")
    tick_imgs = setup_tick_indicator(root, style, fonts)
    style.configure(".", background=BG, foreground=TEXT, fieldbackground=CARD)
    style.configure("TLabel", background=BG, foreground=TEXT)
    style.configure("Card.TFrame", background=CARD)
    style.configure("Card.TLabel", background=CARD, foreground=TEXT)
    style.configure("Dim.TLabel", background=CARD, foreground=DIM)
    style.configure("Stale.TLabel", background=CARD, foreground=STALE)
    style.configure("TButton", background=BUTTON, foreground=TEXT, bordercolor=BORDER,
                    lightcolor=BUTTON, darkcolor=BUTTON, focuscolor=BUTTON)
    style.map("TButton",
              background=[("disabled", CARD), ("active", BUTTON_HOVER)],
              foreground=[("disabled", STALE)],
              lightcolor=[("disabled", CARD)], darkcolor=[("disabled", CARD)],
              bordercolor=[("disabled", "#30303c")])
    style.configure("Title.TLabel", background=CARD, foreground=TEXT,
                    font=fonts["title"])
    style.configure("Card.TCheckbutton", background=CARD, foreground=TEXT)
    style.map("Card.TCheckbutton", background=[("active", CARD)])
    style.configure("TCheckbutton", background=BG, foreground=TEXT)
    style.map("TCheckbutton", background=[("active", BG)])
    style.configure("TCombobox", fieldbackground=CARD, foreground=TEXT, background=BUTTON,
                    arrowcolor=TEXT, selectbackground=CARD, selectforeground=TEXT)
    # A read-only combobox gets the theme's light grey unless overridden.
    style.map("TCombobox",
              fieldbackground=[("readonly", CARD), ("disabled", CARD)],
              foreground=[("disabled", STALE), ("readonly", TEXT)],
              selectbackground=[("readonly", CARD)], selectforeground=[("readonly", TEXT)],
              arrowcolor=[("disabled", STALE)])
    # The port box is locked while connected, but its name must stay readable.
    style.map("Port.TCombobox", foreground=[("disabled", TEXT)],
              fieldbackground=[("disabled", BG)], arrowcolor=[("disabled", STALE)])
    root.option_add("*TCombobox*Listbox.background", CARD)
    root.option_add("*TCombobox*Listbox.foreground", TEXT)
    style.map("TEntry", foreground=[("disabled", STALE)])
    style.map("Card.TCheckbutton", foreground=[("disabled", STALE)])
    style.configure("TEntry", fieldbackground=CARD, foreground=TEXT, insertcolor=TEXT)
    style.configure("Treeview", background=CARD, fieldbackground=CARD, foreground=TEXT,
                    rowheight=row_height(fonts))
    style.configure("Treeview.Heading", background="#2e2e3a", foreground=TEXT)
    style.map("Treeview.Heading", background=[("active", BUTTON_HOVER)])
    style.configure("Vertical.TScrollbar", background=BUTTON, troughcolor=CARD,
                    bordercolor=CARD, arrowcolor=TEXT, lightcolor=BUTTON, darkcolor=BUTTON)
    return style, tick_imgs
