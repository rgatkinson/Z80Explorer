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
- Every reset clears a pending `z80_pin_set_at_pc` schedule, so arm the pin after the reset. A reset comes in two kinds, and every way of resetting offers both: warm, `z80_reset`, `z80_sample_window` with `reset`, the script `reset()` and the toolbar's Reset; and cold, `z80_reset` with `cold: true`, `z80_sample_window` with `reset` and `cold`, the script `coldReset()`, and Shift+click on Reset (or on Restart to:). A warm reset is the /RESET pin pulsed, and like the real chip's it does not clear F or the register-select flip-flops (`ex_af`, `reg_sel_exx`, `ex_dehl_combined`), so a capture that reads `reg_a` must also account for `reg_aa`. A cold reset is a power cycle: it returns every net and transistor to the state the app starts with, lets the chip settle in reset, then runs the reset sequence, so a capture that follows it does not depend on what ran before. Use it between captures that must be comparable. The settling is 8 half-cycles with /RESET low in which only the clock moves: nothing answers the pins, nothing is watched, traced or stimulated, and nothing is counted. Without it, the netlist would spend the first half-cycles of the reset sequence settling from the start-up state (the bus strobes floating, then /M1, /MREQ and /RD low and the address bus driven); with it, the sequence starts from the chip as the Z80 CPU User Manual describes it in reset, every control output inactive and the buses floating, as in a real system, whose power-on reset is far longer than the sequence.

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

- **Output.** The script's `print()` output goes to stdout, and so does what the program writes to the trickbox's character port (80h), which the GUI shows in the Sim Monitor, with each CR written as a line end; warnings and errors go to stderr. The log's progress messages are not shown. Started from a console without redirection, the output goes to that console; on Windows the app is a GUI program, so a shell may not wait for it unless its output is piped or redirected (`Z80Explorer --batch x.js | Out-Host` in PowerShell).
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

## Stimulus and traces

For captures that must be reproducible, and comparable with another simulator or an emulator, a script can schedule the input pins in advance and record a trace of any nets.

### Half-cycles

Both count half-cycles from the chip reset, as `mon.getHCycle()` does: the reset sequence is half-cycles 0 to 7, with /RESET low, and the clock starts high, so even half-cycles begin with a falling clock edge and odd ones with a rising edge. Counts are 32-bit.

### Stimulus: `loadStimulus(file)`, `clearStimulus()`

A stimulus is a text file of pin changes, one per line:

```
# <half-cycle> <pin> <level>
100 busrq 0
140 busrq 1
```

- The pin is `int`, `nmi`, `busrq`, `wait` or `reset` (any case; a leading `_` is allowed); the level is 0 or 1. Blank lines and anything after `#` are ignored.
- The pin can also be `db`, the data pins, driven from outside as a device on the bus would drive them: the level is a byte in hexadecimal (`120 db 3e`), or `z` to stop driving them (`124 db z`). A data pin nobody drives keeps its last level. The trickbox's own reads drive the data pins too, at the end of a CLK-low half-cycle, and whichever drove them last holds them. Where the chip drives a data pin at the same time, the chip wins: the simulation has no contention.
- The pin can also be `serve`: `0` stops the trickbox's reads (memory, IO and the interrupt acknowledge) driving the data pins, so that only `db` events drive them and a read latches whatever those left there; `1` lets the reads drive them again (`119 serve 0`, `131 serve 1`). Writes still reach the trickbox. Every reset lets the reads drive them again.
- An event at half-cycle N changes its pin at the end of half-cycle N, after that half-cycle's clock edge has settled, so the edge that begins half-cycle N+1 is the first to see it. This is when the trickbox's own triggers (`mon.setAt`) act: `100 busrq 0` and `140 busrq 1` do exactly what `mon.setAt("busrq", 100, 40)` does.
- The schedule stays loaded until cleared or replaced, and replays from its start at every `reset()` and `coldReset()`. Events at half-cycles 0 to 7 are applied during the reset sequence; the sequence itself releases /RESET after half-cycle 7.
- A file that cannot be read, or a line that is not valid, throws a script error naming the line. Neither call can be made while the simulation is running.

### Trace: `traceStart(file, names, comment)`, `traceStop()`

`traceStart` records the named nets and buses (`"_m1"`, `"AB"`, `"DB"`, or a net number such as `"1234"`) into a Value Change Dump (VCD) file at the end of every half-cycle, after the trickbox and the stimulus have acted, until `traceStop()`. Unlike the watchlist it keeps everything, so a trace can be as long as the run; VCD viewers such as GTKWave and Surfer show it. A batch run ends a trace left running when the script ends.

```js
mon.loadHex("C:/work/test.hex");
loadStimulus("C:/work/test.stim");
traceStart("C:/work/test.vcd", ["clk", "_m1", "_mreq", "_rd", "_wr", "AB", "DB"], "test.hex with test.stim");
coldReset();                   // the trace records the reset sequence too
runWait(2000);
traceStop();
```

The file is written in one fixed form, so that two traces of the same nets can be compared as text:

- The header holds the comment (if any) in `$comment`, `$version Z80Explorer <version>`, a `$comment` explaining the time unit, `$timescale 1ns`, then one `$var` per signal in the order given, in `$scope module z80`. There is no `$date`.
- One time unit is one half-cycle (the `1ns` is nominal). The first half-cycle recorded is written in full in `$dumpvars`; after that, a `#<half-cycle>` line followed by the signals that changed, in the order given.
- A net's value is `0`, `1`, or `z` when it floats. Only the nets that can float are reported floating: the address bus, `_mreq`, `_iorq`, `_rd`, `_wr`, and bit 0 of the internal buses `dbus`, `ubus` and `vbus`. The data pins read as their level, which is the last byte driven onto them, unless `setDataPinsHiZ(true)` has been called: then they read `z` whenever the chip's own output drivers are off, whatever drives them from outside, so a trace shows exactly when the chip drives the data bus. A bus is written in full, most significant bit first (`b0101...`), its bits from the bus definition, which lists them least significant first.
- If the half-cycle count goes back (a reset after the trace has begun), the trace ends, with a warning, since VCD time cannot go back. Start the trace before the reset, as above.
- A name that is neither a net, a bus nor a net number, or a file that cannot be written, throws a script error. Neither call can be made while the simulation is running.
