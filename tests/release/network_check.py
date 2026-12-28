"""Observe Windows TCP and UDP endpoints owned by EZ Sound and its children."""
import argparse
from contextlib import contextmanager
import ctypes as C
from ctypes import wintypes as W
from dataclasses import dataclass
import ipaddress
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time

from measure_speed import api, launch, positive, powershell, stop, stop_app


class ProcessEntry(C.Structure):
    _fields_ = [
        ("size", W.DWORD), ("usage", W.DWORD), ("pid", W.DWORD),
        ("heap", C.c_size_t), ("module", W.DWORD), ("threads", W.DWORD),
        ("parent", W.DWORD), ("priority", W.LONG), ("flags", W.DWORD),
        ("executable", W.WCHAR * 260),
    ]


class ProcessTree:
    def __init__(self):
        kernel = C.WinDLL("kernel32", use_last_error=True)
        self.snapshot = api(kernel, "CreateToolhelp32Snapshot", W.HANDLE, W.DWORD, W.DWORD)
        self.first = api(kernel, "Process32FirstW", W.BOOL, W.HANDLE, C.POINTER(ProcessEntry))
        self.next = api(kernel, "Process32NextW", W.BOOL, W.HANDLE, C.POINTER(ProcessEntry))
        self.close = api(kernel, "CloseHandle", W.BOOL, W.HANDLE)

    def read(self):
        handle = self.snapshot(2, 0)  # TH32CS_SNAPPROCESS
        if handle == C.c_void_p(-1).value:
            raise C.WinError(C.get_last_error())
        parents = {}
        try:
            entry = ProcessEntry(size=C.sizeof(ProcessEntry))
            if not self.first(handle, C.byref(entry)):
                raise C.WinError(C.get_last_error())
            while True:
                parents[entry.pid] = entry.parent
                if not self.next(handle, C.byref(entry)):
                    if C.get_last_error() != 18:  # ERROR_NO_MORE_FILES
                        raise C.WinError(C.get_last_error())
                    return parents
        finally:
            self.close(handle)


def descendants(parents, known):
    live = set(parents).intersection(known)
    previous = None
    while live != previous:
        previous = live
        live = live.union(pid for pid, parent in parents.items() if parent in live)
    return live


def ip(value):
    address = ipaddress.ip_address(value)
    return getattr(address, "ipv4_mapped", None) or address


def split_endpoint(text):
    host, port = text.rsplit(":", 1)
    number = None if port == "*" else int(port)
    return (None if host == "*" else ip(host.strip("[]"))), number


@dataclass(frozen=True, order=True)
class Endpoint:
    protocol: str
    local: str
    remote: str
    state: str
    pid: int


def parse_netstat(output, pids):
    for line in output.splitlines():
        fields = line.split()
        if not fields or fields[0] not in ("TCP", "UDP"):
            continue
        protocol = fields[0]
        if len(fields) != (5 if protocol == "TCP" else 4):
            raise ValueError(f"Unexpected {protocol} row from netstat")
        pid = int(fields[-1])
        if pid in pids:
            yield Endpoint(protocol, fields[1], fields[2],
                           fields[3] if protocol == "TCP" else "", pid)


def classify(endpoint, local_ips):
    local_host, local_port = split_endpoint(endpoint.local)
    remote_host, remote_port = split_endpoint(endpoint.remote)
    if local_host is None or not local_port:
        raise ValueError("Expected a bound local endpoint")
    if endpoint.protocol == "UDP":
        return "udp_unknown"
    if remote_host is None or (remote_host.is_unspecified and remote_port == 0):
        # A zero remote address and port are the listener marker even on localized Windows.
        if endpoint.state.upper() in {"BOUND", "CLOSED"}:
            return "local"
        return "listener"
    if remote_host.is_loopback or remote_host in local_ips:
        return "local"
    return "outside"


def observe(process, seconds, interval, tree, ready=None):
    pids = {process.pid}
    seen = set()
    deadline = time.monotonic() + seconds
    while True:
        if process.poll() is not None:
            raise RuntimeError(f"Observed process exited early ({process.returncode})")
        before = descendants(tree.read(), pids)
        result = subprocess.run(
            ["netstat.exe", "-ano"], capture_output=True, check=True,
            text=True, errors="replace", timeout=15,
        )
        if not result.stdout.strip():
            raise RuntimeError("netstat returned no output")
        pids = descendants(tree.read(), before)
        if process.pid not in pids or process.poll() is not None:
            raise RuntimeError("Lost the observed root process")
        seen.update(parse_netstat(result.stdout, before | pids))
        if ready is not None and ready(seen):
            return seen
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            return seen
        time.sleep(min(remaining, interval))


