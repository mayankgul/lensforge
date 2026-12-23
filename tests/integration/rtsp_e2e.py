import re
import signal
import subprocess
import sys
import tempfile
import time
from pathlib import Path


def require(condition, message):
    if not condition:
        raise RuntimeError(message)


class ManagedProcess:
    def __init__(self, name, command, directory):
        self.name = name
        self.path = directory / f"{name}.log"

        with self.path.open("wb") as log:
            self.process = subprocess.Popen(
                command, stdout=log, stderr=subprocess.STDOUT
            )

    def output(self):
        return self.path.read_text(encoding="utf-8", errors="replace")

    def running(self):
        return self.process.poll() is None

    def wait_for(self, predicate, timeout):
        deadline = time.monotonic() + timeout

        while time.monotonic() < deadline:
            result = predicate(self.output())

            if result is not None:
                return result

            require(self.running(), f"{self.name} exited unexpectedly")

            time.sleep(0.05)

        raise RuntimeError(f"Timed out waiting for {self.name}")

    def finish(self, expected, timeout):
        code = self.process.wait(timeout=timeout)

        require(code == expected, f"{self.name}: exit {code}, expected {expected}")

    def cleanup(self):
        if not self.running():
            return

        self.process.terminate()

        try:
            self.process.wait(timeout=3)
        except subprocess.TimeoutExpired:
            self.process.kill()
            self.process.wait(timeout=3)


def frame_count(log):
    counts = re.findall(r"^DECODED_FRAMES=(\d+)\n", log, re.MULTILINE)

    return max(map(int, counts), default=0)


