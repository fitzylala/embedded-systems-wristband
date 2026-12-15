"""
Tests for ConductorState, using fake messages and made-up times (no board, no UI).

Run from the host folder:   python -m unittest discover tests -v
"""
import subprocess
import sys
import unittest
from pathlib import Path

HOST = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(HOST))

from state import ConductorState, LogEntry  # noqa: E402


def band(state="IN", dev="A3F2", rssi=-58, **extra):
    return {"type": "band", "dev": dev, "rssi": rssi, "state": state,
            "offset_us": 140, "missed": 0, **extra}


def status(show="running", host=True, **extra):
    return {"type": "status", "show": show, "host": host, "beacons_sent": 1, "cues_sent": 0,
            **extra}


class StateTest(unittest.TestCase):
    """Starts each test connected at time 100."""

    def setUp(self):
        self.state = ConductorState()
        self.state.connected(100.0)

    def keep_status_fresh(self, now):
        """Stop "conductor silent" events from getting in the way."""
        self.state.handle(status(), now)


class PresenceTests(StateTest):
    def test_first_report(self):
        self.assertEqual(self.state.handle(band("IN"), 101),
                         [LogEntry("— Wristband A3F2 reporting: IN, -58 dBm", "ok")])

    def test_each_change_is_logged_with_its_colour(self):
        self.state.handle(band("IN"), 101)
        self.assertEqual(self.state.handle(band("LEAVING", rssi=-80), 102),
                         [LogEntry("— Wristband A3F2: IN → LEAVING (-80 dBm)", "warn")])
        self.assertEqual(self.state.handle(band("OUT", rssi=-95), 103),
                         [LogEntry("— Wristband A3F2: LEAVING → OUT (-95 dBm)", "err")])
        self.assertEqual(self.state.handle(band("IN", rssi=-50), 104),
                         [LogEntry("— Wristband A3F2: OUT → IN (-50 dBm)", "ok")])

    def test_same_state_is_not_logged_but_is_stored(self):
        self.state.handle(band("IN"), 101)
        self.assertEqual(self.state.handle(band("IN", rssi=-61, missed=4), 102), [])
        stored = self.state.bands["A3F2"]
        self.assertEqual((stored.rssi, stored.missed, stored.seen_at), (-61, 4, 102))

    def test_bands_are_tracked_separately(self):
        self.state.handle(band("IN", dev="A3F2"), 101)
        self.state.handle(band("OUT", dev="00F1"), 101)
        self.assertEqual(self.state.handle(band("OUT", dev="00F1"), 102), [])
        self.assertEqual(self.state.bands["A3F2"].state, "IN")


class StaleBandTests(StateTest):
    def setUp(self):
        super().setUp()
        self.state.handle(band("IN"), 100)
        self.keep_status_fresh(110)

    def test_stale_only_after_the_timeout_and_logged_once(self):
        self.assertEqual(self.state.tick(110.0), [])
        self.assertEqual(self.state.tick(110.1),
                         [LogEntry("— Wristband A3F2 stopped reporting", "warn")])
        self.assertTrue(self.state.bands["A3F2"].stale)
        self.assertEqual(self.state.tick(110.4), [])

    def test_recovers_and_can_go_stale_again(self):
        self.state.tick(110.1)
        self.assertEqual(self.state.handle(band("IN"), 111),
                         [LogEntry("— Wristband A3F2 reporting again", "ok")])
        self.assertFalse(self.state.bands["A3F2"].stale)
        self.keep_status_fresh(121)
        self.assertEqual(self.state.tick(121.5),
                         [LogEntry("— Wristband A3F2 stopped reporting", "warn")])

    def test_recovering_in_a_new_state_logs_only_the_change(self):
        self.state.tick(110.1)
        self.assertEqual(self.state.handle(band("OUT", rssi=-90), 111),
                         [LogEntry("— Wristband A3F2: IN → OUT (-90 dBm)", "err")])
        self.assertFalse(self.state.bands["A3F2"].stale)

    def test_not_logged_while_disconnected(self):
        self.state.disconnected()
        self.assertEqual(self.state.tick(200), [])


