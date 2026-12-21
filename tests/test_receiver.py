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
        self.read_pin()

    def read_pin(self):
        line = self.child.stdout.readline().strip()
        self.assertRegex(line, r"^PIN: [1-9][0-9]{5}$")
        self.pin = line[5:]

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

    def call(self, path, expected=200, method="GET", body=None, headers=None):
        client = http.client.HTTPConnection("127.0.0.1", self.port, timeout=2)
        try:
            if headers is None:
                headers = {"X-GiftBridge-Pin": self.pin} if self.pin and path != "/status" else {}
            if method == "POST":
                client.request(method, path, json.dumps(body or {}), {"Content-Type": "application/json", **headers})
            else:
                client.request(method, path, headers=headers)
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

    def test_pairing(self):
        self.open()
        first = self.pin
        status = self.call("/status")
        self.assertTrue(status["stream"]["enabled"] and status["pin_required"])
        self.assertNotIn(first, json.dumps(status))
        self.assertNotIn("debug_pin", json.dumps(status))
        challenge = {"error": "pin required or invalid", "pin_required": True}
        for method, path in (("GET", "/actions"), ("GET", "/trigger/actions"), ("POST", "/trigger"),
                             ("POST", "/actions/hurricane"), ("PUT", "/shutdown")):
            for headers in ({}, {"Authorization": "Bearer 000000"}):
                self.assertEqual(self.call(path, 401, method, {"action": "plane"}, headers), challenge)
        self.assertTrue(self.call("/status")["restored"])
        self.assertEqual(self.call("/status")["planes"], 0)
        bearer = {"Authorization": f"Bearer {first}"}
        self.assertEqual(self.call("/actions", headers=bearer), self.call("/actions"))
        self.assertEqual(self.call("/trigger/actions", headers=bearer), self.call("/trigger/actions"))
        self.assertEqual(self.call("/trigger", 200, "POST", {"action": "plane"}, bearer)["accepted"], "plane")

        print("off", file=self.child.stdin, flush=True)
        self.assertEqual(self.child.stdout.readline(), "PIN: Off\n")
        self.pin = None
        status = self.call("/status")
        self.assertFalse(status["stream"]["enabled"])
        self.assertIs(status["pin_required"], False)
        self.assertNotIn(first, json.dumps(status))
        self.call("/trigger", 409, "POST", {"action": "plane"})
        self.call("/trigger/actions", 409)

        print("on", file=self.child.stdin, flush=True)
        self.read_pin()
        self.assertNotEqual(self.pin, first)
        self.assertEqual(self.call("/actions", 401, headers=bearer), challenge)
        self.assertTrue(self.step(1000)["pin_required"])
        self.fire("hurricane")
        self.assertTrue(self.step(50)["storm"])
        self.assertTrue(self.call("/shutdown", method="PUT")["shutdown"])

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

    def test_vortex_trigger(self):
        self.open()
        offered = {a["id"]: a["params"] for a in self.call("/trigger/actions")["actions"]}
        self.assertEqual(offered["vortex"], ["strength", "radius"])
        self.assertEqual(offered["meteor-traffic"], [])
        self.call("/trigger", 409, "POST", {"action": "vortex", "params": {"radius": "wide"}})
        self.assertTrue(self.call("/status")["restored"])
        body = {"action": "vortex", "durationMs": 30000, "params": {"strength": 2.5, "radius": 65}}
        self.assertEqual(self.call("/trigger", 200, "POST", body)["accepted"], "vortex")
        halfway = self.step(15000)
        self.assertEqual(halfway["stream"]["seconds"], 15)
        late = self.step(14000)
        self.assertGreater(late["moves"], halfway["moves"])
        self.assertEqual(late["stream"]["seconds"], 1)
        self.call("/trigger", 200, "POST", {"action": "vortex", "durationMs": 300000})
        self.assertEqual(self.step(1000)["stream"]["seconds"], 120)
        self.assertEqual(self.step(60000)["stream"]["seconds"], 60)
        self.assertTrue(self.step(60000)["restored"])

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
