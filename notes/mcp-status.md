# GhidraMCP Status

## Check performed

- Ghidra process detected: `/opt/ghidra`, development build `12.1.2_DEV`.
- Installed extension: `~/.config/ghidra/ghidra_12.1.2_DEV/Extensions/GhidraMCP`.
- Bridge script: `/home/brk/Plugins/Ghidra/GhidraMCP-release-1-4/bridge_mcp_ghidra.py`.
- Expected Ghidra HTTP endpoint: `http://127.0.0.1:8080/`.
- Current result: the endpoint is listening and responds to requests.
- The MCP bridge passes an `initialize` handshake when run through `uv` with
  its declared dependencies.
- Current program query result: `No program loaded`.

## Root cause observed

The installed release archive is `GhidraMCP-1-4.zip`, whose metadata says
`ghidraVersion=11.3.2`. Its `Module.manifest` contains legacy lines:

```text
GHIDRA_MODULE_NAME=GhidraMCP
GHIDRA_MODULE_DESC=An HTTP server plugin for Ghidra
```

Ghidra `12.1.2_DEV` reports both lines as invalid while starting headless.
The plugin JAR is present, but no HTTP server was reachable during the test.

## Next action in the Ghidra UI

1. Close the running Ghidra instance.
2. Install a GhidraMCP release compatible with the installed Ghidra version,
   or build the plugin against this Ghidra checkout.
3. In `File -> Configure -> Developer`, enable `GhidraMCPPlugin`.
4. Open the `AlienNations` project and an `AN.exe` program.
5. Confirm `http://127.0.0.1:8080/` responds, then start the bridge using:

```sh
python3 /home/brk/Plugins/Ghidra/GhidraMCP-release-1-4/bridge_mcp_ghidra.py \
  --ghidra-server http://127.0.0.1:8080/
```

The bridge itself is not a replacement for the Ghidra plugin; it forwards MCP
requests to that HTTP endpoint. The endpoint is reachable, but the plugin has
not attached to the active `AN.exe` program in the current CodeBrowser context.

The bridge's inline package metadata declares the required dependencies. A
recommended isolated setup is:

```sh
python3 -m venv .venv
.venv/bin/pip install 'requests>=2,<3' 'mcp>=1.2.0,<2'
.venv/bin/python /home/brk/Plugins/Ghidra/GhidraMCP-release-1-4/bridge_mcp_ghidra.py \
  --ghidra-server http://127.0.0.1:8080/
```
