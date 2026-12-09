from __future__ import annotations

import argparse
import json
import sys
import time
from pathlib import Path
from typing import Any

from .client import LibreVNAClient, LibreVNAError, parse_si


def _parse_json_arg(raw: str | None, file_path: str | None = None) -> Any:
    if file_path:
        return json.loads(Path(file_path).read_text(encoding="utf-8-sig"))
    if raw is None:
        return {}
    return json.loads(raw)


def _parse_scalar(raw: str) -> Any:
    lower = raw.lower()
    if lower == "true":
        return True
    if lower == "false":
        return False
    if lower == "null":
        return None
    try:
        return int(raw)
    except ValueError:
        pass
    try:
        return float(raw)
    except ValueError:
        pass
    try:
        return json.loads(raw)
    except json.JSONDecodeError:
        return raw


def _with_mode(args: argparse.Namespace, params: dict[str, Any]) -> dict[str, Any]:
    if getattr(args, "mode", None) is not None:
        params["mode"] = args.mode
    return params


def _emit(data: Any, compact: bool) -> None:
    if compact:
        print(json.dumps(data, separators=(",", ":")))
    else:
        print(json.dumps(data, indent=2))


def _build_parser() -> argparse.ArgumentParser:
    p = argparse.ArgumentParser(
        prog="librevna",
        description="Agent-friendly CLI for reading and controlling LibreVNA-GUI.",
    )
    p.add_argument("--host", default=None, help="Agent server host (default: 127.0.0.1)")
    p.add_argument("--port", type=int, default=None, help="Agent server port (default: 19543)")
    p.add_argument("--timeout", type=float, default=15.0, help="RPC timeout in seconds")
    p.add_argument("--mode", default=None, help="Target mode (name, index, or VNA/SA/SG)")
    p.add_argument("--compact", action="store_true", help="Emit single-line JSON output")

    sub = p.add_subparsers(dest="cmd", required=True)

    # ping / status / info / methods / quit
    sub.add_parser("ping", help="Check if LibreVNA Agent server is reachable")
    sub.add_parser("status", aliases=["info"], help="Full LibreVNA status summary")
    sub.add_parser("methods", help="List all supported JSON-RPC methods")
    sub.add_parser("quit", help="Gracefully close LibreVNA-GUI")

    # start
    sp = sub.add_parser("start", help="Launch LibreVNA-GUI and wait for its Agent server")
    sp.add_argument("--exe", default=None, help="Path to LibreVNA-GUI executable")
    sp.add_argument("--no-gui", action="store_true", help="Start headless without showing a window")
    sp.add_argument("--cal", default=None, help="Calibration file to load on startup")
    sp.add_argument("--setup", default=None, help="Setup file to load on startup")
    sp.add_argument("--scpi-port", type=int, default=None, help="Optional SCPI TCP port override")
    sp.add_argument("--wait", type=float, default=15.0, help="Seconds to wait for startup")

    # rpc
    sp = sub.add_parser("rpc", help="Call any raw JSON-RPC method")
    sp.add_argument("method", help="RPC method name")
    sp.add_argument("--params", default=None, help="JSON object string")
    sp.add_argument("--params-file", default=None, help="Path to JSON object file")

    # scpi
    sp = sub.add_parser("scpi", help="Execute one or more SCPI commands")
    sp.add_argument("commands", nargs="+", help="SCPI command(s) to run")
    sub.add_parser("scpi-list", help="List all registered SCPI commands")

    # screenshot
    sp = sub.add_parser("screenshot", help="Capture window, all graphs, or one graph to PNG/SVG")
    sp.add_argument("--target", default="window", help="'window', 'graphs', or 'graph:<index>'")
    sp.add_argument("--format", dest="fmt", default=None, choices=["png", "svg"], help="Image format")
    sp.add_argument("--out", default=None, help="Destination file path")
    sp.add_argument("--width", type=int, default=None, help="Optional render width in pixels")
    sp.add_argument("--height", type=int, default=None, help="Optional render height in pixels")
    sp.add_argument("--base64", action="store_true", help="Include base64 image bytes in JSON output")

    # logs
    sp = sub.add_parser("logs", help="Read Device Log, Qt app log, and SCPI log entries")
    sp.add_argument("--source", default="all", choices=["all", "device", "app", "scpi"])
    sp.add_argument("--since", type=int, default=0, help="Return entries with seq > SINCE")
    sp.add_argument("--limit", type=int, default=200, help="Maximum number of entries to return")
    sp.add_argument("--level", default="", help="Filter by level (debug/info/warning/error/critical)")
    sp.add_argument("--contains", default="", help="Case-insensitive substring filter")
    sp.add_argument("--follow", action="store_true", help="Continuously stream new log entries as NDJSON")
    sp.add_argument("--interval", type=float, default=0.5, help="Poll interval for --follow")

    sp = sub.add_parser("logs-clear", help="Clear buffered logs")
    sp.add_argument("--source", default="all", choices=["all", "device", "app", "scpi"])

    # state
    state_p = sub.add_parser("state", help="Read, write, save, load, or reset full GUI setup state")
    state_sub = state_p.add_subparsers(dest="subcmd", required=True)
    sp = state_sub.add_parser("get", help="Get full setup JSON")
    sp.add_argument("--include-trace-data", action="store_true")
    sp.add_argument("--out", default=None, help="Write setup JSON to file")
    sp = state_sub.add_parser("set", help="Apply setup JSON from file or string")
    sp.add_argument("--file", dest="file_path", default=None)
    sp.add_argument("--json", dest="raw_json", default=None)
    sp = state_sub.add_parser("save", help="Save .setup file")
    sp.add_argument("path")
    sp = state_sub.add_parser("load", help="Load .setup file")
    sp.add_argument("path")
    state_sub.add_parser("reset", help="Reset GUI state to defaults")

    # device
    dev_p = sub.add_parser("device", help="List, connect, or disconnect VNA hardware")
    dev_sub = dev_p.add_subparsers(dest="subcmd", required=True)
    dev_sub.add_parser("list")
    sp = dev_sub.add_parser("connect")
    sp.add_argument("serial", nargs="?", default=None)
    dev_sub.add_parser("disconnect")

    # mode
    mode_p = sub.add_parser("mode", help="List, switch, or preset GUI modes (VNA/SA/SG)")
    mode_sub = mode_p.add_subparsers(dest="subcmd", required=True)
    mode_sub.add_parser("list")
    sp = mode_sub.add_parser("activate")
    sp.add_argument("target", help="Mode name, index, or VNA/SA/SG")
    mode_sub.add_parser("preset")

    # prefs
    prefs_p = sub.add_parser("prefs", help="Read or write LibreVNA preferences")
    prefs_sub = prefs_p.add_subparsers(dest="subcmd", required=True)
    sp = prefs_sub.add_parser("get")
    sp.add_argument("key", nargs="?", default=None)
    sp = prefs_sub.add_parser("set")
    sp.add_argument("key")
    sp.add_argument("value")
    sp.add_argument("--no-apply", action="store_true")

    # vna
    vna_p = sub.add_parser("vna", help="Read or configure VNA sweep and acquisition settings")
    vna_sub = vna_p.add_subparsers(dest="subcmd", required=True)
    vna_sub.add_parser("get")
    sp = vna_sub.add_parser("set")
    sp.add_argument("--sweep-type", choices=["Frequency", "Power"], default=None)
    sp.add_argument("--start", default=None, help="Start frequency (SI allowed, e.g. 1M)")
    sp.add_argument("--stop", default=None, help="Stop frequency (SI allowed, e.g. 3G)")
    sp.add_argument("--center", default=None, help="Center frequency")
    sp.add_argument("--span", default=None, help="Frequency span")
    sp.add_argument("--points", type=int, default=None)
    sp.add_argument("--ifbw", default=None, help="IF bandwidth (SI allowed, e.g. 1k)")
    sp.add_argument("--power", type=float, default=None, help="Excitation level in dBm")
    sp.add_argument("--power-start", type=float, default=None)
    sp.add_argument("--power-stop", type=float, default=None)
    sp.add_argument("--power-freq", default=None)
    sp.add_argument("--avg", type=int, default=None, help="Averaging count")
    sp.add_argument("--dwell", default=None, help="Dwell time in seconds (SI allowed)")
    sp.add_argument("--log", dest="log_sweep", action="store_true", default=None)
    sp.add_argument("--linear", dest="log_sweep", action="store_false")
    sp.add_argument("--single", dest="single", action="store_true", default=None)
    sp.add_argument("--continuous", dest="single", action="store_false")
    sp.add_argument("--run", dest="running", action="store_true", default=None)
    sp.add_argument("--stop-sweep", dest="running", action="store_false")
    sp.add_argument("--full-span", action="store_true")
    sp.add_argument("--zero-span", action="store_true")
    sp.add_argument("--match-cal", action="store_true")
    sp = vna_sub.add_parser("wait", help="Wait until the current VNA sweep/averaging finishes")
    sp.add_argument("--timeout", dest="wait_timeout", type=float, default=30.0)
    sp.add_argument("--interval", type=float, default=0.1)

    # trace
    tr_p = sub.add_parser("trace", help="List, read, create, update, import, or export traces")
    tr_sub = tr_p.add_subparsers(dest="subcmd", required=True)
    tr_sub.add_parser("list")
    sp = tr_sub.add_parser("get")
    sp.add_argument("trace", help="Trace name or integer index")
    sp.add_argument("--include-data", action="store_true")
    sp.add_argument("--step-response", action="store_true")
    sp.add_argument("--max-points", type=int, default=0)
    sp = tr_sub.add_parser("data")
    sp.add_argument("trace", help="Trace name or integer index")
    sp.add_argument("--start", default=None)
    sp.add_argument("--stop", default=None)
    sp.add_argument("--step-response", action="store_true")
    sp.add_argument("--max-points", type=int, default=0)
    sp = tr_sub.add_parser("create")
    sp.add_argument("name")
    sp.add_argument("--source", choices=["live", "math"], default="live")
    sp.add_argument("--param", default="S11")
    sp.add_argument("--live-type", default="Overwrite", choices=["Overwrite", "MaxHold", "MinHold"])
    sp.add_argument("--color", default=None)
    sp.add_argument("--vf", type=float, default=None, help="Velocity factor")
    sp.add_argument("--z0", type=float, default=None, help="Reference impedance")
    sp.add_argument("--formula", default=None, help="Formula for math trace")
    sp.add_argument("--sources", default=None, help="JSON array of {trace, variable} for math trace")
    sp = tr_sub.add_parser("update")
    sp.add_argument("trace")
    sp.add_argument("--new-name", default=None)
    sp.add_argument("--color", default=None)
    sp.add_argument("--visible", dest="visible", action="store_true", default=None)
    sp.add_argument("--hidden", dest="visible", action="store_false")
    sp.add_argument("--pause", dest="paused", action="store_true", default=None)
    sp.add_argument("--resume", dest="paused", action="store_false")
    sp.add_argument("--vf", type=float, default=None)
    sp.add_argument("--z0", type=float, default=None)
    sp.add_argument("--math-on", dest="math_enabled", action="store_true", default=None)
    sp.add_argument("--math-off", dest="math_enabled", action="store_false")
    sp.add_argument("--deembed-on", dest="deembedding_active", action="store_true", default=None)
    sp.add_argument("--deembed-off", dest="deembedding_active", action="store_false")
    sp.add_argument("--param", default=None)
    sp.add_argument("--live-type", default=None)
    sp.add_argument("--formula", default=None)
    sp = tr_sub.add_parser("delete")
    sp.add_argument("trace")
    sp = tr_sub.add_parser("import")
    sp.add_argument("path", help="Touchstone (.s1p/.s2p) or CSV file")
    sp.add_argument("--prefix", default=None)
    sp.add_argument("--no-graphs", action="store_true")
    sp.add_argument("--apply-cal", action="store_true")
    sp.add_argument("--apply-deembed", action="store_true")
    sp = tr_sub.add_parser("export")
    sp.add_argument("--out", default=None, help="Output file path")
    sp.add_argument("--format", dest="fmt", choices=["touchstone", "csv"], default="touchstone")
    sp.add_argument("--traces", nargs="+", required=True, help="Trace names to export")
    sp.add_argument("--scale", choices=["Hz", "kHz", "MHz", "GHz"], default="GHz")
    sp.add_argument("--ts-format", choices=["RI", "MA", "DB"], default="RI")

    # math
    m_p = sub.add_parser("math", help="Manage trace math operations (TDR, DFT, TimeGate, MedianFilter, Expression)")
    m_sub = m_p.add_subparsers(dest="subcmd", required=True)
    sp = m_sub.add_parser("list")
    sp.add_argument("trace")
    sp = m_sub.add_parser("add")
    sp.add_argument("trace")
    sp.add_argument("type", help="TDR, DFT, TimeGate, MedianFilter, Expression, or TimeDomainGating")
    sp.add_argument("--settings", default=None, help="JSON object of operation settings")
    sp = m_sub.add_parser("update")
    sp.add_argument("trace")
    sp.add_argument("index", type=int)
    sp.add_argument("--enable", dest="enabled", action="store_true", default=None)
    sp.add_argument("--disable", dest="enabled", action="store_false")
    sp.add_argument("--settings", default=None, help="JSON object of settings to merge")
    sp = m_sub.add_parser("remove")
    sp.add_argument("trace")
    sp.add_argument("index", type=int)
    sp = m_sub.add_parser("swap")
    sp.add_argument("trace")
    sp.add_argument("index", type=int)

    # marker
    mk_p = sub.add_parser("marker", help="Create, move, read, and delete markers")
    mk_sub = mk_p.add_subparsers(dest="subcmd", required=True)
    mk_sub.add_parser("list")
    sp = mk_sub.add_parser("create")
    sp.add_argument("--trace", default=None, help="Trace name")
    sp.add_argument("--pos", default=None, help="Marker position (SI allowed, e.g. 185M)")
    sp.add_argument("--type", default=None, help="Manual, Maximum, Minimum, Delta, Bandpass, Lowpass, Highpass, PeakTable, ...")
    sp.add_argument("--number", type=int, default=None)
    sp.add_argument("--restrict", action="store_true", default=None)
    sp.add_argument("--min", dest="min_pos", default=None)
    sp.add_argument("--max", dest="max_pos", default=None)
    sp.add_argument("--setting", default=None, help="Type-specific setting (cutoff dB, peak threshold, offset)")
    sp.add_argument("--group", type=int, default=None)
    sp.add_argument("--delta", type=int, default=None, help="Reference marker number for Delta marker")
    sp = mk_sub.add_parser("update")
    sp.add_argument("number", type=int, help="Marker number")
    sp.add_argument("--trace", default=None)
    sp.add_argument("--pos", default=None)
    sp.add_argument("--type", default=None)
    sp.add_argument("--visible", dest="visible", action="store_true", default=None)
    sp.add_argument("--hidden", dest="visible", action="store_false")
    sp.add_argument("--restrict", dest="restrict", action="store_true", default=None)
    sp.add_argument("--no-restrict", dest="restrict", action="store_false")
    sp.add_argument("--min", dest="min_pos", default=None)
    sp.add_argument("--max", dest="max_pos", default=None)
    sp.add_argument("--setting", default=None)
    sp.add_argument("--group", type=int, default=None)
    sp.add_argument("--delta", type=int, default=None)
    sp = mk_sub.add_parser("delete")
    sp.add_argument("number", type=int)
    mk_sub.add_parser("clear")

    # graph
    g_p = sub.add_parser("graph", help="Inspect and configure graphs and tile layout")
    g_sub = g_p.add_subparsers(dest="subcmd", required=True)
    g_sub.add_parser("list")
    sp = g_sub.add_parser("get")
    sp.add_argument("index", type=int)
    sp = g_sub.add_parser("set")
    sp.add_argument("index", type=int)
    sp.add_argument("--settings", default=None, help="JSON object")
    sp.add_argument("--file", dest="file_path", default=None)
    sp = g_sub.add_parser("set-trace")
    sp.add_argument("index", type=int)
    sp.add_argument("trace")
    sp.add_argument("state", choices=["on", "off"])
    g_sub.add_parser("layout-get")
    sp = g_sub.add_parser("layout-set")
    sp.add_argument("--json", dest="raw_json", default=None)
    sp.add_argument("--file", dest="file_path", default=None)

    # cal
    c_p = sub.add_parser("cal", help="Inspect and control VNA calibration")
    c_sub = c_p.add_subparsers(dest="subcmd", required=True)
    c_sub.add_parser("status")
    sp = c_sub.add_parser("load")
    sp.add_argument("path")
    sp.add_argument("--match-span", action="store_true")
    sp = c_sub.add_parser("save")
    sp.add_argument("path")
    sp = c_sub.add_parser("activate")
    sp.add_argument("type", help="Short cal type, e.g. OSL_1, SOLT_12")
    c_sub.add_parser("deactivate")
    c_sub.add_parser("reset")
    c_sub.add_parser("match-span")
    sp = c_sub.add_parser("import-error-terms")
    sp.add_argument("--add-to-graphs", action="store_true")
    sp = c_sub.add_parser("import-measurements")
    sp.add_argument("--add-to-graphs", action="store_true")
    c_sub.add_parser("kit-get")
    sp = c_sub.add_parser("kit-set")
    sp.add_argument("--json", dest="raw_json", default=None)
    sp.add_argument("--file", dest="file_path", default=None)

    # deembed
    de_p = sub.add_parser("deembed", help="Inspect and configure de-embedding")
    de_sub = de_p.add_subparsers(dest="subcmd", required=True)
    de_sub.add_parser("get")
    sp = de_sub.add_parser("set")
    sp.add_argument("--options", default=None, help="JSON array of de-embedding options")
    sp.add_argument("--file", dest="file_path", default=None)
    sp.add_argument("--enable", dest="active", action="store_true", default=None)
    sp.add_argument("--disable", dest="active", action="store_false")
    de_sub.add_parser("enable")
    de_sub.add_parser("disable")
    sp = de_sub.add_parser("apply", help="Apply current de-embedding to existing traces")
    sp.add_argument("pairs", nargs="*", help="Mapping pairs like S11=cable_w_load_S11")
    sp.add_argument("--map", dest="trace_map", default=None, help='JSON map e.g. \'{"S11":"cable_load_S11"}\'')

    # ui
    ui_p = sub.add_parser("ui", help="Inspect or resize GUI window and docks")
    ui_sub = ui_p.add_subparsers(dest="subcmd", required=True)
    ui_sub.add_parser("get")
    sp = ui_sub.add_parser("set")
    sp.add_argument("--width", type=int, default=None)
    sp.add_argument("--height", type=int, default=None)
    sp.add_argument("--dock", default=None, help="Dock title/name")
    sp.add_argument("--dock-visible", dest="dock_visible", action="store_true", default=True)
    sp.add_argument("--dock-hide", dest="dock_visible", action="store_false")
    sp.add_argument("--raise", dest="raise_window", action="store_true")

    return p