class AckTests(StateTest):
    def test_round_trip_time(self):
        self.state.command_sent(1, 100.0)
        self.assertEqual(self.state.handle({"type": "ack", "id": 1, "ok": True}, 100.012),
                         [LogEntry("  ✓ ok (12 ms)", "ok", 1)])
        self.assertEqual(self.state.pending, {})

    def test_acks_out_of_order_use_their_own_send_times(self):
        self.state.command_sent(1, 100.0)
        self.state.command_sent(2, 100.5)
        self.assertEqual(self.state.handle({"type": "ack", "id": 2, "ok": True}, 100.6),
                         [LogEntry("  ✓ ok (100 ms)", "ok", 2)])
        self.assertEqual(self.state.handle({"type": "ack", "id": 1, "ok": True}, 100.7),
                         [LogEntry("  ✓ ok (700 ms)", "ok", 1)])

    def test_failed_ack_gives_the_reason(self):
        self.state.command_sent(3, 100.0)
        msg = {"type": "ack", "id": 3, "ok": False, "error": "unknown pattern"}
        self.assertEqual(self.state.handle(msg, 100.02),
                         [LogEntry("  ✗ unknown pattern (20 ms)", "err", 3)])

    def test_no_ack_after_the_timeout_then_a_late_ack_is_unknown(self):
        self.state.command_sent(1, 100.0)
        self.assertEqual(self.state.tick(102.0), [])
        self.assertEqual(self.state.tick(102.1), [LogEntry("  no ack", "warn", 1)])
        self.assertEqual(self.state.tick(102.4), [])
        self.assertEqual(self.state.handle({"type": "ack", "id": 1, "ok": True}, 102.5),
                         [LogEntry("← ack for unknown command #1", "warn")])

    def test_disconnecting_gives_up_on_waiting_commands(self):
        self.state.command_sent(1, 100.0)
        self.state.command_sent(2, 100.1)
        self.assertEqual(self.state.disconnected(),
                         [LogEntry("  no ack", "warn", 1), LogEntry("  no ack", "warn", 2)])
        self.assertEqual(self.state.pending, {})
        self.assertEqual(self.state.disconnected(), [])

    def test_old_commands_do_not_affect_reused_ids_after_a_quick_reconnect(self):
        self.state.command_sent(1, 100.0)
        self.state.command_sent(2, 100.0)
        self.state.disconnected()
        self.state.connected(101.0)
        self.state.command_sent(1, 101.5)
        self.assertEqual(self.state.tick(102.1), [])  # old ids would time out here
        self.assertEqual(self.state.handle({"type": "ack", "id": 2, "ok": True}, 102.2),
                         [LogEntry("← ack for unknown command #2", "warn")])
        self.assertEqual(self.state.handle({"type": "ack", "id": 1, "ok": True}, 102.5),
                         [LogEntry("  ✓ ok (1000 ms)", "ok", 1)])


class StatusTests(StateTest):
    def test_show_change(self):
        self.assertEqual(self.state.handle(status("stopped"), 101), [])
        self.assertEqual(self.state.handle(status("running"), 102),
                         [LogEntry("— Show: stopped → running", None)])

    def test_host_lost_and_heard_again(self):
        self.state.handle(status(host=True), 101)
        self.assertEqual(self.state.handle(status(host=False), 102),
                         [LogEntry("— Conductor reports it cannot hear the host", "warn")])
        self.assertEqual(self.state.handle(status(host=False), 103), [])
        self.assertEqual(self.state.handle(status(host=True), 104),
                         [LogEntry("— Conductor hears the host again", "ok")])

    def test_silent_and_back(self):
        self.state.handle(status(), 101)
        self.assertEqual(self.state.tick(104.0), [])
        self.assertEqual(self.state.tick(104.1),
                         [LogEntry("— Conductor went silent: no status for 3 s", "warn")])
        self.assertEqual(self.state.tick(104.4), [])
        self.assertEqual(self.state.handle(status(), 105),
                         [LogEntry("— Conductor status is back", "ok")])

    def test_never_any_status(self):
        self.assertEqual(
            self.state.tick(103.1),
            [LogEntry("— No status from the conductor 3 s after connecting", "warn")])


class MalformedMessageTests(StateTest):
    def test_unknown_or_missing_type_is_logged_as_it_is(self):
        for msg in ({"type": "mystery", "x": 1}, {"type": None}, {"type": ["band"]}, {}):
            with self.subTest(msg=msg):
                self.assertEqual(self.state.handle(msg, 101), [LogEntry(f"← {msg}", "warn")])

    def test_bad_ack_ids_are_unknown_and_leave_commands_waiting(self):
        self.state.command_sent(1, 100.0)
        for bad in ([1], {"a": 1}, "1", True, None, 99):
            with self.subTest(id=bad):
                self.assertEqual(self.state.handle({"type": "ack", "id": bad, "ok": True}, 101),
                                 [LogEntry(f"← ack for unknown command #{bad}", "warn")])
        self.assertEqual(self.state.handle({"type": "ack", "ok": True}, 101),
                         [LogEntry("← ack for unknown command #None", "warn")])
        self.assertEqual(self.state.pending, {1: 100.0})

    def test_ack_without_ok_or_error_counts_as_failed(self):
        self.state.command_sent(1, 100.0)
        self.assertEqual(self.state.handle({"type": "ack", "id": 1}, 100.005),
                         [LogEntry("  ✗ failed (5 ms)", "err", 1)])

    def test_bad_host_value_is_unknown(self):
        for bad in ([], {}, "maybe", 7, None):
            with self.subTest(host=bad):
                self.assertEqual(self.state.handle(status(host=bad), 101), [])
                self.assertIsNone(self.state.host_seen)
                self.assertIsNone(self.state.status["host"])

    def test_empty_status_still_counts_as_a_status(self):
        self.assertEqual(self.state.handle({"type": "status"}, 102), [])
        self.assertEqual(self.state.since_status(102.5), 0.5)

    def test_band_with_missing_fields(self):
        self.assertEqual(self.state.handle({"type": "band"}, 101),
                         [LogEntry("— Wristband ? reporting: ?, – dBm", None)])

    def test_band_with_wrong_types(self):
        msg = {"type": "band", "dev": [1], "state": {"a": 1}, "rssi": None}
        self.assertEqual(self.state.handle(msg, 101),
                         [LogEntry("— Wristband [1] reporting: {'a': 1}, None dBm", None)])


class NoUiTests(unittest.TestCase):
    def test_state_does_not_load_tkinter(self):
        code = "import sys, state; sys.exit('tkinter' in sys.modules)"
        self.assertEqual(subprocess.run([sys.executable, "-c", code], cwd=HOST).returncode, 0)


if __name__ == "__main__":
    unittest.main()
