"""Linux-runnable unit tests for release check logic."""
import csv
from contextlib import redirect_stdout
import io
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import Mock, patch

import measure_speed as speed
import network_check as net
import removal_check as removal


class SpeedTests(unittest.TestCase):
    def test_phase_cpu_uses_total_logical_capacity_and_ram_peak(self):
        samples = [(1, 10, 2**20), (2, 11, 5 * 2**20), (3, 12, 2**20)]
        self.assertEqual(speed.phase_result(samples, 4),
                         {"cpu_pct": 25, "peak_working_set_mib": 5})

    def test_five_runs_include_power_and_correct_aggregates(self):
        stream = io.StringIO()
        runs = [
            ([("startup", "responsive_ms", value)], {"before": {"cpu_limit_mhz": [1800]}})
            for value in (110, 90, 130, 95, 100)
        ]
        speed.write_tsv(stream, runs)
        rows = list(csv.DictReader(io.StringIO(stream.getvalue()), delimiter="\t"))
        self.assertEqual([row["run"] for row in rows if row["record"] == "run"],
                         ["1", "2", "3", "4", "5"])
        self.assertEqual(len([row for row in rows if row["record"] == "context"]), 5)
        self.assertEqual([(row["record"], float(row["value"])) for row in rows[-2:]],
                         [("median", 100), ("worst", 130)])

    def test_launch_overrides_data_folder_for_every_invocation(self):
        exe = Path(__file__)
        with patch.dict(os.environ, {"EZSOUND_DATA_DIR": "old"}):
            with patch.object(speed.subprocess, "Popen") as popen:
                speed.launch(exe, "scratch", "--quit")
        self.assertEqual(popen.call_args.args[0], [str(exe.resolve()), "--quit"])
        self.assertEqual(popen.call_args.kwargs["env"]["EZSOUND_DATA_DIR"],
                         str(Path("scratch").resolve()))


class NetworkTests(unittest.TestCase):
    def test_descendants_discovered_in_any_order_and_kept_after_parent_exits(self):
        self.assertEqual(net.descendants({4: 3, 1: 0, 3: 2, 5: 1, 2: 1}, {2}), {2, 3, 4})
        self.assertEqual(net.descendants({2: 1, 4: 3, 6: 4}, {2, 3, 4}), {2, 4, 6})

    def test_mixed_netstat_rows(self):
        rows = """
  TCP    0.0.0.0:443       0.0.0.0:0        ABHÖREN         31
  TCP    [::]:443          [::]:0           LISTENING       31
  TCP    127.0.0.1:80      127.0.0.1:1234   ESTABLISHED     31
  TCP    192.0.2.2:1234    192.0.2.2:80     ESTABLISHED     31
  TCP    [::1]:123         [::ffff:127.0.0.1]:345  ESTABLISHED 32
  TCP    [fe80::12%5]:123  [fe80::34%5]:234  ESTABLISHED     32
  UDP    0.0.0.0:53        *:*                             31
  UDP    [::1]:53          *:*                             32
  TCP    192.0.2.2:1234    192.0.2.3:80     ESTABLISHED     99
"""
        local_ips = {net.ip("192.0.2.2"), net.ip("fe80::12%5")}
        parsed = list(net.parse_netstat(rows, {31, 32}))
        self.assertEqual([net.classify(row, local_ips) for row in parsed], [
            "listener", "listener", "local", "local", "local", "outside",
            "udp_unknown", "udp_unknown",
        ])
        with redirect_stdout(io.StringIO()) as printed:
            self.assertEqual(net.report(parsed, local_ips), 1)
        self.assertIn("listener PID=31", printed.getvalue())
        with redirect_stdout(io.StringIO()):
            self.assertEqual(net.report(parsed[-2:], local_ips), 2)
            self.assertEqual(net.report(parsed[:5], local_ips), 0)

    def test_observe_associates_new_child_seen_after_netstat(self):
        tree = Mock()
        tree.read.side_effect = [{2: 1}, {2: 1, 4: 2}]
        process = Mock(pid=2)
        process.poll.return_value = None
        output = Mock(stdout="  TCP 127.0.0.1:9000 127.0.0.1:9001 ESTABLISHED 4")
        with patch.object(net.subprocess, "run", return_value=output):
            seen = net.observe(process, 1, 0.25, tree, ready=bool)
        self.assertEqual({row.pid for row in seen}, {4})

    def test_ipv6_link_local_address_on_another_interface_is_outside(self):
        endpoint = net.Endpoint("TCP", "[fe80::2%5]:10", "[fe80::2%6]:11", "ESTABLISHED", 17)
        self.assertEqual(net.classify(endpoint, {net.ip("fe80::2%5")}), "outside")

    def test_control_requires_the_helper_pid_and_connection_tuple(self):
        row = net.Endpoint("TCP", "127.0.0.1:50001", "127.0.0.1:50002", "ESTABLISHED", 42)
        child = Mock(pid=42)
        with patch.object(net, "control_connection") as connection:
            connection.return_value.__enter__.return_value = (child, 50002, 50001)
            with patch.object(net, "observe", return_value={row}) as observe:
                with redirect_stdout(io.StringIO()):
                    self.assertEqual(net.run_control(1, 0.25, Mock()), 0)
                    observe.return_value = {
                        net.Endpoint("TCP", row.local, row.remote, row.state, 43),
                        net.Endpoint("TCP", row.remote, row.local, row.state, 42),
                    }
                    self.assertEqual(net.run_control(1, 0.25, Mock()), 1)

    def test_malformed_endpoint_row_does_not_pass(self):
        with self.assertRaises(ValueError):
            list(net.parse_netstat("TCP unexpected row", {12}))