def _trace_lookup(raw: str) -> dict[str, Any]:
    if raw.isdigit():
        return {"index": int(raw)}
    return {"name": raw}


def _hoist_global_flags(argv: list[str]) -> list[str]:
    """Allow common global flags (--compact, --host, --port, --mode) anywhere in argv."""
    flags_with_value = {"--host", "--port", "--mode"}
    bool_flags = {"--compact"}
    hoisted: list[str] = []
    rest: list[str] = []
    i = 0
    while i < len(argv):
        tok = argv[i]
        if tok == "--":
            rest.extend(argv[i:])
            break
        if tok in bool_flags:
            hoisted.append(tok)
            i += 1
        elif tok in flags_with_value and i + 1 < len(argv):
            hoisted.extend([tok, argv[i + 1]])
            i += 2
        elif any(tok.startswith(f + "=") for f in flags_with_value):
            hoisted.append(tok)
            i += 1
        else:
            rest.append(tok)
            i += 1
    return hoisted + rest


def main(argv: list[str] | None = None) -> int:
    parser = _build_parser()
    raw_argv = list(sys.argv[1:] if argv is None else argv)
    args = parser.parse_args(_hoist_global_flags(raw_argv))
    client = LibreVNAClient(host=args.host, port=args.port, timeout=args.timeout)

    try:
        res = _dispatch(client, args)
        if res is not None:
            _emit(res, args.compact)
        return 0
    except (LibreVNAError, ValueError, json.JSONDecodeError, OSError) as exc:
        err_obj = {
            "ok": False,
            "error": {
                "code": getattr(exc, "code", type(exc).__name__),
                "message": getattr(exc, "message", str(exc)),
            },
        }
        print(json.dumps(err_obj, indent=None if args.compact else 2), file=sys.stderr)
        return 1


