# Driving the simulator from outside

The app can be driven four ways: the MCP server, the raw TCP command socket, JavaScript run inside the app, and a script run in batch mode from the command line. The User's Guide (`docs/Z80Explorer.*`) covers the interactive application; this page covers what a script or an agent needs to know.

## MCP over HTTP, port 8765

The main path. It binds to 127.0.0.1 only and is enabled by default; the checkbox under Edit then Settings is the off switch. The repository has a project-scoped `.mcp.json` pointing at `http://localhost:8765/mcp`, so no `claude mcp add` is needed. The server speaks MCP revision `2026-07-28` and only that one: no `initialize` handshake, every request carrying its protocol version and client capabilities in `_meta`. Claude Code negotiates it natively.

**Start the app before starting the session.** A session that starts while the app is closed gets `ConnectionRefused`, and the client does not retry a server that failed at startup, so the tools stay dead for that whole session even after the app comes up. Reconnect the server, or start the app first.

Tool behaviour worth knowing before relying on it:

- `z80_net_info`, `z80_net_drivers`, `z80_fanout` and `z80_equation_tree` answer topology questions. The query tools take a list (`nets`, or `ids`) as well as a single target, so characterising a group of nets is one call rather than one per net.
- `z80_sample_window` is the way to trace; it returns `hc` and `mt` arrays alongside the samples. It returns a constant for bus names such as `INSTR`, so capture the bit nets.
- `z80_equation` prints a series pull-down chain as `NAND(a,b)` and a single pull-down as `INV(x)` inside a `NOR`; read the drivers before treating its output as ordinary Boolean.
- `z80_die_info` describes the image, the coordinate system and the layer names; read it before making a spatial claim. `z80_view_render` draws any region with chosen layers and highlighted nets (`draw_latches` overlays the `latches.ini` registry).
- `z80_eval_js` runs JavaScript in the app and is the escape hatch for anything without a tool.
- `z80_rename_net` renames, and `z80_save` persists names, comments and the watchlist without quitting the app; it is safe mid-run. `z80_save {items:["netnames"]}` writes only the names, buses and comments; add `"watchlist"` after a rename, since a rename also renames the net's watchlist entry and every newly named net is added to the watchlist.
- Net names and the watchlist cannot change while the simulation is running, because the sim thread walks the watchlist every half-cycle: `z80_rename_net`, `z80_delete_net_name`, `z80_watchlist_add` and the script `setNetName`/`renameNet`/`deleteNetName` are refused until `z80_stop`. `z80_sample_window` stops a run in progress itself, and reports `timed_out: true` when its 30 s limit cut the capture short.
- `z80_reset` and the script `reset()` clear a pending `z80_pin_set_at_pc` schedule, so arm the pin after the reset. They do not clear F or the register-select flip-flops (`ex_af`, `reg_sel_exx`, `ex_dehl_combined`), so a capture that reads `reg_a` must also account for `reg_aa`. The script `coldReset()` does: it returns every net and transistor to the state the app starts with, then runs the reset sequence, so a capture that follows it does not depend on what ran before. Use it between captures that must be comparable.

When several clients share one simulator, serialise every stateful call (memory writes, reset, run, sample, pin, an eval that runs) behind one lock; topology queries are stateless and need no lock.

`tests/mcp_integration.py` is the conformance and regression suite, stdlib only; three of its cases run only with `--destructive`, which lets `z80_save` rewrite the live user data files. Run it against a live app after touching anything in the MCP layer. `TODO.md` holds the proposed tools.

## Raw TCP command socket, port 12345

The older path. A client sends JavaScript one-liners such as `run`, `readBits`, `writeMem`, `mon.setAtPC` and parses the CSV replies. `resource/scripts/sock.py` is an example client.

## In-app JavaScript

Load a script from the Command dock with `load("path")`, or drop it on the app. Script cwd is the app's `resource/`, so paths inside JS need the subfolder prefix, for example `loadHex("tests/hello_world.hex")`.

- `run(n)` starts the simulation and returns at once; a script that reads state right after it sees only the half-cycles already done. `runWait(n)` runs n half-cycles and returns when they have run, or when the trickbox stopped the run, so the reads that follow line up; it returns the half-cycle count since the reset. It blocks the app while it runs, so keep n modest in an interactive session.
- `setNetName` cannot overwrite an existing name. To rename a named net, use `renameNet` (the `z80_rename_net` tool). Both report a refusal only in the log.
- Net comments are tips, and no script or MCP call sets one. Dropping a JSON file with a `tips` key onto a die image view loads it, and `z80_save {items:["netnames"]}` then writes the comments into `netnames.js` (`name: id, // comment`). The drop also makes that file the tips save target until the app restarts, so copy it over `resource/user/tips.json` afterwards.
- `saveNetnames()` writes `resource/chip/netnames.js` and `resource/user/tips.json` together; it is the same as `save("netnames")` or `z80_save {items:["netnames"]}`. The app also writes every user data file from `MainWindow::closeEvent` on a clean exit.

## Batch mode

`Z80Explorer --batch script.js` runs one script with no window and exits. It is meant for captures run from other tools, many times over.

- **Output.** The script's `print()` output goes to stdout; warnings and errors go to stderr. The log's progress messages are not shown. Started from a console without redirection, the output goes to that console; on Windows the app is a GUI program, so a shell may not wait for it unless its output is piped or redirected (`Z80Explorer --batch x.js | Out-Host` in PowerShell).
- **Exit code.** 0 when the script completes; 1 when it throws (the message, with the script's file and line, goes to stderr) or cannot be read. A script reports failure by throwing.
- **What is loaded.** The chip netlist and the simulator, from the resource folder in the settings (`ResourceDir`), as in a normal start. The die images and the maps built from them are not loaded, no server is started, `init.js` is not run, and the watchlist starts empty, so a run starts in well under a second and runs at full speed. Without `init.js` the shortcut globals it defines are absent: call trickbox functions through `mon.`, for example `mon.loadHex(...)`.
- **Paths.** Relative paths resolve against the directory the app was started in, not the resource folder.
- **Nothing is saved.** The user data files are written only by the GUI, so a batch run leaves them as they were.
- **Running.** Use `runWait(n)`; `run(n)` would start a run that the exit then stops.

```js
mon.loadHex("C:/work/test.hex");
reset();                       // returns after the 8 half-cycles of the reset sequence
runWait(100);                  // half-cycles 8 to 107
print(readBits(["_m1", "_mreq", "_rd"]));
```
