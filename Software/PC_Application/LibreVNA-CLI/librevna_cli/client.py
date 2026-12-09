from __future__ import annotations

import json
import os
import re
import shutil
import socket
import subprocess
import time
from pathlib import Path
from typing import Any


_SI_RE = re.compile(
    r"^\s*([+-]?(?:\d+(?:\.\d*)?|\.\d+)(?:[eE][+-]?\d+)?)\s*([fpnumkKMGT]?)(?:Hz|hz|s|S|dBm|dB|Ohm|ohm)?\s*$"
)
_SI_FACTORS = {
    "": 1.0,
    "f": 1e-15,
    "p": 1e-12,
    "n": 1e-9,
    "u": 1e-6,
    "m": 1e-3,
    "k": 1e3,
    "K": 1e3,
    "M": 1e6,
    "G": 1e9,
    "T": 1e12,
}


def parse_si(value: str | float | int) -> float:
    """Parse a numeric value with optional RF SI prefix (e.g. '1M', '3.2GHz', '10k', '2.5n')."""
    if isinstance(value, (int, float)):
        return float(value)
    match = _SI_RE.match(str(value))
    if not match:
        raise ValueError(f"Invalid numeric/SI value: {value!r}")
    num = float(match.group(1))
    prefix = match.group(2)
    return num * _SI_FACTORS[prefix]


class LibreVNAError(RuntimeError):
    """Error returned by the LibreVNA Agent JSON-RPC server or transport."""

    def __init__(self, code: str, message: str):
        super().__init__(f"{code}: {message}")
        self.code = code
        self.message = message


def find_gui_executable() -> Path | None:
    """Locate LibreVNA-GUI.exe (prefers fork builds, falls back to installed app)."""
    env_path = os.environ.get("LIBREVNA_GUI_PATH")
    if env_path:
        p = Path(env_path)
        if p.is_file():
            return p

    repo_root = Path(__file__).resolve().parents[4]
    candidates = [
        repo_root / "dist-local" / "LibreVNA-GUI.exe",
        repo_root / "build-local" / "release" / "LibreVNA-GUI.exe",
        repo_root / "Software" / "PC_Application" / "LibreVNA-GUI" / "release" / "LibreVNA-GUI.exe",
        repo_root / "Software" / "PC_Application" / "LibreVNA-GUI" / "LibreVNA-GUI",
    ]
    local_app = os.environ.get("LOCALAPPDATA")
    if local_app:
        candidates.append(Path(local_app) / "Programs" / "LibreVNA" / "app" / "LibreVNA-GUI.exe")

    for c in candidates:
        if c.is_file():
            return c

    which = shutil.which("LibreVNA-GUI") or shutil.which("LibreVNA-GUI.exe")
    return Path(which) if which else None


class LibreVNAClient:
    """Client for LibreVNA-GUI's multi-client line-delimited JSON-RPC Agent server."""

    def __init__(
        self,
        host: str | None = None,
        port: int | None = None,
        timeout: float = 15.0,
    ) -> None:
        self.host = host or os.environ.get("LIBREVNA_AGENT_HOST", "127.0.0.1")
        self.port = int(port if port is not None else os.environ.get("LIBREVNA_AGENT_PORT", "19543"))
        self.timeout = timeout
        self._req_id = 0

    def call(self, method: str, params: dict[str, Any] | None = None) -> Any:
        self._req_id += 1
        req = {
            "id": self._req_id,
            "method": method,
            "params": params or {},
        }
        payload = (json.dumps(req, separators=(",", ":")) + "\n").encode("utf-8")

        try:
            with socket.create_connection((self.host, self.port), timeout=self.timeout) as sock:
                sock.settimeout(self.timeout)
                sock.sendall(payload)
                chunks: list[bytes] = []
                while True:
                    chunk = sock.recv(65536)
                    if not chunk:
                        break
                    chunks.append(chunk)
                    if b"\n" in chunk:
                        break
        except OSError as exc:
            raise LibreVNAError(
                "connection_failed",
                f"Could not connect to LibreVNA Agent server at {self.host}:{self.port} ({exc}). "
                "Start LibreVNA-GUI (or run `librevna start`).",
            ) from exc

        raw = b"".join(chunks).split(b"\n", 1)[0].strip()
        if not raw:
            raise LibreVNAError("empty_response", "Server closed connection without sending a response")

        resp = json.loads(raw.decode("utf-8"))
        if not resp.get("ok", False):
            err = resp.get("error") or {}
            raise LibreVNAError(err.get("code", "error"), err.get("message", "Unknown error"))
        return resp.get("result")

    def is_running(self) -> bool:
        try:
            self.call("ping")
            return True
        except LibreVNAError:
            return False

    def start(
        self,
        *,
        executable: str | Path | None = None,
        no_gui: bool = False,
        cal: str | None = None,
        setup: str | None = None,
        scpi_port: int | None = None,
        wait_seconds: float = 15.0,
    ) -> dict[str, Any]:
        if self.is_running():
            info = self.call("ping")
            return {"started": False, "already_running": True, "ping": info}

        exe = Path(executable) if executable else find_gui_executable()
        if not exe or not exe.is_file():
            raise LibreVNAError(
                "executable_not_found",
                "Could not locate LibreVNA-GUI executable. Pass --exe or set LIBREVNA_GUI_PATH.",
            )

        args = [str(exe), "--agent-port", str(self.port), "--agent-host", self.host]
        if no_gui:
            args.append("--no-gui")
        if cal:
            args.extend(["--cal", str(Path(cal).resolve())])
        if setup:
            args.extend(["--setup", str(Path(setup).resolve())])
        if scpi_port is not None:
            args.extend(["--port", str(scpi_port)])

        env = os.environ.copy()
        msys_ucrt_bin = Path("C:/msys64/ucrt64/bin")
        if os.name == "nt" and msys_ucrt_bin.is_dir():
            env["PATH"] = str(msys_ucrt_bin) + os.pathsep + env.get("PATH", "")

        popen_kwargs: dict[str, Any] = {
            "cwd": str(exe.parent),
            "env": env,
            "stdin": subprocess.DEVNULL,
            "stdout": subprocess.DEVNULL,
            "stderr": subprocess.DEVNULL,
        }
        if os.name == "nt":
            popen_kwargs["creationflags"] = (
                subprocess.DETACHED_PROCESS | subprocess.CREATE_NEW_PROCESS_GROUP
            )
        else:
            popen_kwargs["start_new_session"] = True

        proc = subprocess.Popen(args, **popen_kwargs)

        deadline = time.monotonic() + wait_seconds
        last_err: Exception | None = None
        while time.monotonic() < deadline:
            try:
                ping = self.call("ping")
                return {
                    "started": True,
                    "already_running": False,
                    "pid": proc.pid,
                    "executable": str(exe),
                    "ping": ping,
                }
            except LibreVNAError as exc:
                last_err = exc
                if proc.poll() is not None:
                    raise LibreVNAError(
                        "start_failed",
                        f"LibreVNA-GUI exited immediately with code {proc.returncode}",
                    ) from exc
                time.sleep(0.15)

        raise LibreVNAError(
            "start_timeout",
            f"Timed out waiting {wait_seconds}s for LibreVNA Agent server at {self.host}:{self.port}: {last_err}",
        )
