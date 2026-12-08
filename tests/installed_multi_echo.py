"""Exercise the installed pure-C programs over the public DHT, without a LAN discovery shortcut."""
import argparse
import os
from pathlib import Path
import queue
import secrets
import subprocess
import tempfile
import threading
import time


class Child:
    def __init__(self, arguments, env, cwd):
        self.process = subprocess.Popen(
            arguments, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.DEVNULL,
            text=True, env=env, cwd=cwd, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        self.output = queue.Queue()
        self.reader = threading.Thread(target=self.read, daemon=True)
        self.reader.start()

    def read(self):
        for line in self.process.stdout:
            self.output.put(line.strip())
        self.output.put(None)

    def expect(self, expected, timeout):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            try:
                value = self.output.get(timeout=max(0.01, deadline - time.monotonic()))
            except queue.Empty:
                break
            if value == expected:
                return
            if value is None or value.startswith("binary_echo=failed"):
                raise RuntimeError(f"child ended before {expected}: {value}")
        raise TimeoutError(expected)

    def command(self, command):
        self.process.stdin.write(command + "\n")
        self.process.stdin.flush()

    def stop(self):
        if self.process.poll() is None:
            self.process.terminate()
        self.process.wait(timeout=10)
        self.reader.join(timeout=5)
        self.process.stdin.close()
        self.process.stdout.close()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--prefix", required=True, type=Path)
    parser.add_argument("--executables", required=True, type=Path)
    parser.add_argument("--port", type=int, default=46189)
    args = parser.parse_args()
    binaries = args.executables.resolve()
    env = os.environ.copy()
    env.update(PATH=str(args.prefix.resolve() / "bin") + os.pathsep + env["PATH"],
               RCP2P_PAIRING_SECRET=secrets.token_hex(24), RCP2P_PASSWORD=secrets.token_hex(24),
               RCP2P_ECHO_INTERACTIVE="1")
    env.pop("RCP2P_UPNP", None)
    service = "echo-" + secrets.token_hex(12)
    children = []
    with tempfile.TemporaryDirectory() as directory:
        private = str(Path(directory) / "private")
        public = str(Path(directory) / "public")
        subprocess.run([binaries / "service_identity.exe", private, public], env=env, cwd=directory, check=True)

        def start(program, *arguments):
            child = Child([binaries / (program + ".exe"), service, *arguments], env, directory)
            children.append(child)
            return child

        try:
            server = start("multi_echo_server", private, str(args.port))
            server.expect("SDK_SERVER_READY", 20)
            a = start("multi_echo_client", public, "A")
            b = start("multi_echo_client", public, "B")
            for client in (a, b):
                client.expect("selected_path=direct", 205)
                client.expect(f"server_candidate_port={args.port}", 10)
                client.expect("echo_round=1", 10)
            print("simultaneous_direct_echo=passed", flush=True)
            a.command("quit")
            if a.process.wait(timeout=10) != 0:
                raise RuntimeError("client A close")
            b.command("next")
            b.expect("echo_round=2", 10)
            again = start("multi_echo_client", public, "A-reconnected")
            again.expect("selected_path=direct", 205)
            again.expect(f"server_candidate_port={args.port}", 10)
            again.expect("echo_round=1", 10)
            for client in (again, b):
                client.command("quit")
                if client.process.wait(timeout=10) != 0:
                    raise RuntimeError("client close")
            print("disconnect_isolation=passed reconnect=passed topology=same-machine-public-dht")
        finally:
            for child in reversed(children):
                child.stop()


if __name__ == "__main__":
    main()
