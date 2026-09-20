# Ti60 USB gamepad experiment

## Autonomous rRootage Integration (Current)

The current bitstream uses `usb_gamepad_auto.v` to enumerate the known
WHEELTEC receiver and poll it every 2 ms without CPU commands. This is a fixed
full-speed VID045E/PID028E profile with 64-byte EP0, interrupt IN endpoint 1,
and configuration value read from the configuration descriptor. Other USB
devices are not supported. CRC errors, duplicate DATA toggles, NAK responses,
stale input and reconnect recovery are handled in hardware. No valid report
for 100 ms clears held input. Eight consecutive transfer failures trigger
re-enumeration after a 1-second delay.

Left stick controls the original game's eight-direction movement and menu
navigation. Engage threshold is 8192; release threshold is 4096, preventing
center jitter. D-pad directions are also accepted. A maps to the game's
existing confirm/start action. Hardware counts A rising edges, so a short
press between game frames is retained; holding A does not repeat confirmation.
Original board keys, UART input and the game's automatic firing are retained.

CPU reads one atomic 32-bit state per rendered frame; no USB driver, wait loop,
packet decoding or enumeration runs on the CPU. A bundled handshake mailbox
transfers complete snapshots from 48 MHz USB to 100 MHz APB. The game prints
input changes and periodically reports 100 MHz CLINT ticks for the snapshot
read and mapping, including timer reads but excluding diagnostic logging and
function entry/exit. The legacy log label is poll_cycles. Do not use rdcycle:
this Sapphire configuration does not expose that CSR to the application.

Register base is `0xF8100200`; reads complete immediately in the APB domain:

| Offset | Read value |
| --- | --- |
| 80 | bit0 valid, bits1/2 left/right, bits3/4 up/down, bit5 A held, bits15:8 FSM state, bits31:16 A press counter |
| 84 | Successful input-report count |
| 88 | Transfer/recovery error count |
| 8C | Raw Xbox button bits |
| 90 | LY:LX, signed 16-bit axes |
| 94 | RY:RX, signed 16-bit axes |
| 98 | bit17 configured, bit16 valid, bits15:8 LT, bits7:0 RT |
| FC | `0x50414432` (PAD2), identifying the autonomous register interface |

Only register 80 is needed for game input. Separate diagnostic registers can
come from adjacent snapshots when read successively. Registers are read-only.
The earlier raw USB register interface is retained only when the wrapper is
compiled with `AUTONOMOUS=0` for the old diagnostic simulation.

Build/run from this directory:

```powershell
./test_usb.ps1
./build_usb_fpga.ps1
./build_usb_game.ps1
./run_usb_game.ps1 -Seconds 60
```

`build_usb_game.ps1` builds the authoritative sibling `rrootage_engine` sources
with `RR_USB_HW`, writes `firmware/build/game_usb.bin` there, and refreshes the
three changed source files in this worktree's `rrootage/` mirror. Existing
builds without the define retain their existing input behavior. Assets and
the normal game build tool remain in the sibling tree.
`./run_usb.ps1` now runs the read-only hardware status diagnostic; it does not
use the previous CPU-driven USB test. Both scripts download via JTAG/DDR only.

Verification: five RTL testbenches pass, including autonomous enumeration,
movement hysteresis, A short press/hold, duplicate DATA, CRC errors, NAK/stale
clear, reconnect, randomized independent AXI write-channel stalls, and atomic
snapshot CDC/reset. The actual upstream host/PHY integration test also observes
reset and SETUP transmission, missing-device timeout, always-ready APB and
output gating on PLL lock loss. Full synthesis/PnR/bitstream generation pass. USB hierarchy
estimate is 2326 LUTs and 2365 FFs, no block RAM or DSP. Whole-design placement
is 47187/60800 XLRs (77.61%), 230 RAM blocks, 71 DSP blocks. Core setup slack
is +0.986 ns at 100 MHz; USB setup slack is +11.534 ns at 48 MHz. All reported
clock setup/hold summaries are positive. Board/game verification follows below.

Current artifact SHA-256:

```text
outflow/usb_gamepad.bit
b195a213b1f1fb50484cb3fcb3e57e8872bc67e2f0ba8007f079abf500dcb438
../rrootage_engine/firmware/build/game_usb.bin
bf06d3b882dab566bc45e19639867d3e5111b8d6811ab63c8c3259b2d3c3bce7
```

### Current Board Evidence And Remaining Check

