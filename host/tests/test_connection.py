"""
Tests for ConnectionManager, using a fake link and a fake clock (no board, no UI).

Run from the host folder:   python -m unittest discover tests -v
"""
import queue
import subprocess
import sys
import unittest
from pathlib import Path

HOST = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HOST))

from conductor_link import ConductorLink  # noqa: E402
from connection import ConnectionManager  # noqa: E402

LOST_LOG = ("log", "Connection lost (unplugged); retrying every 2 s", "err")


class FakeLink:
    def __init__(self):
        self.events = queue.Queue()
        self.heartbeats = 0
        self.closed = False

    def heartbeat(self):
        self.heartbeats += 1

    def close(self):
        self.closed = True


class ConnectionTest(unittest.TestCase):
    """`calls` records every callback; `tries` the time and port of every open."""

    def setUp(self):
        self.now = 100.0
        self.calls = []
        self.tries = []
        self.port_works = True
        self.conn = ConnectionManager(
            on_opened=lambda: self.calls.append("opened"),
            on_closed=lambda: self.calls.append("closed"),
            on_message=lambda msg, at: self.calls.append(("msg", msg, at)),
            on_raw=lambda line: self.calls.append(("raw", line)),
            on_log=lambda text, tag: self.calls.append(("log", text, tag)),
            open_link=self.open_link, clock=lambda: self.now)

    def open_link(self, port):
        self.tries.append((self.now, port))
        if not self.port_works:
            raise OSError("busy")
        return FakeLink()

    def take_calls(self):
        calls, self.calls = self.calls, []
        return calls

    def poll_until(self, end):
        """Poll every 0.25 s up to and including `end`."""
        while self.now < end:
            self.now += 0.25
            self.conn.poll()

    def connect(self):
        self.conn.connect("COM5")
        self.take_calls()
        self.tries.clear()

    def unplug(self):
        self.conn.link.events.put(("lost", "unplugged", self.now))
        self.conn.poll()


class ConnectTests(ConnectionTest):
    def test_connect(self):
        self.conn.connect(" COM5 ")
        self.assertEqual(self.tries, [(100.0, "COM5")])
        self.assertEqual(self.calls, ["opened", ("log", "Connected to COM5", "ok")])
        self.assertTrue(self.conn.want_connected)

    def test_no_port(self):
        self.conn.connect("  ")
        self.assertEqual(self.tries, [])
        self.assertEqual(self.calls, [("log", "Pick a port first", "err")])
        self.assertFalse(self.conn.want_connected)

    def test_failed_first_connect_is_not_retried(self):
        self.port_works = False
        self.conn.connect("COM5")
        self.assertEqual(self.calls, [("log", "Couldn't open COM5: busy", "err")])
        self.assertFalse(self.conn.want_connected)
        self.poll_until(110)
        self.assertEqual(len(self.tries), 1)

    def test_toggle(self):
        self.conn.toggle("COM5")
        self.assertIsNotNone(self.conn.link)
        self.conn.toggle("COM5")
        self.assertIsNone(self.conn.link)


class ManualDisconnectTests(ConnectionTest):
    def test_closes_the_link_and_never_retries(self):
        self.connect()
        link = self.conn.link
        self.conn.disconnect()
        self.assertTrue(link.closed)
        self.assertEqual(self.take_calls(), ["closed", ("log", "Disconnected by user", "warn")])
        self.poll_until(120)
        self.assertEqual(self.tries, [])
        self.assertEqual(self.calls, [])

    def test_drop_not_yet_noticed_when_disconnecting_is_ignored(self):
        self.connect()
        self.conn.link.events.put(("lost", "unplugged", self.now))
        self.conn.disconnect()
        self.take_calls()
        self.poll_until(120)
        self.assertEqual((self.tries, self.calls), ([], []))

    def test_disconnecting_while_retrying_stops_the_retries(self):
        self.connect()
        self.port_works = False
        self.unplug()
        self.poll_until(102)
        self.assertEqual(len(self.tries), 1)
        self.conn.disconnect()
        self.port_works = True
        self.poll_until(120)
        self.assertEqual(len(self.tries), 1)
        self.assertIsNone(self.conn.link)


class DropTests(ConnectionTest):
    def test_drop_is_reported_and_retried_after_2_s(self):
        self.connect()
        link = self.conn.link
        self.unplug()
        self.assertTrue(link.closed)
        self.assertEqual(self.take_calls(), ["closed", LOST_LOG])
        self.assertTrue(self.conn.want_connected)
        self.poll_until(101.75)
        self.assertEqual(self.tries, [])
        self.poll_until(102)
        self.assertEqual(self.tries, [(102.0, "COM5")])
        self.assertEqual(self.calls, ["opened", ("log", "Reconnected to COM5", "ok")])

    def test_failed_retries_repeat_every_2_s_without_logging(self):
        self.connect()
        self.port_works = False
        self.unplug()
        self.take_calls()
        self.poll_until(107)
        self.assertEqual([t for t, _ in self.tries], [102.0, 104.0, 106.0])
        self.assertEqual(self.calls, [])
        self.port_works = True
        self.poll_until(108)
        self.assertEqual(self.calls, ["opened", ("log", "Reconnected to COM5", "ok")])

    def test_no_more_tries_once_reconnected(self):
        self.connect()
        self.unplug()
        self.poll_until(120)
        self.assertEqual(len(self.tries), 1)

    def test_a_second_drop_is_retried_too(self):
        self.connect()
        self.unplug()
        self.poll_until(102)
        self.unplug()
        self.poll_until(104)
        self.assertEqual([t for t, _ in self.tries], [102.0, 104.0])

    def test_connecting_by_hand_cancels_the_old_retry(self):
        self.connect()
        self.unplug()
        self.conn.disconnect()
        self.now = 101.0
        self.conn.connect("COM7")
        self.poll_until(120)
        self.assertEqual(self.tries, [(101.0, "COM7")])