def _dispatch(client: LibreVNAClient, args: argparse.Namespace) -> Any:
    c = args.cmd

    if c == "ping":
        return client.call("ping")
    if c in ("status", "info"):
        return client.call("info", _with_mode(args, {}))
    if c == "methods":
        return client.call("help")
    if c == "quit":
        return client.call("quit")
    if c == "start":
        return client.start(
            executable=args.exe,
            no_gui=args.no_gui,
            cal=args.cal,
            setup=args.setup,
            scpi_port=args.scpi_port,
            wait_seconds=args.wait,
        )
    if c == "rpc":
        params = _parse_json_arg(args.params, args.params_file)
        return client.call(args.method, params)
    if c == "scpi":
        if len(args.commands) == 1:
            return client.call("scpi.exec", {"command": args.commands[0]})
        return client.call("scpi.batch", {"commands": args.commands})
    if c == "scpi-list":
        return client.call("scpi.list")
    if c == "screenshot":
        params: dict[str, Any] = {"target": args.target}
        if args.fmt:
            params["format"] = args.fmt
        if args.out:
            params["path"] = str(Path(args.out).resolve())
        if args.width and args.height:
            params["width"] = args.width
            params["height"] = args.height
        if args.base64:
            params["base64"] = True
        return client.call("screenshot", _with_mode(args, params))
    if c == "logs":
        if not args.follow:
            return client.call(
                "logs.get",
                {
                    "source": args.source,
                    "since_seq": args.since,
                    "limit": args.limit,
                    "level": args.level,
                    "contains": args.contains,
                },
            )
        seq = args.since
        try:
            while True:
                batch = client.call(
                    "logs.get",
                    {
                        "source": args.source,
                        "since_seq": seq,
                        "limit": args.limit,
                        "level": args.level,
                        "contains": args.contains,
                    },
                )
                for entry in batch.get("entries", []):
                    print(json.dumps(entry, separators=(",", ":")), flush=True)
                    seq = max(seq, int(entry["seq"]))
                seq = max(seq, int(batch.get("latest_seq", seq)))
                time.sleep(args.interval)
        except KeyboardInterrupt:
            return None
    if c == "logs-clear":
        return client.call("logs.clear", {"source": args.source})

    if c == "state":
        if args.subcmd == "get":
            data = client.call("state.get", {"include_trace_data": args.include_trace_data})
            if args.out:
                out_path = Path(args.out).resolve()
                out_path.parent.mkdir(parents=True, exist_ok=True)
                out_path.write_text(json.dumps(data, indent=2), encoding="utf-8")
                return {"path": str(out_path), "bytes": out_path.stat().st_size}
            return data
        if args.subcmd == "set":
            setup = _parse_json_arg(args.raw_json, args.file_path)
            return client.call("state.set", {"setup": setup})
        if args.subcmd == "save":
            return client.call("state.save", {"path": str(Path(args.path).resolve())})
        if args.subcmd == "load":
            return client.call("state.load", {"path": str(Path(args.path).resolve())})
        if args.subcmd == "reset":
            return client.call("state.reset")

    if c == "device":
        if args.subcmd == "list":
            return client.call("device.list")
        if args.subcmd == "connect":
            params = {"serial": args.serial} if args.serial else {}
            return client.call("device.connect", params)
        if args.subcmd == "disconnect":
            return client.call("device.disconnect")

    if c == "mode":
        if args.subcmd == "list":
            return client.call("modes.list")
        if args.subcmd == "activate":
            target: Any = int(args.target) if args.target.isdigit() else args.target
            return client.call("modes.activate", {"mode": target})
        if args.subcmd == "preset":
            return client.call("modes.preset", _with_mode(args, {}))

    if c == "prefs":
        if args.subcmd == "get":
            params = {"key": args.key} if args.key else {}
            return client.call("preferences.get", params)
        if args.subcmd == "set":
            return client.call(
                "preferences.set",
                {"key": args.key, "value": _parse_scalar(args.value), "apply": not args.no_apply},
            )

    if c == "vna":
        if args.subcmd == "get":
            return client.call("vna.get", _with_mode(args, {}))
        if args.subcmd == "set":
            params = _with_mode(args, {})
            if args.sweep_type:
                params["sweep_type"] = args.sweep_type
            if args.start is not None:
                params["start"] = parse_si(args.start)
            if args.stop is not None:
                params["stop"] = parse_si(args.stop)
            if args.center is not None:
                params["center"] = parse_si(args.center)
            if args.span is not None:
                params["span"] = parse_si(args.span)
            if args.points is not None:
                params["points"] = args.points
            if args.ifbw is not None:
                params["ifbw"] = parse_si(args.ifbw)
            if args.power is not None:
                params["power"] = args.power
            if args.power_start is not None:
                params["power_start"] = args.power_start
            if args.power_stop is not None:
                params["power_stop"] = args.power_stop
            if args.power_freq is not None:
                params["power_freq"] = parse_si(args.power_freq)
            if args.avg is not None:
                params["averaging"] = args.avg
            if args.dwell is not None:
                params["dwell_time"] = parse_si(args.dwell)
            if args.log_sweep is not None:
                params["log_sweep"] = args.log_sweep
            if args.single is not None:
                params["single"] = args.single
            if args.running is not None:
                params["running"] = args.running
            if args.full_span:
                params["full_span"] = True
            if args.zero_span:
                params["zero_span"] = True
            if args.match_cal:
                params["match_cal"] = True
            return client.call("vna.set", params)
        if args.subcmd == "wait":
            deadline = time.monotonic() + args.wait_timeout
            while True:
                st = client.call("vna.get", _with_mode(args, {}))
                if st.get("finished"):
                    return st
                if time.monotonic() >= deadline:
                    raise LibreVNAError("timeout", f"Timed out waiting for VNA sweep after {args.wait_timeout}s")
                time.sleep(args.interval)

    if c == "trace":
        if args.subcmd == "list":
            return client.call("traces.list", _with_mode(args, {}))
        if args.subcmd == "get":
            params = _with_mode(args, _trace_lookup(args.trace))
            params["include_data"] = args.include_data
            params["step_response"] = args.step_response
            if args.max_points:
                params["max_points"] = args.max_points
            return client.call("traces.get", params)
        if args.subcmd == "data":
            params = _with_mode(args, _trace_lookup(args.trace))
            if args.start is not None:
                params["start"] = parse_si(args.start)
            if args.stop is not None:
                params["stop"] = parse_si(args.stop)
            params["step_response"] = args.step_response
            if args.max_points:
                params["max_points"] = args.max_points
            return client.call("traces.data", params)
        if args.subcmd == "create":
            params = _with_mode(args, {"name": args.name, "source": args.source, "parameter": args.param, "live_type": args.live_type})
            if args.color:
                params["color"] = args.color
            if args.vf is not None:
                params["velocity_factor"] = args.vf
            if args.z0 is not None:
                params["reference_impedance"] = args.z0
            if args.formula:
                params["formula"] = args.formula
            if args.sources:
                params["sources"] = json.loads(args.sources)
            return client.call("traces.create", params)
        if args.subcmd == "update":
            params = _with_mode(args, _trace_lookup(args.trace))
            if args.new_name:
                params["new_name"] = args.new_name
            if args.color:
                params["color"] = args.color
            if args.visible is not None:
                params["visible"] = args.visible
            if args.paused is not None:
                params["paused"] = args.paused
            if args.vf is not None:
                params["velocity_factor"] = args.vf
            if args.z0 is not None:
                params["reference_impedance"] = args.z0
            if args.math_enabled is not None:
                params["math_enabled"] = args.math_enabled
            if args.deembedding_active is not None:
                params["deembedding_active"] = args.deembedding_active
            if args.param:
                params["parameter"] = args.param
            if args.live_type:
                params["live_type"] = args.live_type
            if args.formula:
                params["formula"] = args.formula
            return client.call("traces.update", params)
        if args.subcmd == "delete":
            return client.call("traces.delete", _with_mode(args, _trace_lookup(args.trace)))
        if args.subcmd == "import":
            params = _with_mode(
                args,
                {
                    "path": str(Path(args.path).resolve()),
                    "add_to_graphs": not args.no_graphs,
                    "apply_cal": args.apply_cal,
                    "apply_deembedding": args.apply_deembed,
                },
            )
            if args.prefix is not None:
                params["prefix"] = args.prefix
            return client.call("traces.import", params)
        if args.subcmd == "export":
            params = _with_mode(
                args,
                {
                    "format": args.fmt,
                    "traces": args.traces,
                    "scale": args.scale,
                    "ts_format": args.ts_format,
                },
            )
            if args.out:
                params["path"] = str(Path(args.out).resolve())
            return client.call("traces.export", params)

    if c == "math":
        params = _with_mode(args, {"trace": args.trace})
        if args.subcmd == "list":
            return client.call("math.list", params)
        if args.subcmd == "add":
            params["type"] = args.type
            if args.settings:
                params["settings"] = json.loads(args.settings)
            return client.call("math.add", params)
        if args.subcmd == "update":
            params["index"] = args.index
            if args.enabled is not None:
                params["enabled"] = args.enabled
            if args.settings:
                params["settings"] = json.loads(args.settings)
            return client.call("math.update", params)
        if args.subcmd == "remove":
            params["index"] = args.index
            return client.call("math.remove", params)
        if args.subcmd == "swap":
            params["index"] = args.index
            return client.call("math.swap", params)

    if c == "marker":
        if args.subcmd == "list":
            return client.call("markers.list", _with_mode(args, {}))
        if args.subcmd == "create":
            params = _with_mode(args, {})
            if args.trace:
                params["trace"] = args.trace
            if args.pos is not None:
                params["position"] = parse_si(args.pos)
            if args.type:
                params["type"] = args.type
            if args.number is not None:
                params["number"] = args.number
            if args.restrict is not None:
                params["restrict"] = args.restrict
            if args.min_pos is not None:
                params["min_position"] = parse_si(args.min_pos)
            if args.max_pos is not None:
                params["max_position"] = parse_si(args.max_pos)
            if args.setting is not None:
                params["setting"] = parse_si(args.setting)
            if args.group is not None:
                params["group"] = args.group
            if args.delta is not None:
                params["delta_number"] = args.delta
            return client.call("markers.create", params)
        if args.subcmd == "update":
            params = _with_mode(args, {"number": args.number})
            if args.trace:
                params["trace"] = args.trace
            if args.pos is not None:
                params["position"] = parse_si(args.pos)
            if args.type:
                params["type"] = args.type
            if args.visible is not None:
                params["visible"] = args.visible
            if args.restrict is not None:
                params["restrict"] = args.restrict
            if args.min_pos is not None:
                params["min_position"] = parse_si(args.min_pos)
            if args.max_pos is not None:
                params["max_position"] = parse_si(args.max_pos)
            if args.setting is not None:
                params["setting"] = parse_si(args.setting)
            if args.group is not None:
                params["group"] = args.group
            if args.delta is not None:
                params["delta_number"] = args.delta
            return client.call("markers.update", params)
        if args.subcmd == "delete":
            return client.call("markers.delete", _with_mode(args, {"number": args.number}))
        if args.subcmd == "clear":
            return client.call("markers.clear", _with_mode(args, {}))

    if c == "graph":
        if args.subcmd == "list":
            return client.call("graphs.list", _with_mode(args, {}))
        if args.subcmd == "get":
            return client.call("graphs.get", _with_mode(args, {"index": args.index}))
        if args.subcmd == "set":
            settings = _parse_json_arg(args.settings, args.file_path)
            return client.call("graphs.set", _with_mode(args, {"index": args.index, "settings": settings}))
        if args.subcmd == "set-trace":
            return client.call(
                "graphs.set_trace",
                _with_mode(args, {"index": args.index, "trace": args.trace, "enabled": args.state == "on"}),
            )
        if args.subcmd == "layout-get":
            return client.call("graphs.layout.get", _with_mode(args, {}))
        if args.subcmd == "layout-set":
            layout = _parse_json_arg(args.raw_json, args.file_path)
            return client.call("graphs.layout.set", _with_mode(args, {"layout": layout}))

    if c == "cal":
        if args.subcmd == "status":
            return client.call("calibration.status", _with_mode(args, {}))
        if args.subcmd == "load":
            return client.call(
                "calibration.load",
                _with_mode(args, {"path": str(Path(args.path).resolve()), "match_span": args.match_span}),
            )
        if args.subcmd == "save":
            return client.call("calibration.save", _with_mode(args, {"path": str(Path(args.path).resolve())}))
        if args.subcmd == "activate":
            return client.call("calibration.activate", _with_mode(args, {"type": args.type}))
        if args.subcmd == "deactivate":
            return client.call("calibration.deactivate", _with_mode(args, {}))
        if args.subcmd == "reset":
            return client.call("calibration.reset", _with_mode(args, {}))
        if args.subcmd == "match-span":
            return client.call("calibration.match_span", _with_mode(args, {}))
        if args.subcmd == "import-error-terms":
            return client.call("calibration.import_error_terms", _with_mode(args, {"add_to_graphs": args.add_to_graphs}))
        if args.subcmd == "import-measurements":
            return client.call("calibration.import_measurements", _with_mode(args, {"add_to_graphs": args.add_to_graphs}))
        if args.subcmd == "kit-get":
            return client.call("calibration.kit.get", _with_mode(args, {}))
        if args.subcmd == "kit-set":
            kit = _parse_json_arg(args.raw_json, args.file_path)
            return client.call("calibration.kit.set", _with_mode(args, {"kit": kit}))

    if c == "deembed":
        if args.subcmd == "get":
            return client.call("deembedding.get", _with_mode(args, {}))
        if args.subcmd == "set":
            params = _with_mode(args, {})
            if args.options or args.file_path:
                params["options"] = _parse_json_arg(args.options, args.file_path)
            if args.active is not None:
                params["active"] = args.active
            return client.call("deembedding.set", params)
        if args.subcmd == "enable":
            return client.call("deembedding.set", _with_mode(args, {"active": True}))
        if args.subcmd == "disable":
            return client.call("deembedding.set", _with_mode(args, {"active": False}))
        if args.subcmd == "apply":
            mapping: dict[str, str] = {}
            if args.trace_map:
                mapping.update(json.loads(args.trace_map))
            for pair in args.pairs:
                if "=" not in pair:
                    raise ValueError(f"Expected PARAM=TRACE pair, got {pair!r}")
                k, v = pair.split("=", 1)
                mapping[k] = v
            if not mapping:
                raise ValueError("Provide at least one PARAM=TRACE pair or --map JSON")
            return client.call("deembedding.apply_to_traces", _with_mode(args, {"traces": mapping}))

    if c == "ui":
        if args.subcmd == "get":
            return client.call("ui.get")
        if args.subcmd == "set":
            params: dict[str, Any] = {}
            if args.width and args.height:
                params["width"] = args.width
                params["height"] = args.height
            if args.dock:
                params["dock"] = {"name": args.dock, "visible": args.dock_visible}
            if args.raise_window:
                params["raise"] = True
            return client.call("ui.set", params)

    raise ValueError(f"Unhandled command: {c}")


if __name__ == "__main__":
    raise SystemExit(main())