The first game build stopped after its PAD2 probe because input timing used
unsupported rdcycle. This caused the reported gray screen. The artifact above
(build ID 9cd6510291aee9fc) uses the existing CLINT timer and was loaded via
JTAG/DDR. logs/usb_game_20260919_193939.txt and
logs/usb_live_20260919_194226.txt show continuous rendering with uf=0,
ownership=0 and logdrop=0. A subsequent framebuffer capture,
logs/usb_fixed_frame.png (640x480), shows the rendered game and title menu,
not a gray frame. User confirmation of the physical HDMI picture is still
pending. No Flash contents were changed.

Initially the autonomous USB report/error counters both remained zero. Later,
logs/usb_live_20260919_195040.txt records over 193000 reports with zero USB
errors: the autonomous hardware now receives real receiver data. Actual joystick
direction and A confirmation in gameplay still await user operation/confirmation.
Input read/decode averages around 220 CLINT ticks (2.2 us at 100 MHz) with
reports flowing, including timer reads and excluding logging/function overhead.
This is CPU read/decode time, not end-to-end control latency. USB polling is
every 2 ms; visible response also depends on the radio and game/display frames.
After framebuffer capture, display uf reads 60 and stays there in this short
log; ownership remains zero. This does not establish the cause of the underflows
or prove that the whole run is underflow-free.

Read-only live capture without restarting the game:
`tools/monitor_usb_game.py --seconds 60` (Efinity Python with pyserial).

## Earlier CPU-Driven Experiment (Historical)

This isolated worktree starts from game-board commit
`96c5f77af2c254b2ffabdf212ccff79ebbf58d94`.
It retains the Sapphire RISC-V, DDR and GPU, and adds a USB full-speed host
in FPGA fabric. RISC-V enumerates the receiver and reads interrupt IN reports.
There is no external microcontroller or USB host module.

## Wiring

EL_001_REV2.0 daughtercard, connector J28:

| USB wire | J28 pin | Signal |
| --- | --- | --- |
| Red | 3 | 5 V supply |
| Black | 5 | Ground |
| Green D+ | 32 | GPIOL_11, C5, 3.3 V HVIO |
| White D- | 34 | GPIOL_09, A4, 3.3 V HVIO |

The experiment enables internal weak pulldowns on both data pins, with 4 mA
GPIO drive. These internal pulls are not verified substitutes for USB's
specified host termination. GPIO thresholds, output impedance and the wire
assembly are not certified as a USB PHY. Hardware testing determines whether
this particular receiver works with the existing wiring.
Only full-speed (12 Mbit/s) operation is implemented. Line state 2 indicates a
low-speed device that this build cannot operate.

## Implementation

- USB MMIO base: `0xF8100200`; offset `0xFC` reads `0x55534231`.
- `rtl/apb_usb_cdc.v`: one outstanding request, APB 100 MHz to AXI-Lite 48 MHz.
- `rtl/usb_gamepad_host.v`: upstream host and soft PHY, reset and output gating.
- `tools/configure_usb.py`: generates the separate `usb_gamepad.xml` project,
  GPIO and PLL configuration. USB PLL uses 25 MHz reference, 2400 MHz VCO,
  divide by 50 for 48 MHz, local 25 MHz feedback.
- `tools/usb_constraints.py`: derives timing constraints from this project's
  actual interface placement, keeping USB asynchronous to the CPU domain.
- `firmware/usb/main.c`: independent diagnostic application at DDR `0x1000`.
  It enumerates a full-speed receiver, selects an interrupt IN endpoint on
  HID or Xbox-compatible interfaces, and prints changing reports over UART.
  VID `045E`, PID `028E`, 20-byte input reports are decoded into buttons,
  sticks and triggers. Other supported interfaces print raw reports only.

This diagnostic firmware uses blocking transfers and UART logging. It is not
yet a game-loop input driver. Game integration must bound polling time, handle
disconnects by clearing held input, and measure CPU/frame time. The USB host
does not submit GPU jobs, use GPU DSPs or access framebuffer memory directly.
It does consume FPGA logic, routing and one PLL; firmware consumes CPU time.

## Build And Test

From this directory, in PowerShell:

```powershell
./test_usb.ps1
./build_usb_fpga.ps1
./run_usb.ps1 -Port COM11 -Seconds 20
```

Tools are the local Efinity 2026.1 installation, Efinity RISC-V compiler,
ModelSim and MinGW. `build_usb_fpga.ps1` builds the existing UART loader and
the USB application, generates the USB project/interface, refreshes timing
constraints, and runs synthesis, placement/routing and bitstream generation.
Output: `outflow/usb_gamepad.bit` and `firmware/build/usb_test.bin`.
`-SkipInterface` is only for an already generated and current USB interface.

