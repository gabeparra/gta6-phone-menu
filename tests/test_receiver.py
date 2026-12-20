"""The actual HTTP parser, catalog and state machine on a private loopback socket."""
import http.client
import json
import os
import subprocess
import unittest
from pathlib import Path


class Receiver(unittest.TestCase):
    def open(self, mode="--clock"):
        binary = os.environ.get("TEST_RECEIVER", Path(__file__).resolve().parents[1] / "build/test-receiver")
        self.child = subprocess.Popen([binary, mode], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        self.addCleanup(self.close)
        host, port = self.child.stdout.readline().strip().split(":")
        self.assertEqual(host, "127.0.0.1")
        self.port = int(port)

    def close(self):
        self.child.stdin.close()
        try:
            self.assertEqual(self.child.wait(timeout=3), 0)
            self.assertIn("restored=yes", self.child.stdout.read())
        finally:
            self.child.stdout.close()
            if self.child.poll() is None:
                self.child.kill()
                self.child.wait()

    def call(self, path, expected=200, method="GET", body=None):
        client = http.client.HTTPConnection("127.0.0.1", self.port, timeout=2)
        try:
            if method == "POST":
                client.request(method, path, json.dumps(body or {}), {"Content-Type": "application/json"})
            else:
                client.request(method, path)
            resp = client.getresponse()
            self.assertEqual(resp.status, expected)
            data = resp.read()
            self.last_length = len(data)
            return json.loads(data)
        finally:
            client.close()

    def step(self, ms):
        print(ms, file=self.child.stdin, flush=True)
        self.assertEqual(self.child.stdout.readline(), "advanced\n")
        return self.call("/status")

    def fire(self, action, expected=200):
        result = self.call("/actions/" + action, expected, "POST")
        if expected == 200:
            self.assertEqual(result, {"ok": True, "accepted": action})

    def test_unbound(self):
        self.open("--plane-only")
        self.assertEqual([a["id"] for a in self.call("/actions")["actions"]], ["plane"])
        self.assertEqual(self.call("/status")["stream"]["last_check"], "plane_only")
        for action in ("hurricane", "meteor-traffic", "vortex", "water", "dog", "clear"):
            self.fire(action, 409)
        self.fire("plane")
        self.fire("plane", 409)
        self.assertEqual(self.call("/status")["planes"], 1)

    def test_all_actions(self):
        self.open()
        actions = self.call("/actions")["actions"]
        self.assertEqual([a["id"] for a in actions],
                         ["hurricane", "meteor-traffic", "vortex", "plane", "water", "dog", "clear"])
        self.assertEqual([a["labelPt"] for a in actions],
                         ["Furacão", "Meteoros e trânsito", "Buraco negro", "Criar avião Dodo",
                          "Inundar", "Vira cachorro", "Encerrar efeito"])
        first = self.call("/status")
        self.assertTrue(first["simulated"] and first["restored"])
        self.assertFalse(first["stream"]["companion"])
        self.assertEqual(first["stream"]["backend"], "local")
        self.assertEqual(first["stream"]["supported"], 110)
        self.fire("clear", 409)
        self.fire("hurricane")
        self.fire("hurricane", 409)
        self.assertTrue(self.step(50)["storm"])
        self.assertEqual(self.call("/actions")["actions"], actions)
        self.fire("plane", 409)
        self.fire("dog", 409)
        # No client socket is open during the advance.
        self.assertTrue(self.step(16000)["restored"])
        for action in ("meteor-traffic", "vortex"):
            before = self.call("/status")
            self.fire(action)
            active = self.step(750)
            self.assertGreater(active["moves"], before["moves"])
            self.assertGreater(active["lights"], before["lights"])
            self.assertEqual(active["stream"]["active"], action)
            self.assertTrue(self.step(7250)["restored"])
        self.fire("plane")
        self.assertEqual(self.step(1000)["planes"], 1)
        self.fire("plane", 409)
        self.fire("dog")
        self.assertTrue(self.step(100)["dog"])
        self.assertTrue(self.step(13000)["restored"])
        self.fire("water")
        self.assertEqual(self.step(100)["water"], 2)
        self.fire("clear")
        self.assertEqual(self.call("/status")["stream"]["phase"], "restoring")
        self.fire("clear", 409)
        self.assertTrue(self.step(1100)["restored"])
        self.fire("water")
        self.assertTrue(self.step(11000)["restored"])

    def test_creator_discovery(self):
        self.open("--modules")
        actions = self.call("/trigger/actions")["actions"]
        offered = {a["id"]: a["params"] for a in actions}
        self.assertEqual(len(offered), len(actions))
        self.assertLessEqual(len(actions), 128)
        self.assertLess(self.last_length, 32256)
        print(f"GET /trigger/actions: {len(actions)} unique actions, {self.last_length} bytes")
        cases = {
            "spawn_prop": {"prop": "cone"}, "delete_last_prop": {}, "clear_props": {},
            "load_prop_build": {"slot": 5}, "tp_preset": {"place": "space_drop"},
            "tp_saved_slot": {"slot": 10}, "banner_alert": {"text": "hello", "style": "update"},
            "play_cue": {"cue": "positive"},
        }
        for action, params in cases.items():
            self.assertEqual(offered[action], list(params))
            body = {"action": action, "params": params}
            self.assertEqual(self.call("/trigger", 200, "POST", body)["accepted"], action)
        for action in ("mission_replay", "request_ipl", "remove_ipl", "save_location", "delete_build"):
            self.assertNotIn(action, offered)
            self.call("/trigger", 409, "POST", {"action": action})
        self.assertEqual(len(self.call("/actions")["actions"]), 7)

    def test_creator_defaults(self):
        self.open()
        offered = {a["id"] for a in self.call("/trigger/actions")["actions"]}
        self.assertTrue({"banner_alert", "play_cue"} <= offered)
        for action in ("spawn_prop", "clear_props", "tp_saved_slot", "tp_preset",
                       "skydive", "tp_waypoint", "teleport_gun"):
            self.assertNotIn(action, offered)
        self.call("/trigger", 409, "POST", {"action": "spawn_prop", "params": {"prop": "cone"}})
        self.call("/trigger", 409, "POST", {"action": "tp_preset", "params": {"place": "opera"}})

    def test_close_during_pending_change(self):
        self.open()
        self.fire("water")
        self.assertEqual(self.call("/status")["stream"]["phase"], "starting")
        # Cleanup must undo the change even before the first update.


if __name__ == "__main__":
    unittest.main()
