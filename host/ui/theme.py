"""Colours, fonts and ttk styles for the host app."""
import tkinter as tk
from tkinter import font as tkfont
from tkinter import ttk

# Colours
BG, CARD, TEXT, DIM, STALE = "#16161d", "#23232d", "#eeeeee", "#8a8a99", "#55555f"
BUTTON, BUTTON_HOVER, BORDER = "#34344a", "#44445e", "#4a4a5e"
GOOD, WARN, BAD = "#6fdc8c", "#ffc861", "#ff7a7a"
STATE_COLOURS = {"IN": GOOD, "LEAVING": WARN, "OUT": BAD}


def setup_fonts(root):
    """
    Return {name: Font}. The caller must keep the dict: Tk deletes a named font when
    its Font object is garbage collected.
    """
    fonts = {"TkDefaultFont": tkfont.Font(root=root, name="TkDefaultFont", exists=True)}
    fonts["title"] = tkfont.Font(root=root, family="Segoe UI", size=11, weight="bold")
    fonts["log"] = tkfont.Font(root=root, family="Consolas", size=9)
    fonts["dot"] = tkfont.Font(root=root, family="Segoe UI", size=13)
    return fonts


def row_height(fonts):
    """Table row height that fits the current text size."""
    return fonts["TkDefaultFont"].metrics("linespace") + 8


def setup_style(root, fonts):
    """Apply the dark theme."""
    style = ttk.Style(root)
    style.theme_use("clam")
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