JTAG testing uses the existing sibling `rrootage_engine/tools/deploy_app.py`
with `--bit` explicitly pointing to this USB bitstream and the USB application
as its positional argument. Set `PROCESSOR_ARCHITECTURE=AMD64`, run Efinity
`bin/setup.bat`, and use Efinity's Python so programmer dependencies resolve.
Default UART is COM11 at 115200 baud. This downloads to volatile FPGA/DDR,
without writing Flash. Power cycling reloads the existing Flash image.

## Verification

2026-09-19: RTL simulations pass for 402 randomized cross-clock transactions,
independent AXI write-channel stalls, error responses and reset recovery;
host integration passes ID, attach, USB reset/release, timeout, autonomous SOF
and PLL-loss checks. C tests pass receive bounds, short packets, duplicate
toggle retries, bounded NAK and failed control status. Firmware links at
7328 bytes of code/read-only data and 1052 bytes of zero-initialized data.

Interface Designer accepts the pins, internal weak pulldowns and USB PLL.
Synthesis, placement/routing and bitstream generation all pass. Final placed
usage is 45028/60800 XLRs (74.06%), 230/256 RAM blocks and 71/160 DSP blocks.
100 MHz core setup slack is +1.207 ns and hold slack +0.026 ns; 48 MHz USB
setup slack is +12.316 ns and hold slack +0.090 ns. All reported clock-domain
setup and hold summaries are positive. These constraints and simulation do
not establish physical USB signal integrity.

JTAG download and UART application upload pass on COM11. The hardware ID is
read successfully; control register readback is `0x000000E8`, as configured.
Initial observations read line state 0. After the user reported the handheld
yellow LED continuously lit, the unchanged FPGA/firmware was receiving
approximately 500 reports/second at rest. A fresh JTAG run then confirmed
full-speed attachment and enumeration: VID 045E, PID 028E, EP0 max packet 64,
interface class FF/subclass 5D/protocol 01, interrupt IN endpoint 1 with
maximum packet 64 and 2 ms interval. Actual reports are 32 bytes, beginning
with the Xbox-compatible `00 14` header; the first 20 bytes contain the
decoded Xbox inputs and trailing bytes contain additional vendor data.

The user exercised the controls during a 50-second capture. There are 504
decoded change lines; all four stick axes reach -32768 and 32767, and both
triggers reach 0 and 255. Button masks include 0001/0002/0004/0008 (D-pad),
0100/0200 (shoulders), 1000/2000/4000/8000 (A/B/X/Y), and released state 0000.
The last periodic counter is 22184 reports with zero recorded errors. No
CRC, timeout, STALL, enumeration-failure or stale-input message occurs in
this capture. Verbose UART output lowers polling throughput during rapid
input changes; this diagnostic is not a measurement of game-loop CPU cost.
Menu, Start and stick-click buttons were not individually established by
the saved masks, even though the user reported pressing all buttons.

This verifies this receiver with the existing four wires and internal pulls
in this run, not USB electrical compliance or long-duration reliability.
No Flash writes were performed. The board is left running the diagnostic.
Game input mapping and CPU/frame-time measurements remain unimplemented.

Successful board evidence: `logs/usb_20260919_190942.txt`.
Earlier pre-attachment observations: `logs/usb_20260919_184551.txt` and
`logs/usb_20260919_184350.txt`.
Timing evidence: `outflow/usb_gamepad.timing.rpt`.

Artifact SHA-256:

```text
outflow/usb_gamepad.bit
1b7a3b9ecd2a7a7ae20b66d381fb66c13aaddaf4429b562f6025bd0bf2d010f0
firmware/build/usb_test.bin
e494d70ad9acdb226c73aeeea82d214954ac9f8526daf60a2b7dedf65f6956e7
```

The final synthesis hierarchy estimates the USB module at 1465 LUTs,
1493 flip-flops, 112 adders, no block RAM and no DSP. This is a module estimate,
not a measured whole-design delta or the final placed XLR count.

## Upstream Sources

| Source | Revision | License information |
| --- | --- | --- |
| https://github.com/ultraembedded/core_usb_host | `81eb9f131dbb434a9047ae074fea5c31ef46ce5d` | RTL headers GPL-2.0-or-later; repository LICENSE contains GPLv3 |
| https://github.com/ultraembedded/core_usb_fs_phy | `68a63ff937e58e90f4f534b9c6705c649d545136` | LGPL-2.1-or-later |

Full upstream source and license files are retained under `vendor/`.
Host changes: project-relative Verilog include; bounded transfer and attach
waits; initialized response PID; bounded receive copies and FIFO draining;
control short-packet termination, duplicate-toggle retry result and status
error propagation; portable diagnostic format cast. PHY source is unchanged.
These cores have copyleft licenses; preserve notices and applicable source
distribution obligations when distributing the combined design.