class ReceiveTests(ConnectionTest):
    def test_lines_are_passed_on_in_order_up_to_a_drop(self):
        self.connect()
        events = self.conn.link.events
        events.put(("raw", "boot", 100.1))
        events.put(("msg", {"type": "status"}, 100.2))
        events.put(("lost", "unplugged", 100.3))
        self.conn.poll()
        self.assertEqual(self.calls, [("raw", "boot"), ("msg", {"type": "status"}, 100.2),
                                      "closed", LOST_LOG])

    def test_last_msg_time_counts_any_line_and_resets_on_reconnect(self):
        self.connect()
        self.assertIsNone(self.conn.last_msg_at)
        self.conn.link.events.put(("raw", "boot", 100.1))
        self.conn.poll()
        self.assertEqual(self.conn.last_msg_at, 100.1)
        self.unplug()
        self.poll_until(102)
        self.assertIsNone(self.conn.last_msg_at)


class HeartbeatTests(ConnectionTest):
    def test_sent_only_while_connected(self):
        self.conn.heartbeat()  # not connected: does nothing
        self.connect()
        first = self.conn.link
        self.conn.heartbeat()
        self.conn.heartbeat()
        self.assertEqual(first.heartbeats, 2)
        self.unplug()
        self.conn.heartbeat()
        self.assertEqual(first.heartbeats, 2)
        self.poll_until(102)
        self.conn.heartbeat()
        self.assertEqual((first.heartbeats, self.conn.link.heartbeats), (2, 1))


class ShutDownTests(ConnectionTest):
    def test_closes_without_callbacks_or_retries(self):
        self.connect()
        link = self.conn.link
        self.conn.shut_down()
        self.poll_until(120)
        self.assertTrue(link.closed)
        self.assertEqual((self.tries, self.calls), ([], []))


class RealLinkTests(ConnectionTest):
    """The real ConductorLink, over a fake transport that fails like a pulled cable."""

    def test_read_error_is_a_drop(self):
        class PulledCable:
            def read(self):
                raise OSError("unplugged")

            def close(self):
                pass

        self.conn._open_link = lambda port: ConductorLink(PulledCable())
        self.connect()
        self.conn.link._reader.join(timeout=2)
        self.conn.poll()
        self.assertEqual(self.calls, ["closed", LOST_LOG])


class NoUiTests(unittest.TestCase):
    def test_connection_does_not_load_tkinter(self):
        code = "import sys, connection; sys.exit('tkinter' in sys.modules)"
        self.assertEqual(subprocess.run([sys.executable, "-c", code], cwd=HOST).returncode, 0)


class FindConductorTests(ConnectionTest):
    """Several boards are plugged in and only one is the conductor."""

    WRISTBAND_LINE = ("raw", "I (1234) presence: state=OUT RSSI_filtered=-100 dBm", 1.0)

    def test_moves_on_from_a_wristband(self):
        self.conn.find_conductor(["COM5", "COM6"])
        wristband = self.conn.link
        wristband.events.put(self.WRISTBAND_LINE)
        self.conn.poll()
        self.assertTrue(wristband.closed)
        self.assertEqual(self.conn.port, "COM6")
        self.assertIsNot(self.conn.link, wristband)
        self.assertTrue(self.conn.want_connected)

    def test_moves_on_from_a_silent_board(self):
        self.conn.find_conductor(["COM5", "COM6"])
        self.poll_until(103.0)
        self.assertEqual(self.conn.port, "COM5")
        self.poll_until(103.5)
        self.assertEqual(self.conn.port, "COM6")

    def test_stays_on_the_conductor(self):
        self.conn.find_conductor(["COM5", "COM6"])
        self.conn.link.events.put(("msg", {"type": "status"}, 1.0))
        self.poll_until(120.0)
        self.assertEqual([port for _, port in self.tries], ["COM5"])

    def test_skips_a_port_that_will_not_open(self):
        real_open = self.open_link

        def open_link(port):
            if port == "COM5":
                raise OSError("busy")
            return real_open(port)
        self.conn._open_link = open_link
        self.conn.find_conductor(["COM5", "COM6"])
        self.assertEqual(self.conn.port, "COM6")
        self.assertTrue(self.conn.want_connected)

    def test_keeps_the_board_if_no_other_port_opens(self):
        self.conn.find_conductor(["COM5", "COM6"])
        link = self.conn.link
        self.port_works = False
        self.poll_until(110.0)
        self.assertIs(self.conn.link, link)
        self.assertFalse(link.closed)

    def test_port_picked_by_hand_that_is_a_wristband_is_closed_and_reported_once(self):
        self.connect()
        link = self.conn.link
        for _ in range(3):
            link.events.put(self.WRISTBAND_LINE)
        self.conn.poll()
        errors = [c for c in self.take_calls() if c[0] == "log"]
        self.assertEqual(len(errors), 1)
        self.assertIn("COM5 is a wristband", errors[0][1])
        self.assertTrue(link.closed)
        self.assertIsNone(self.conn.link)
        self.assertFalse(self.conn.want_connected)  # stops retrying; the port can be changed
        self.poll_until(120.0)
        self.assertEqual(self.tries, [])  # no retries

    def test_disconnect_stops_the_search(self):
        self.conn.find_conductor(["COM5", "COM6"])
        self.conn.disconnect()
        self.poll_until(120.0)
        self.assertIsNone(self.conn.link)
        self.assertEqual(len(self.tries), 1)


if __name__ == "__main__":
    unittest.main()