class Harness:
    def __init__(self, server, client, directory):
        self.server = server
        self.client = client
        self.directory = directory
        self.processes = []

    def launch(self, name, command):
        process = ManagedProcess(name, command, self.directory)

        self.processes.append(process)
        return process

    def config_cli(self):
        path = self.directory / "camera settings.toml"

        path.write_text(
            "schema_version = 1\n"
            "[encoder]\n"
            "width = 640\n"
            "height = 480\n"
            "target_bitrate = 1000000\n"
            "[rtsp]\n"
            "port = 9554\n",
            encoding="utf-8",
        )

        def invoke(name, arguments, expected=0):
            process = self.launch(name, [self.server, *arguments])
            process.finish(expected, 10)

            output = process.output()
            require(
                "Starting LensForge" not in output,
                f"{name}: unexpectedly started the camera",
            )

            return output

        def check_port(output, port):
            require(
                re.search(rf"^port\s*=\s*{port}\s*$", output, re.MULTILINE) is not None,
                f"Expected serialized port {port}",
            )

        help_output = invoke("help", ["--help"])
        require("--config" in help_output, "Help does not describe --config")

        defaults = invoke("dump_defaults", ["--dump-config"])
        check_port(defaults, 8554)

        loaded = invoke("dump_file", ["--config", str(path), "--dump-config"])
        check_port(loaded, 9554)

        require(
            re.search(r"^width\s*=\s*640\s*$", loaded, re.MULTILINE) is not None,
            "File resolution was not loaded",
        )

        first = invoke(
            "override_first", ["--port", "0", "--config", str(path), "--dump-config"]
        )

        second = invoke(
            "override_last", ["--config", str(path), "--port", "0", "--dump-config"]
        )

        check_port(first, 0)
        check_port(second, 0)

        require(first == second, "Argument order changed effective configuration")

        checked = invoke("check_valid", ["--config", str(path), "--check-config"])
        require(
            "Configuration is valid" in checked,
            "Configuration validation message missing",
        )

        # verify that dumped config is reusable
        dumped_path = self.directory / "effective.toml"
        dumped_path.write_text(first, encoding="utf-8")

        invoke("check_dumped", ["--config", str(dumped_path), "--check-config"])

        malformed = self.directory / "malformed.toml"
        malformed.write_text("schema_version = [\n", encoding="utf-8")

        missing = self.directory / "missing.toml"

        invalid_cases = {
            "missing_file": ["--config", str(missing), "--check-config"],
            "malformed_file": ["--config", str(malformed), "--check-config"],
            "invalid_port": ["--port", "65536", "--dump-config"],
            "duplicate_port": ["--port", "0", "--port", "9554"],
            "conflicting_modes": ["--check-config", "--dump-config"],
            "missing_value": ["--config"],
            "unknown_option": ["--unknown"],
        }

        for name, arguments in invalid_cases.items():
            output = invoke(name, arguments, expected=1)

            require("error:" in output.lower(), f"{name}: missing error diagnostic")

        print("Configuration CLI verification successful", flush=True)

    def start_server(self, name="server", port=0, extra_args=()):
        process = self.launch(name, [self.server, *extra_args, "--port", str(port)])

        match = process.wait_for(
            lambda log: re.search(
                r"^Stream: rtsp://127\.0\.0\.1:(\d+)/live\n", log, re.MULTILINE
            ),
            15,
        )

        actual_port = int(match.group(1))

        require(0 < actual_port <= 65535, "Invalid bound port")
        require(port == 0 or actual_port == port, "Wrong bound port")
        require(process.running(), "Server exited after startup")

        print(f"{name} listening on {actual_port}", flush=True)

        return process, actual_port

    def start_client(self, name, port, frames, width=1280, height=720):
        return self.launch(
            name, [self.client, str(port), str(frames), str(width), str(height)]
        )

    def wait_for_frames(self, client, minimum):
        client.wait_for(lambda log: True if frame_count(log) >= minimum else None, 15)

    def verify_client(self, client, target):
        client.finish(0, 35)

        require(
            frame_count(client.output()) == target,
            f"{client.name}: incorrect decoded frame count",
        )

        print(f"{client.name}: decoded {target} frames", flush=True)

    def config_playback(self):
        path = self.directory / "camera.toml"

        path.write_text(
            "schema_version = 1\n"
            "[encoder]\n"
            'codec = "h264"\n'
            "width = 640\n"
            "height = 480\n"
            "fps_numerator = 30\n"
            "fps_denominator = 1\n"
            "target_bitrate = 1000000\n"
            "[rtsp]\n"
            "port = 9554\n",
            encoding="utf-8",
        )

        server, port = self.start_server(
            name="configured_server", port=0, extra_args=("--config", str(path))
        )

        client = self.start_client("configured_client", port, 90, width=640, height=480)
        self.verify_client(client, 90)

        require("640x480" in client.output(), "Configured resolution was not verified")

        self.stop_server(server)

    def stop_server(self, server, sig=signal.SIGTERM):
        require(server.running(), "Server exited before shutdown")

        server.process.send_signal(sig)
        server.finish(0, 12)

        require(
            "LensForge stopped" in server.output(), "Missing clean shutdown message"
        )

    # ==============================================
    # Scenario 1: Playback and reconnect
    # ==============================================

    def playback_reconnect(self):
        server, port = self.start_server()

        first = self.start_client("client_first", port, 60)
        self.verify_client(first, 60)
        require(server.running(), "Server exited after disconnect")

        second = self.start_client("client_reconnect", port, 60)
        self.verify_client(second, 60)

        self.stop_server(server)

    # ==============================================
    # Scenario 2: Concurrent clients
    # ==============================================

    def multiple_clients(self):
        server, port = self.start_server()

        first = self.start_client("client_long", port, 300)
        self.wait_for_frames(first, 1)
        require(first.running(), "First client exited too early")

        second = self.start_client("client_short", port, 30)
        self.verify_client(second, 30)
        require(first.running(), "First client did not survive overlap")

        before = frame_count(first.output())
        self.wait_for_frames(first, before + 1)
        self.verify_client(first, 300)
        self.stop_server(server)

    # ==============================================
    # Scenario 3: Shutdown and restart
    # ==============================================

    def shutdown_restart(self):
        server, port = self.start_server()

        duplicate = self.launch("duplicate", [self.server, "--port", str(port)])
        duplicate.finish(1, 15)

        require(
            "Failed to bind RTSP server to port" in duplicate.output(),
            "Duplicate instance failed for an unexpected reason",
        )

        active = self.start_client("client_active", port, 10000)
        self.wait_for_frames(active, 1)

        require(active.running(), "Client exited before server shutdown")

        self.stop_server(server, signal.SIGTERM)

        # interrupted client must not report success
        active.finish(1, 15)

        restarted, actual_port = self.start_server("restarted", port)
        client = self.start_client("client_after_restart", actual_port, 60)

        self.verify_client(client, 60)
        self.stop_server(restarted, signal.SIGINT)

    def cleanup(self):
        for process in reversed(self.processes):
            process.cleanup()

    def print_logs(self):
        for process in self.processes:
            print(f"\n--- {process.name} ---", flush=True)
            print(process.output(), flush=True)


def interrupted(signum, _frame):
    raise KeyboardInterrupt(f"Received signal {signum}")


def main():
    require(len(sys.argv) == 4, "Usage: rtsp_e2e.py SERVER CLIENT SCENARIO")

    server, client, scenario = sys.argv[1:]
    require(
        scenario
        in {
            "playback_reconnect",
            "multiple_clients",
            "shutdown_restart",
            "config_cli",
            "config_playback",
        },
        "Unknown scenario",
    )

    signal.signal(signal.SIGTERM, interrupted)

    with tempfile.TemporaryDirectory(prefix="lensforge-rtsp-") as directory:
        harness = Harness(server, client, Path(directory))

        try:
            getattr(harness, scenario)()
        except BaseException:
            harness.cleanup()
            harness.print_logs()
            raise
        finally:
            harness.cleanup()

    print(f"PASS: {scenario}", flush=True)


if __name__ == "__main__":
    main()
