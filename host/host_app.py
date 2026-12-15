"""
Host app for the concert wristband system: control and monitor the conductor.

Run:   python host_app.py        (needs:  python -m pip install -r requirements.txt)

The laptop is plugged into the conductor ESP32 over USB. From here you can
start and stop the show, send light cues, change the conductor's transmit power,
and watch the conductor's status and every wristband's reports.

The show does not depend on this app. If the app is closed or the cable is
pulled, the conductor notices the missing heartbeat and runs its default show.
This app keeps its window open, retries the connection every 2 s, and carries
on when the conductor is back.

This file only starts the app. The window is in ui/app.py.
"""
from ui.app import App


def _sharp_on_windows():
    """Stop Windows display scaling from stretching (and blurring) the window."""
    try:
        import ctypes
        ctypes.windll.shcore.SetProcessDpiAwareness(1)
    except (AttributeError, OSError):
        pass  # not Windows, or an old version


if __name__ == "__main__":
    _sharp_on_windows()
    App().mainloop()
