# LibreVNA Agent CLI (`librevna`)

Command-line interface and Python client for LibreVNA-GUI's multi-client JSON-RPC Agent server (default `127.0.0.1:19543`).

## Install

```powershell
uv tool install -e Software/PC_Application/LibreVNA-CLI
```

## Quick examples

```powershell
# Launch GUI (or headless with --no-gui) and verify connection
librevna start
librevna status

# Take PNG or SVG screenshots (window, all graphs, or one graph)
librevna screenshot --target window --out window.png
librevna screenshot --target graphs --out graphs.png
librevna screenshot --target graph:0 --format svg --out smith.svg

# Read device UART logs and Qt application logs
librevna logs --source all --limit 50
librevna logs --source device --follow

# Configure sweep (SI prefixes supported)
librevna vna set --start 1M --stop 3G --points 501 --ifbw 1k

# Import a Touchstone file, add a marker, and read all computed formats
librevna trace import cable_w_load.s1p
librevna marker create --trace cable_w_load_S11 --pos 185M
librevna marker list

# Add TDR math and export Touchstone/CSV
librevna math add cable_w_load_S11 TDR
librevna trace export --traces cable_w_load_S11 --out exported.s1p

# Full setup snapshot / restore and raw SCPI pass-through
librevna state get --out snapshot.setup
librevna scpi "*IDN?"
```