def report(seen, local_ips):
    findings = {key: [] for key in ("listener", "udp_unknown", "outside")}
    for endpoint in sorted(seen):
        category = classify(endpoint, local_ips)
        if category in findings:
            findings[category].append(endpoint)
    for category, endpoints in findings.items():
        for endpoint in endpoints:
            print(f"{category} PID={endpoint.pid} {endpoint.protocol} "
                  f"{endpoint.local} -> {endpoint.remote} {endpoint.state}".rstrip())
    if not findings["listener"]:
        print("No TCP listeners observed.")
    if findings["outside"]:
        print("FAIL: observed a TCP peer outside this PC.")
        return 1
    if findings["udp_unknown"]:
        print("INCONCLUSIVE: netstat does not expose UDP peer addresses.")
        return 2
    print("PASS: no address outside this PC observed in sampled endpoints.")
    return 0


@contextmanager
def control_connection():
    with socket.socket() as server:
        server.bind(("127.0.0.1", 0))
        server.listen(1)
        server.settimeout(10)
        port = server.getsockname()[1]
        code = (
            "import socket, sys\n"
            "with socket.create_connection(('127.0.0.1', int(sys.argv[1])), timeout=10):\n"
            "    sys.stdin.buffer.read(1)\n"
        )
        with subprocess.Popen([sys.executable, "-c", code, str(port)], stdin=subprocess.PIPE) as child:
            try:
                connection, peer = server.accept()
                with connection:
                    yield child, port, peer[1]
            finally:
                child.stdin.close()
                try:
                    child.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    stop(child)


def run_control(seconds, interval, tree):
    with control_connection() as (child, port, source_port):
        def found(seen):
            return any(
                row.pid == child.pid and row.protocol == "TCP"
                and split_endpoint(row.local) == (ip("127.0.0.1"), source_port)
                and split_endpoint(row.remote) == (ip("127.0.0.1"), port)
                for row in seen
            )

        seen = observe(child, seconds, interval, tree, ready=found)
        if found(seen):
            print(f"PASS control: helper PID {child.pid} TCP 127.0.0.1:{source_port} "
                  f"-> 127.0.0.1:{port} observed.")
            return 0
        print("FAIL control: helper TCP connection missing from capture.")
        return 1


def local_addresses():
    addresses = powershell(
        """ConvertTo-Json -Compress -InputObject @(Get-NetIPAddress | ForEach-Object {
            $address = [ipaddress]$_.IPAddress
            if ($address.IsIPv6LinkLocal -and !$address.ScopeId) {
                $address.ScopeId = $_.InterfaceIndex
            }
            $address.ToString()
        })"""
    )
    if not isinstance(addresses, list) or not addresses:
        raise ValueError("Windows did not report any local IP addresses")
    return {ip(address) for address in addresses}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--selftest", action="store_true")
    mode.add_argument("--control", action="store_true")
    mode.add_argument("--exe", type=Path)
    parser.add_argument("--seconds", type=positive, default=30)
    parser.add_argument("--interval", type=positive, default=0.25)
    options = parser.parse_args()
    if options.selftest:
        from test_release import NetworkTests, selftest
        return selftest(NetworkTests)
    if os.name != "nt":
        parser.error("endpoint capture requires Windows")
    tree = ProcessTree()
    if options.control:
        return run_control(options.seconds, options.interval, tree)
    local_ips = local_addresses()
    with tempfile.TemporaryDirectory(prefix="ezsound-network-") as scratch:
        process = launch(options.exe, scratch)
        try:
            seen = observe(process, options.seconds, options.interval, tree)
            if local_ips != local_addresses():
                print("INCONCLUSIVE: the PC's IP addresses changed during capture.")
                return 2
            return report(seen, local_ips)
        finally:
            stop_app(process, options.exe, scratch)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except (OSError, RuntimeError, ValueError, subprocess.SubprocessError) as error:
        print(f"ERROR: {error}", file=sys.stderr)
        sys.exit(2)