class RemovalTests(unittest.TestCase):
    def capture(self):
        return {
            "schema": removal.SCHEMA,
            "install_roots": ["install"],
            "appdata_roots": ["appdata"],
            "categories": {category: {} for category in removal.CATEGORIES},
        }

    def test_each_difference_including_audio_changes(self):
        before, after = self.capture(), self.capture()
        before["categories"]["app_volume"]["app"] = [{"volume": 0.4, "mute": False}]
        after["categories"]["app_volume"]["app"] = [{"volume": 0.6, "mute": False}]
        before["categories"]["default_audio"]["playback/console"] = {"device": "speaker"}
        after["categories"]["default_audio"]["playback/console"] = {"device": None}
        after["categories"]["app_files"]["leftover"] = {"kind": "file"}
        after["categories"]["engine_registry"]["hkcu:64/software\\ezsound"] = {"kind": "key"}
        before["categories"]["services"]["old_service"] = {"state": "Running"}
        changes = [(category, key, action) for category, key, action, *_ in removal.differences(before, after)]
        self.assertEqual(changes, [
            ("app_files", "leftover", "added"),
            ("app_volume", "app", "changed"),
            ("default_audio", "playback/console", "changed"),
            ("engine_registry", "hkcu:64/software\\ezsound", "added"),
            ("services", "old_service", "removed"),
        ])
        self.assertEqual(list(removal.differences(before, before)), [])

    def test_different_snapshot_scope_is_an_error(self):
        before, after = self.capture(), self.capture()
        after["install_roots"] = ["other"]
        with self.assertRaisesRegex(ValueError, "scope changed"):
            list(removal.differences(before, after))

    def test_session_multiset_ignores_row_order_and_path_case(self):
        sessions = [
            {"endpoint": "speakers", "session": "id", "app": "Player.EXE", "mute": True, "volume": 0.8},
            {"endpoint": "speakers", "session": "id", "app": "player.exe", "mute": False, "volume": 0.5},
        ]
        volumes = removal.app_volumes(sessions)
        self.assertEqual(volumes, removal.app_volumes(reversed(sessions)))
        self.assertEqual(list(volumes.values()), [[
            {"mute": False, "volume": 0.5}, {"mute": True, "volume": 0.8},
        ]])

    def test_hashes_files_and_records_missing_roots_without_following_symlinks(self):
        with tempfile.TemporaryDirectory() as scratch:
            root = Path(scratch) / "app"
            root.mkdir()
            binary = root / "app.exe"
            binary.write_bytes(b"one")
            link = root / "link"
            if os.name != "nt":
                link.symlink_to(Path(scratch))
            before = removal.file_inventory([root, root / "missing"])
            binary.write_bytes(b"two")
            after = removal.file_inventory([root, root / "missing"])
            self.assertNotEqual(before[str(binary).casefold()], after[str(binary).casefold()])
            if os.name != "nt":
                self.assertEqual(before[str(link).casefold()]["kind"], "reparse_point")
                self.assertEqual(len(before), 3)
            else:
                self.assertEqual(len(before), 2)


def selftest(case):
    suite = unittest.defaultTestLoader.loadTestsFromTestCase(case)
    return 0 if unittest.TextTestRunner(verbosity=2).run(suite).wasSuccessful() else 1


if __name__ == "__main__":
    unittest.main()
