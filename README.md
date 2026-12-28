# RiscPC

Built for the Demoscene.

Experimental HPS/FPGA hybrid Acorn RiscPC implementation for the original DE10-Nano. Target: StrongARM SA-110 compatibility, 128 MiB RAM (experimental 256 MiB), 2 MiB VRAM, IOMD and VIDC20, RISC OS 3.70. Reference demo: https://www.pouet.net/prod.php?which=22327

## v0.0.89 StrongARM and 320-pixel performance

Use this cpu82 with the v0.0.88M RBF. Only the HPS code changes. The start card still reports 88M, and the live log identifies v0.0.89. The MIDI, PCM, Write4, storage and Win+F12 settings are unchanged.

* After a planned decoder handoff the desktop dispatcher can go straight to the live instruction classifier. On a successful bridge back into translated code it first tests the last block slot for that direction. All normal key, permission, code validity and cycle checks still apply.
* The low-resolution read helper commits the successful permission walk once and keeps a small, separately indexed reserve of physical translations. TLB invalidation also invalidates this reserve. It never caches guest data.
* The 320×H indexed converter compares composed rows in guest coordinates against each DDR slot before doubling the pixels. Unchanged sections need no expansion. The FPGA receives the original 640×480 indexed format with its palette.

The cumulative Fast88 reserve count covers matching spare translations. On a profiled shutdown Desktop89 shows matching restart hints and entries during the instrumented windows. These counters do not measure MIPS. The ARM workflow checks test_desktop89 and test_read89 with and without the new paths (RPC_NO_DISPATCH89 and RPC_NO_READ89). test_raster89 also runs against the prior firmware and supports --bench for a RAM-backed timing comparison.

## v0.0.88 MIDI and 320-pixel indexed modes

Install the matching RiscPC.rbf and cpu82, then restart MiSTer. Win+F12 opens the OSD and bare F12 reaches RISC OS. **Writes :4** retains its v87 Write4 behaviour. **MIDI** defaults to Off and is captured independently at Start desktop. The RPCM profile implies VIDC16, freeing the previous capability flag for MIDI. Older beacons never enable the synthesizer.

For the optional DOOM+ output bridge, put a trusted General MIDI SoundFont in `games/RiscPC/GeneralMidi.sf2` and select **MIDI → FluidSynth**. The two fallback filenames are `linux/soundfonts/SC-55.sf2` and `linux/soundfonts/GeneralUser.sf2`. Supply your own bank. The HPS needs a working FluidSynth CLI with ALSA. No daemon, MIDI network service or external MIDI hardware is needed. A private instance handles immediate port-zero MIDI_TxCommand messages (notes, program, CC, pitch bend and reset). Other calls still go to RISC OS. Enable music and disable CD music in the game. PCM sound controls effects. Use MiSTer master volume for both. Check RiscPC.log for Fluid88, bank load errors and ALSA errors. Sent counts accepted socket writes.

SA-110 uses an 8 MiB translated code pool. New 320-pixel 8 bpp blocks can resume after checked read misses and tracked VRAM stores. The indexed publisher compares composed guest rows before scaling and tracks outstanding areas separately in the two DDR banks. Fast88 counts acknowledged updates including palette and cursor changes. These are display statistics, independent of game logic ticks. Existing SD87 and SDP87 log filenames remain compatible with the launcher.

## v0.0.87 Write4

Use the matching RiscPC.rbf and cpu82, then restart MiSTer. Hold Win and press F12 before starting the desktop. **Writes :4** defaults to **Temporary** (8 MiB RAM, discarded on exit). **Persistent** writes directly to the selected Boot :4 HDF, including From SD. The setting is sampled together with the drive selections at Start desktop. Verify the setting and selected file before each launch because MiSTer can remember options. Back up the HDF first. Use RISC OS Shutdown before Stop desktop. A change does not convert an existing RAM session.

Data :5 and floppy :0 stay read-only. Persistent starts the boot image as supplied, without temporary UniBoot RMA or display edits. Load IceModes manually from :0. The boot resolution may differ. If a changed UniBoot file no longer matches the temporary presets, select the same HDF via Boot :4 → From SD for an unpatched temporary session. Earlier RBFs using RPCR, RPCH or RPCW are temporary only with this helper.

## v0.0.87 – Win+F12 and JasDoom audio

Install the matching `_Computer/RiscPC.rbf` and `games/RiscPC/Icebird/cpu82` together and restart MiSTer. The new title card shows **WIN+F12**. Hold either Windows key and press F12 to open the menu. F1 through F12 now reach RISC OS with the menu closed. This build retains the JasDoom audio test at 320 × 200 with 256 colours. Older release instructions below describe their original shortcuts.

## v0.0.87 - Drive :0 and additional VIDC20 modes

[Setup, limits and disk generation](firmware/ICEMODES-87.md)

Use the matching RBF and cpu82, plus IceModes.adf. The new read-only floppy slot can be used alongside both hard drives. The supplied disk adds screen modes including 320 × 200 with 256 colours. For local measurements, open [Messung87.html](firmware/Messung87.html).

## v0.0.86 HD - MiSTer HDF browser for both drives

[Installation and disk selection in German](firmware/HDF-86.md)

Update both `_Computer/RiscPC.rbf` and `games/RiscPC/Icebird/cpu82`. Keep the RiscPC_82 startup script. `From SD` opens independent MiSTer SC0 and SC1 image slots. The HPS resolves the persisted selections on Start. The optional fixed entry maps to `games/RiscPC/RPC-JASDOOM.HDF`. The 8 MiB temporary overlay on :4 and the read-only policy on :5 remain in effect. The new RPCH beacon latches both three-bit drive options, the CPU and diagnostics together. The helper also accepts the prior RPCR core. Earlier CPU-only releases are documented below.

## v0.0.86 - StrongARM dispatch, shared native prefixes and VIDC16 updates

[MiSTer test instructions (German)](firmware/STRONGARM-86.md) · [Offline measurement tool](firmware/Messung86.html)

The 86 CPU removes the extra 85 prediction table from normal dispatch and moves the zero-budget check off the common linked path. Selected short forms share a straight prefix and retain guest flags across the length selector. VIDC16 checks for unchanged pages after address flips and records whether output colours changed during music playback.

Replace only `games/RiscPC/Icebird/cpu82` and restart the entire MiSTer. Keep the v82 FPGA, loader and OSD. The Alt build uses the 85 dispatcher with the other 86 changes enabled. The physical board measured 20.485 desktop MIPS on v84 and 19.573 on v85. The target is 25 MIPS. CI uses synthetic guest programs without a user ROM.

## v0.0.85 - StrongARM cache, dispatch and register carry

[MiSTer test instructions (German)](firmware/STRONGARM-85.md) · [Offline measurement tool](firmware/Messung85.html)

The 85 CPU gives sampled blocks a second chance during eviction, predicts descriptor indices and ends an exactly spent slice before successor selection. Conditional calls, SWIs and local literal loads can preserve more guest state inside one checked translation. Permissions and code validation still apply to every target.

Replace only `games/RiscPC/Icebird/cpu82` and restart the entire MiSTer. Keep the v82 FPGA, loader and OSD. The desktop target is 25 MIPS on the physical board. The v84 hardware reference is 20.485 MIPS. CI runs synthetic guest programs without a user ROM.

## v0.0.84 - StrongARM on the v82 FPGA and OSD

[MiSTer test instructions (German)](firmware/STRONGARM-84.md) · [Offline measurement tool](firmware/Messung84.html)

The A32 compiler can carry guest operands and live NZCV across selected local calls and conditional branches inside one checked translation. A short exit with at least four instructions left can retry the native dispatcher on its current trusted page. The 16-bit path logs VIDINIT changes per acknowledged capture and gaps between output acknowledgements. These observations cannot establish the number of frames actually rendered by the guest.

Only replace the installed `games/RiscPC/Icebird/cpu82`. Keep the v82 FPGA, loader and OSD. Back up the previous file and restart the entire MiSTer after each swap. The 25 MIPS desktop figure is a hardware target. The build workflow runs synthetic ARM checks without a user ROM.

## v0.0.81 — StrongARM indexed loops and return prediction

[MiSTer test instructions (German)](firmware/STRONGARM-81.md)

Start with RMA81. The A32 backend handles ascending byte and word scans
within the current 1 KiB data grant, borrows a fifth register for selected
ALU runs and caches validated return targets after both direct hints miss.
Isolated stores to data beside code can preserve the physical watch during
audio playback. Profile81 reports native chain exits and sampled guest PCs.
Control81 uses the v80 CPU paths. All four profiles reuse the v76 bitstream.
The workflow compares both pinned v79 and v80 builds. Desktop MIPS, visible
image changes and audio continuity need a DE10-Nano run.

## v0.0.80 — StrongARM hot traces and VRAM transfers

[MiSTer test instructions (German)](firmware/STRONGARM-80.md)

Start with RMA80. A separate sampling linker learns frequently taken
branches and indirect returns within trusted 1 KiB code grants. The
A32 compiler can follow a trained destination, with precise exits when
the condition or the live target changes. Profile80 counts actual guard
outcomes. Native STM transfers into VRAM reuse their checked write page.
Control80 retains the v79 CPU paths. All scripts use the v76 bitstream
in Compare80. The ARM workflow checks both v78 and v79 against v80.
Desktop throughput and demo smoothness require a DE10-Nano test.

## v0.0.79 — StrongARM execution paths and audio timing

[MiSTer test instructions (German)](firmware/STRONGARM-79.md)

Start with RMA79. The A32 compiler can predicate short forward branches
and keep selected multiplies, pipelined PC reads and local calls in a
register-resident loop. Cross-page links retain the full grant and backing
checks. The clock scheduler can defer more host polls on a quiet desktop
and during a buffered 320 × 480 SD0 stream. Profile79 measures executed
loop work and guard misses. Control79 uses the v78 CPU and timing paths.
All four scripts reuse the v76 bitstream in Compare79. The ARM workflow
compares against pinned v78 sources. Real speed and PCM continuity still
require testing on a DE10-Nano.

## v0.0.78 — StrongARM loop compiler and ZERO G profiling

[MiSTer test instructions (German)](firmware/STRONGARM-78.md)

RMA78 adds a second A32 compilation pass for closed loops with up to
seven guest registers. It keeps first-pass short forms, permission checks
and the existing event budget. Conditional exits can keep the register
cache on fall-through. The VRAM store helper uses a checked byte offset.
Profile78 samples the first 20 seconds of demo sound separately.
Control78 selects the previous JIT and VRAM helpers. All use the v76
FPGA image in Compare78 and allow both Linux cores. The ARM workflow
compares v77 and v78 on identical synthetic inputs. Real desktop MIPS,
visible changes and PCM continuity need a DE10-Nano test.

## v0.0.77 — StrongARM block links, timer delivery and CPU affinity

[MiSTer test instructions (German)](firmware/STRONGARM-77.md)

Start with RMA77. It reuses the v76 VIDC20 FPGA image in Compare77.
The A32 compiler guards predicted local returns and combines budget
and grant checks. Timers catch up at the end of 320 × 480 presentation.
Pin77 independently tests CPU 0 affinity. Control77 keeps v76 linking
and timer delivery in the v77 launcher. The ARM workflow compares
both releases with synthetic inputs. Real desktop speed and demo
timing require a DE10-Nano run.

## v0.0.76 — VIDC20 component lookup and cursor in FPGA

[MiSTer test instructions (German)](firmware/STRONGARM-76.md)

RMA76 uses the same StrongARM JIT and timing as RMA75. For 320 × 480
at 16 bpp the ARM sends original VIDC20 words, the programmable table
and cursor data. The FPGA performs the channel lookups, doubles pixels
and composites the cursor. Palette76 retains the v75 RGB332 comparison
on the same bitstream. Only install this FPGA and ARM pair in Compare76.

## v0.0.75 — StrongARM, host clock and visible frame changes

[MiSTer test instructions (German)](firmware/STRONGARM-75.md)

RMA75 tests shorter A32 block transitions and fewer host clock reads
on a silent desktop. Clock75 isolates the polling change. The 320 × 480
16-bit path tracks visible differences between acknowledged output images.
Motion and PCM timing are logged separately for the silent lead and playback.
Use the complete Compare75 package with the same FPGA image as RMA74.

## v0.0.74 — StrongARM and 320 × 480 video

[MiSTer test instructions (German)](firmware/STRONGARM-74.md)

The HPS test pairs a faster scaled 16-bit guest path with PCM service
during rendering, a targeted 60 Hz flyback correction and shorter A32
block transitions. Use the complete SD test package with the v73 FPGA
image under Compare74. The ARM workflow compares against the pinned
v73 sources. Check playback and sustained desktop performance on hardware.

## v0.0.73 — VGA and SVGA with native direct colour

[MiSTer test instructions (German)](firmware/STRONGARM-73.md)

This experimental pair changes both the FPGA and the ARM sender. Native
640×480 and 800×600 support indexed VIDC20 pixels and 16/32-bit guest
formats using full component lookup tables. Other resolutions retain
the earlier paths. Optional VGA73 and default RMA73 use private boot copies.

For a manual assembly of the two GitHub artifacts, extract the ARM artifact's
SD/ contents under /media/fat/ and place the Quartus artifact's RiscPC.rbf
in /media/fat/games/RiscPC/Compare73/. Use artifacts from the same
successful run. Start RiscPC_RMA73 from Scripts in the MiSTer main menu.
The installed _Computer/RiscPC.rbf remains separate.

## v0.0.72 — StrongARM CPU test

[MiSTer test instructions (German)](firmware/STRONGARM-72.md)

This branch uses the existing v0.0.57 FPGA. For the isolated test, copy
only SD/Scripts/RiscPC_RMA72.sh and SD/games/RiscPC/Compare72 from the
CPU artifact to the corresponding locations on the card. Leave your
installed CPU and disks in place. RMA72 runs on a temporary boot copy.
Changes in that copy are discarded on exit. The two optional controls
isolate the stream load retry and the idle clock policy. Speed72 compares
v64 through v72 with identical workloads. Measure the live desktop separately.

## v0.0.57 — CPU and IDE profiles in the MiSTer OSD

[GitHub Actions build](https://github.com/sidkidd64/RiscPC_MiSTer/actions/workflows/icebird-fpga.yml) · [Deutsche Anleitung](firmware/START-DE.txt)

After a clean RISC OS shutdown and **F12 → Stop desktop**, back up your installation. Update `_Computer/RiscPC.rbf`, `riscpc-desktop`, `RiscPC.sh` and `Scripts/RiscPC_Start.sh` together. Keep the existing ROMs and disks in `games/RiscPC/`.

Run **Scripts → RiscPC_Start** once. At the title card open **F12**, set **Source** to **Auto**, choose the profiles and select **Start desktop**. Close the menu to see the guest. The usual combination is **StrongARM 128M / Auto / Off**.

| Option | Image selection |
| --- | --- |
| CPU | StrongARM 128M uses `RISCOS.ROM`. ARM610 and ARM710 prefer `RISCOS600.ROM` and `RISCOS700.ROM` respectively, falling back to `RISCOS.ROM` if absent. StrongARM 256M needs a compatible `RISCOS256.ROM` (4.39 or later). |
| Boot :4 | Auto prefers `HD4-46.hdf` if present, otherwise `HD4.hdf`. HD4, HD4-46 and Editors select `HD4.hdf`, `HD4-46.hdf` and `Editors.hdf` explicitly. |
| Data :5 (RO) | Off, `Demos.hdf`, `Pouet.hdf` or `HD5.hdf`. Always read-only. |

**Only StrongARM 128M saves changes to :4.** The other profiles keep up to 8 MiB of changed sectors in memory and discard them on exit. Never use them for work you want to keep.

To switch profiles, shut down RISC OS, wait for confirmation, then select **F12 → Stop desktop**. The starter stays available for another selection when the card returns. Changing cores or running the optional RiscPC_Stop script ends the starter. Existing direct launchers still work separately.

The FPGA snapshots the selection on Start. The supervisor checks for a fresh profile heartbeat and opens a new guest process for each launch. Missing files leave the menu available for retry. Check `games/RiscPC/OSD.log` for selections and `RiscPC.log` for guest errors. The testbench exercises stalled writes, stale requests and live lockout. The launcher test uses a mock DDR page without a ROM.

## v0.0.56 — StrongARM memory, arithmetic and FPA exceptions

[GitHub Actions build](https://github.com/sidkidd64/RiscPC_MiSTer/actions/workflows/icebird-fpga.yml) · [Deutsche Anleitung](firmware/START-DE.txt)

### Install and measure

Shut down RISC OS, wait for confirmation and choose **F12 → Stop desktop**. Back up the current files. For an existing installation from v0.0.50 onwards, copy `riscpc-desktop`, `RiscPC.sh` and the supplied `Scripts/` contents to their existing locations. Keep the ROM, discs and separate transfer scripts. The older v0.0.50 FPGA core remains compatible.

For the new static v0.0.56 title card, back up and replace only `_Computer/RiscPC.rbf` if you already use the v0.0.56 desktop. The three pixel emblems show the supported processor family. The launch script selects the actual model. The card no longer has a moving marker, colour strip or scrolling OSD caption. The separate colour bars, grid and greyscale tests remain available in F12.

For a comparable run, use **Scripts → RiscPC_Start**, SA-110, 128 MiB plus 2 MiB VRAM, the same boot disc and 640×480 in 256 colours. Leave the desktop untouched for at least two minutes after !Boot settles. Shut down and stop as above, then open **Scripts → RiscPC_Result**. The target is 15 MIPS. The last three consecutive complete 30-second samples with zero input and zero Poll delta must average at least 15,000 guest instructions per millisecond, using the totals before rounding. Save `games/RiscPC/RiscPC.log` before restarting. A synthetic benchmark cannot establish the desktop rate.

For ZeroG, use the normal launcher for the disc containing the demo. If you have the separate Pouët transfer disc, use its RiscPC_Pouet script and open **Demos → 2026 → ZeroG → !ZeroG** on drive `:5`. Record elapsed time, the sections with stutter and the log. Older standalone diagnostics run their own CPU binary.

### What changed

* The A32 dispatcher reads the successor descriptor in one transfer and returns a distinct signal when a validated block would exceed the remaining instruction budget. It still checks the fetch permission, backing and code identity.
* Adjacent byte and word transfers can share a checked 1 KiB region. A pair of post-increment stores can also share the check across a short, independent arithmetic sequence. Stores to code aliases and transfers spanning regions take the existing fallback.
* Loaded values and multiply results can feed the next operation in the register cache. The emitter handles signed and unsigned 64-bit products and accumulations. Unconditional branches can absorb preceding PC increments.
* Separate user and privileged translation caches retain their own access permissions. Table changes invalidate both banks. A code watch revokes direct writes through either bank.
* The frequent FPA and SWI exception paths use faster register bank transitions, live vector loads and status restores. Guest software still handles floating-point arithmetic. The audio and video paths, timer rates and ARM610/710 profiles are unchanged.

The ARM tests compare the new paths with the reference interpreter. They cover changing exception vectors, flags, 26/32-bit returns, RGB555 filtering, stereo mixing, code aliases and page boundaries without a RISC OS ROM or demo data.

## v0.0.55 — StrongARM desktop recompiler

[GitHub Actions build](https://github.com/sidkidd64/RiscPC_MiSTer/actions/workflows/icebird-fpga.yml) · [Deutsche Anleitung](firmware/START-DE.txt)

### Update and measure

After shutting down RISC OS and choosing **F12 → Stop desktop**, copy `riscpc-desktop`, `RiscPC.sh` and the contents of `Scripts/` to their existing locations. Keep the v0.0.50 FPGA, ROM and ADFS images. The colour title card still carries the FPGA version. The HPS startup line and RiscPC_Result show the software version. New installations can use the full Actions package and the setup instructions in START-DE.txt.

Start **Scripts → RiscPC_Start** with the same boot disc, SA-110, 128 MiB plus 2 MiB VRAM and 640×480 in 256 colours. Wait at least two minutes after !Boot settles without touching the mouse or keyboard. Shut down and stop as above, then open **Scripts → RiscPC_Result** before launching another session. The desktop target uses the last complete group of three consecutive 30-second samples with zero input and zero Poll delta. Compare total guest instructions with 10,000 times total elapsed milliseconds before rounding. Boot peaks, HDMI rate and synthetic benchmark results cannot establish 10 desktop MIPS.

### CPU changes

* The A32 linker checks successor keys and backing stores together. Cross-page links still require a matching fetch permission. Memory guards, alias invalidation and precise exits remain active.
* Same-page leaf calls can return directly to the caller while LR is known. Conditional returns can continue on a failed predicate. A failed SWI, coprocessor or status-return predicate also stays in the block. The taken case exits before the original instruction so the existing decoder can handle it.
* PC-relative literal reads use a precomputed virtual offset and grant index. The current read permission, backing and data are checked at execution time. Aligned pairs in the register file use doubleword transfers.
* The decoded path handles more jump tables and exception vectors, MRS and TEQP. New differential tests cover a 26-bit dispatch workload, branch joins, changed LR, data grant misses, register banks and unaligned literals. The optional test_dispatch --bench continuation checks 10 million steps against a reference digest.
* The ARM710 profile includes the v0.0.54a c1 bit 10 fix. ARM610 and ARM710 still use their reference decoders. See the v0.0.54 profile table below for disc write behaviour and ROM selection. No changes to guest timers, audio, video or FPGA design.

## v0.0.54 — Cold-start CPU profiles and a second 128 MiB memory bank

[GitHub Actions build](https://github.com/sidkidd64/RiscPC_MiSTer/actions/workflows/icebird-fpga.yml) · [Deutsche Anleitung](firmware/START-DE.txt)

### Update and start

Shut down RISC OS and wait for confirmation before choosing **F12 → Stop desktop**. Back up your files. For an existing v0.0.50–53 installation, copy `riscpc-desktop`, `RiscPC.sh` and the contents of `Scripts/` from the package to the corresponding locations on the MiSTer SD card. Keep your RiscPC.rbf, ROM and ADFS images. The FPGA protocol and the v0.0.50 title card are unchanged. A new installation also needs `_Computer/RiscPC.rbf`, a user-supplied Risc PC ROM and a boot image. See START-DE.txt for setup.

Choose a single script in the MiSTer Scripts menu after stopping the previous session. All models use the same FPGA. The CPU and RAM selection applies to one run.

| Script | Processor | RAM + VRAM | ROM in games/RiscPC | Disc changes |
| --- | --- | --- | --- | --- |
| RiscPC_Start | StrongARM SA-110 | 128 + 2 MiB | RISCOS.ROM | Saved to :4 |
| RiscPC_600 | ARM610 | 128 + 2 MiB | RISCOS600.ROM if present, otherwise RISCOS.ROM | Discarded |
| RiscPC_700 | ARM710 | 128 + 2 MiB | RISCOS700.ROM if present, otherwise RISCOS.ROM | Discarded |
| RiscPC_256 | StrongARM SA-110 | 256 + 2 MiB | RISCOS256.ROM required | Discarded |
| RiscPC_RAMtest | Physical address test on the HPS | 256 + 2 MiB | None | No discs opened |

**The three experimental boot profiles discard all guest writes when stopped.** They open both images read-only. Up to 8 MiB of modified :4 sectors can be read back during the session. Further new sectors give an IDE error. The optional :5 stays write protected. The last session logs are copied to RiscPC-600.log, RiscPC-700.log or RiscPC-256.log. Ordinary Start, Overscan and Demos keep their existing behaviour.

ARM610 and ARM710 use RPCEmu's ARMv3 reference path, processor IDs, reset modes and CP15 behaviour. Board timing and the 16-bit audio path remain shared. These are experimental CPU profiles. Booting an actual ROM, period-correct speeds and full board fidelity require further hardware tests. Model selection currently lives in Scripts. A later OSD selector should change profiles on reset only.

For two 128 MiB SIMMs see the [Risc PC RAM compatibility notes](https://www.riscos.com/shop/products/121/index.php). Keep RISC OS 3.70 on 128 MiB. The 256 MiB trial needs a compatible Risc PC ROM such as 4.39. It refuses the known English 3.70 module layout. Other ROMs are unverified. Both 256 MiB paths require at least 320 MiB MemAvailable at preflight. RiscPC_RAMtest verifies both banks and VRAM with complementary patterns and saves RAMtest.log. It cannot certify OS compatibility.

For SSH, use `sh /media/fat/RiscPC.sh --model=600`, `--model=700`, `--model=StrongARM`, `--ram=128` or `--ram=256`. The 256 MiB trial is for StrongARM. Use `--ram-test` alone. Stop the previous session first.

### Performance and verification

On SA-110, a native branch that misses both hints can consult the four-way block set before returning to C. Warm-up entries survive competing targets, and some returns and branches need fewer host instructions. Run RiscPC_Start and leave the 640×480 256-colour desktop idle for two minutes after boot. Stop cleanly, then choose RiscPC_Result before starting another session. The three-window mean uses actual step counts and elapsed time from consecutive 30-second samples with no input and zero Poll delta. Synthetic benchmarks and HDMI acknowledgements measure different work.

CI checks all three decoders, 26/32-bit transitions, upper-bank code and table aliases, SD0, video, cursor and VRAM, as well as temporary and persistent disc writes. Pushes may reuse the verified v0.0.53 FPGA build if the design and generated inputs match. A manual workflow run compiles the FPGA from scratch.

## v0.0.53 — Live VIDC20 mode changes and faster StrongARM execution

[GitHub Actions build](https://github.com/sidkidd64/RiscPC_MiSTer/actions/workflows/icebird-fpga.yml) · [Deutsche Anleitung](firmware/START-DE.txt)

### Update from v0.0.50–52

Save your work, shut down RISC OS, wait for confirmation and select F12 → Stop desktop. Back up your writable boot disc and the files you replace. Copy RiscPC.sh and riscpc-desktop to the root of the MiSTer card and merge Scripts/RiscPC_*.sh into Scripts/. Keep your ROM, disks and RiscPC.rbf. The FPGA test card still says V0.0.50. Check for RiscPC v0.0.53 in games/RiscPC/RiscPC.log. See START-DE.txt for a fresh installation.

### What changes during a demo

The HPS detects changes to VIDC20 registers, palettes and DMA pages at runtime. Depth code 6 selects a 32-bit RGBx pixel. Blu's 240×352 mode uses 960 bytes per line. The HPS scales it to the existing 640×480 output and reduces colours to RGB332. Guest pixels retain their original precision. The scanout test covers page flips, writes behind the visible frame, DMA wrap and the return to VGA. Some programs which draw overscan data in a standard VGA mode still require RiscPC_Overscan.

### Measure on the DE10-Nano

Start RiscPC_Start, wait for !Boot and leave the 640×480 desktop in 256 colours without input for 90 seconds. Shut down and stop as above. Before restarting, run RiscPC_Result. It shows the last complete 30-second window and up to two recent windows without input. A window reaches 10 MIPS when steps ≥ 10,000 × elapsed milliseconds. Run full-screen software separately, as it can use the same video mode.

The A32 recompiler keeps guest registers across operations and follows short branches inside protected pages. The CPU also reduces the work for bank changes, FPA traps, SWI entry, exception returns and contiguous video writes. RISC OS still handles floating-point arithmetic. Guest interval reports FPA traps, VRAM block transfers and SWIs. The ROM-free QEMU tests check results and timing boundaries. Actual desktop speed requires a board measurement.

## v0.0.52 — Stereo mixing and desktop CPU performance

[GitHub Actions build](https://github.com/sidkidd64/RiscPC_MiSTer/actions/workflows/icebird-fpga.yml) · [Deutsche Anleitung](firmware/START-DE.txt)

### Install on v0.0.50 or v0.0.51

Save your work, shut RISC OS down and wait for confirmation. Choose F12 → Stop desktop and wait for the test card. Back up your writable boot disc, launcher, executable and scripts. On Windows, replace RiscPC.sh and riscpc-desktop in the root of the MiSTer SD card and merge Scripts/RiscPC_*.sh into Scripts/. Keep your ROM, drives and current RiscPC.rbf. The FPGA test card still shows V0.0.50. Check for RiscPC v0.0.52 in games/RiscPC/RiscPC.log after starting the new ARM executable. Fresh installations need the full build and the steps in START-DE.txt.

### Test on a DE10-Nano

1. Choose Scripts → RiscPC_Start. After !Boot has settled, leave the 640×480, 256-colour desktop alone for at least 65 seconds. Shut down and stop as above. Before launching anything else, choose Scripts → RiscPC_Result. It checks the last full Desktop window against 10,000 instructions per millisecond using the actual elapsed time and instruction count. For a quiet desktop sample look for input=0. Other full-screen applications at the same resolution also count, so measure them separately.
2. Save RiscPC.log and RiscPC.prev.log before the next start. Compare consecutive 30-second windows under the same conditions. The ROM-free benchmark and HDMI acknowledgements measure different things. Only a hardware run can confirm the desktop rate.
3. For ZeroG use the regular launcher for the drive containing your copy. With the optional Pouët collection use RiscPC_Pouet and open :5 → Demos → 2026 → ZeroG → !ZeroG. The older v0.0.51 diagnostic launcher uses a different binary. Note the total duration, pauses in the animation and any audio breakup. Save the Live, JIT interval and SD0 interval lines. Keep a backup of :4 even when :5 is mounted read-only.

### CPU changes and checks

The A32 recompiler handles signed register-offset halfword loads and adjacent word loads with a shared permission check. A stereo loop can stay in one block across its back edge. Stores through any guest alias revoke trust in translated code on the same physical 1 KiB RAM page. After the first write, the recompiler compares instruction snapshots until recompilation. Short branch stubs can link to their successors. Native code can run while an IRQ is masked, with the usual device deadlines and interpreter checks for FIQ, aborts and changes to interrupt masks. Guest clocks and the audio output rate are unchanged.

JIT interval reports watched blocks, revoked pages and instructions executed natively with an IRQ pending and masked. test_mix compares signed stereo accumulation, conditional loads, alignment and page boundaries with the interpreter. test_watch covers aliased writes, remaps and linked blocks. test_irq covers masked and unmasked interrupts in both addressing modes. These tests use synthetic guest programs and require no ROM or demos.

## v0.0.51 — Overscan text and faster SA-110 dispatch

[GitHub Actions build](https://github.com/sidkidd64/RiscPC_MiSTer/actions/workflows/icebird-fpga.yml) · [Deutsche Anleitung](firmware/START-DE.txt)

### Update from v0.0.50

Save your work, shut RISC OS down and wait for confirmation. Choose F12 → Stop desktop and wait for the test card. Back up the writable drive. On Windows, replace RiscPC.sh and riscpc-desktop in the root of the MiSTer SD card and merge Scripts/RiscPC_*.sh into Scripts/. Keep your ROM and disc images. The existing v0.0.50 FPGA still works and the card still reads V0.0.50. Check the v0.0.51 banner in games/RiscPC/RiscPC.log to identify the new ARM executable. Fresh installations also need _Computer/RiscPC.rbf from the full build and the setup in START-DE.txt.

### Test it on a DE10-Nano

1. Select Scripts → RiscPC_Start. Leave the settled 640×480, 256-colour desktop alone for at least 65 seconds. Shut down and stop as above, then select RiscPC_Result before starting another run. Save the last complete 30-second Desktop window including MIPS, input and ACK_fps. Repeat under load separately. Ten MIPS requires 300 million guest instructions in 30 seconds. The ROM-free benchmark and QEMU cannot establish the desktop rate.
2. Turn down the speakers first. RiscPC_Overscan selects a multisync monitor, automatic pitch detection and double live gain on the normal boot drive. Try Demos.!Rev06_96. Inspect thin strokes in the Party time index, scroll the page and return to VGA. Save RiscPC-Overscan.log. The new 768×288/8 path shortens repeated palette indices to make space for narrow strokes. Six distinct neighbouring pixels still cannot fit into five output pixels. Other modes keep their existing scaler.
3. For a comparison with your own Demos.hdf on read-only :5 use RiscPC_Demos. The older CPU path remains available through RiscPC_Burst. The normal audio mixer and guest clock rates are unchanged.

### CPU and tests

The A32 recompiler can track two successors at alternating branches, forward a register result, reuse valid condition flags and handle short forward skips inside a block. Linked RAM blocks still check the live instructions. The guest instruction counter excludes skipped words. Only live batches with idle devices may span both 100-step slices. An early exit restores the midpoint before a scalar access can start I/O. JIT interval reports these crossings as quiet. Pending input, IDE and floppy work retain the regular boundaries.

The test suite compares guest registers, flags, memory and the last fetched instruction with the reference interpreter. It covers alternating targets, changed RAM code, alias mappings, IRQ and keyboard timing. The scanout tests cover all 768 positions of an isolated pixel and its inverse, the second VRAM page, both output buffers and packed modes.

## v0.0.50 — Original Icebird artwork, desktop speed, sound and overscan

[GitHub Actions build](https://github.com/sidkidd64/RiscPC_MiSTer/actions/workflows/icebird-fpga.yml) · [Deutsche Anleitung](firmware/START-DE.txt)

### Update on DE10-Nano

Save your work, shut down RISC OS and wait for confirmation. Choose F12 → Stop desktop and wait for the process to finish. Back up your writable boot disc. Extract the DE10-Nano package on Windows and copy these files, merging directories and preserving Unix line endings.

| File in the full package | Destination on the SD card |
| --- | --- |
| RiscPC.rbf | _Computer/RiscPC.rbf |
| RiscPC.sh and riscpc-desktop | Root directory |
| Scripts/RiscPC_*.sh | Scripts/ |

**Replace the FPGA file this time.** Reload the core from the MiSTer main menu. The local card shows V0.0.50 and the original Icebird web artwork. The 320×240 ROM uses indexed colour and doubles each pixel in both directions. The original sprite retains the wordmark, shadow and colour palette.

Keep RISCOS.ROM and your ADFS discs in games/RiscPC/. An existing working installation needs no new image. For a fresh installation see START-DE.txt. The Windows setup programs require the adjacent Setup directory. Supply your own ROM. Leave Source on Auto, USB input and Sound on in the OSD.

### Pick a launch script

| MiSTer Scripts entry | What to test |
| --- | --- |
| RiscPC_Start | Standard VGA desktop on writable :4 using HD4-46.hdf if present, otherwise HD4.hdf. Check lowercase input, Caps Lock and its LED. |
| RiscPC_Demos | Same :4 plus read-only Demos.hdf on :5 at normal volume. Play Blu and the Yelling Jam invitation. |
| RiscPC_Overscan | Boot disc :4 only. Try Demos.!Rev06_96 and return to VGA. Lower the speaker volume first. This profile selects a multisync monitor, automatic scanline detection and 2× live audio gain. |
| RiscPC_Result | Read the last complete desktop measurement after stopping and before starting another run. |
| RiscPC_Editors | Separate writable Editors.hdf on :4. |
| RiscPC_Burst | Standard boot disc with the older burst CPU for comparison. |
| RiscPC_Benchmark | CPU workload and checksum comparison without discs. |
| RiscPC_Wait | Manual core selection within 120 seconds. |
| RiscPC_Stop | Cancel a pending launch or stop the session after shutting the guest down. |

Start from the MiSTer main menu. If the launcher stays in the menu, select Computer → RiscPC manually within 120 seconds. Loading the core alone shows the local test card. Shut RISC OS down and confirm before F12 → Stop desktop at the end of each run.

### Read the results

Use games/RiscPC/RiscPC.log for the current session. On stop, the two demo launchers also save the final log segment to RiscPC-Demos.log and RiscPC-Overscan.log respectively. Each new session with the same profile replaces its previous copy. Preserve the files before repeating a test.

* **CPU** — Short linked blocks can share an ARM stack frame. The native path still checks guest state, mappings, modified code, events and the instruction budget. Leave the settled 640×480 8bpp desktop running for at least 65 seconds. Compare the last complete 30-second window under the same conditions. The target is 300 million guest instructions per window. Boot and synthetic benchmark peaks measure different workloads.
* **Keyboard** — The volatile CMOS starts with NoCaps. Guest LED commands remain authoritative. No boot files are edited.
* **Sound** — The SD0 path checks whether the mixer is still rewriting a bank before copying stereo data. It smooths the edges of gaps. SD0 interval reports peak levels before gain, clipping, late refills, forced snapshots, gaps and output drops. The boot sound keeps its original gain. From a foreground session, use sh /media/fat/RiscPC.sh --overscan to test the same video profile at normal gain. The independent --gain=1, --gain=2 and --gain=4 options control live audio.
* **Compact video** — At 320×256 in 4 or 16 colours the HPS sends a packed 640×256 plane to the FPGA. The maximum transfer drops from 308224 to 82176 bytes per frame before skipping unchanged data. The Live line reports output=packed. At 16 colours the cursor uses the nearest available pen, as in 640×256. At 256 colours the standard indexed scaler remains active.
* **Video** — Overscan requests monitor type 1, keeping HDMI at 640×480. If the guest stays in 640×480 or 320×240 indexed colour while drawing wider rows, a bounded scan compares adjacent lines before selecting 768×288 or 384×288. This experimental fallback affects presentation only. Capture HDMI pitch, HDMI VIDC20 and HDMI DMA when reporting a failure. The default VGA profile leaves this inference off.

Synthetic ARM and FPGA tests exercise the data paths. Real demo behaviour and sustained throughput must be checked on the DE10-Nano.

## v0.0.49 — Faster ARM translation, mode changes and demo audio

[GitHub Actions build](https://github.com/sidkidd64/RiscPC_MiSTer/actions/workflows/icebird-fpga.yml) · [Deutsche Anleitung](firmware/START-DE.txt)

### Install on the original DE10-Nano

Save your work and shut RISC OS down. After confirmation use F12 → Stop desktop, or Ctrl+C for a foreground session. Wait for the process to exit. Back up your writable disc. Unpack the DE10-Nano ZIP in a new directory. Keep the v0.0.48 FPGA if installed. Its test card still shows V0.0.48. The new HPS banner in RiscPC.log identifies v0.0.49.

| Package files | Destination |
| --- | --- |
| RiscPC.rbf (identical hardware design to v0.0.48) | /media/fat/_Computer/ |
| RiscPC.sh and riscpc-desktop | /media/fat/ |
| Scripts/RiscPC_*.sh | /media/fat/Scripts/ |

Merge the scripts into your existing directory and keep their Unix line endings. Leave your RISCOS.ROM and ADFS images under /media/fat/games/RiscPC/. Systems running v0.0.46 through v0.0.48 need no disc conversion. For a fresh disc, keep Setup beside RiscPC-Setup.cmd or RiscPC-Editors.cmd on Windows x64, review the download conditions and copy the resulting HD4.hdf or Editors.hdf to games/RiscPC. The ZIP includes no ROM or third-party application archives. Use trusted software and copies of your discs.

### Launch, test and stop

Open Scripts from the MiSTer main menu. Run RiscPC_Start for the desktop or RiscPC_Demos to include the second drive. Leave Source on Auto, USB input and Sound on. After the V0.0.48 card, the HPS boots RISC OS 3.70 at 640×480 with 256 colours on the standard !Boot disc.

| Script | Action |
| --- | --- |
| RiscPC_Result | Reads the last completed 30-second window in the current RiscPC.log. Safe to use after stopping. |
| RiscPC_Benchmark | Runs the new CPU then the v0.0.47 burst path with the same workload. No ROM or drive needed. |
| RiscPC_Start | Starts with writable :4 using HD4-46.hdf if present, otherwise HD4.hdf. |
| RiscPC_Demos | Adds Demos.hdf as read-only :5 to the normal boot disc. |
| RiscPC_Editors | Boots only Editors.hdf as writable :4. This separate volume is different from the older Editor.hdf transfer disc. |
| RiscPC_Burst | Starts the regular disc with the v0.0.47 CPU path. |
| RiscPC_Wait | Gives you 120 seconds to select Computer → RiscPC manually. |
| RiscPC_Stop | Cancels a pending launch or asks the session started by Scripts to exit. |

The launcher asks [MiSTer Main](https://github.com/MiSTer-devel/Main_MiSTer/blob/61378e4bd003eb9827ca513c6fcc21ae58c302a3/input.cpp#L6253) to load the bitstream from MENU. If the menu stays open, select Computer → RiscPC manually within 120 seconds. It starts the HPS program once the expected core name appears. The HPS checks the hardware heartbeat before writing to DDR. No SSH, permanent startup service, bootcore change or custom Main is required. Loading just the bitstream shows the local test card. CPU, storage and RISC OS run in the companion process.

**Save and shut RISC OS down first.** After guest confirmation choose F12 → Stop desktop. Wait for the local card and process exit before changing media, restarting or switching cores. The stop action requests host shutdown and cannot save unsaved guest documents. The HPS also stops publishing if the link is lost. A core switch may begin before Linux reports the new name, so always stop first.

### How to check the desktop target

1. Start RiscPC_Start. Leave the 640×480 256-colour desktop alone for at least 65 seconds after !Boot completes. Shut down and stop as above. Open Scripts → RiscPC_Result before starting another session.
2. Repeat with typical window movement or drawing for a separate active result. A 30-second average of 10 MIPS means 300 million guest instructions. Use the same workload when comparing versions.
3. Save games/RiscPC/RiscPC.log before the next start. It rotates to RiscPC.prev.log at about 512 KiB and on startup. A clean stop ends with `HPS exit=0`. Every `Desktop window` line starts counting after the Wimp starts and resets on leaving 640×480×8. A full-screen application in the same mode will also count. The HPS cannot identify the foreground application from the video registers.
4. The separate RiscPC_Benchmark runs 3 × 20 million steps per engine with checksum `02ffba6c` and writes Benchmark.log. It runs with video, sound and the guest OS absent. Use the desktop windows for the 10 MIPS target. QEMU is for correctness checks.

### CPU and cache

The Cortex-A9 translator keeps 16,384 block tags in four-way sets and packs generated code into an 8 MiB pool. It reuses hot successors, re-enters translation after decoded branches and executes short back edges within the existing timer budget. The emitter handles more PC-relative operations, shifts, carry arithmetic and multiplies. Each fetch, read and write table now has 256 grants. Every native entry checks the fetch permission and validates the live RAM instructions or the immutable ROM backing pointer. Stores targeting the current code, translation tables, VRAM and devices retain their existing observable paths. Only one thread runs the CPU. Executable pages are writable only during publication, with execution permission removed.

`Live` reports MIPS over roughly two seconds. `burst` includes all accelerated instructions. `native` is the translated subset. `JIT interval` shows new builds, evictions, modified blocks, guarded exits and matching successor hints. The count of links includes lookups that may fail a subsequent permission or budget check. `ACK_fps` counts display acknowledgements.

### Testing demos

Start !Rev06_96 from Demos on the boot disc. Watch the change to full screen and the return to the desktop. For Blu and Yelling Jam on Demos.hdf use RiscPC_Demos. For a bad image save a photo, `HDMI VIDC20`, `HDMI DMA` and any `HDMI blank` lines. The HPS handles DRAM sources and VRAM scrolling, wraps and repeated rows. The HDMI link keeps its existing timing. Scaled 16/32-bit sources are quantized to RGB332 on the indexed link. No per-title mode is forced.

Live audio buffers 40 ms, catches up on short guest IRQ delays and host stalls, and ramps around actual gaps. `SD0 interval` shows missed audio frames, FIFO gaps, dropped transport frames and the longest host tick in microseconds. The 16-bit guest path and 48 kHz transport remain enabled. Demos that outrun the emulated CPU can still break up.

For diagnostics, load RiscPC and start `sh /media/fat/RiscPC.sh` in the foreground. Add `--decoded` to isolate the native engine, `--burst` to try the older execution path or `--reference` for the scalar interpreter. Never run two sessions together. The CI suite compares CPU state with the interpreter, tests synthetic screen changes and delayed audio, and simulates the FPGA link. Individual demos and board speed still need a real MiSTer test.

## v0.0.48 — Cortex-A9 code generation and launch from MiSTer Scripts

[GitHub Actions build](https://github.com/sidkidd64/RiscPC_MiSTer/actions/workflows/icebird-fpga.yml) · [Deutsche Anleitung](firmware/START-DE.txt)

### Install on the original DE10-Nano

Save your work, shut RISC OS down, wait for confirmation and stop the previous process with Ctrl+C. Back up your writable disc. Unpack the DE10-Nano ZIP in a new directory. Update all of these files together on the MiSTer SD card.

| Package files | Destination |
| --- | --- |
| RiscPC.rbf | /media/fat/_Computer/ |
| RiscPC.sh and riscpc-desktop | /media/fat/ |
| Scripts/RiscPC_*.sh | /media/fat/Scripts/ |

Merge the scripts into your existing directory and keep their Unix line endings. Leave your RISCOS.ROM and ADFS images under /media/fat/games/RiscPC/. Existing 0.0.46 and 0.0.47 systems need no disc conversion. For a fresh disc, keep Setup beside RiscPC-Setup.cmd or RiscPC-Editors.cmd on Windows x64, review the download conditions and copy the resulting HD4.hdf or Editors.hdf to games/RiscPC. The ZIP includes no ROM or third-party application archives. Use trusted software and copies of your discs.

### Launch, test and stop

Open Scripts from the MiSTer main menu. Run RiscPC_Benchmark while the desktop is stopped. Then run RiscPC_Start. Leave Source on Auto, USB input and Sound on. After the V0.0.48 card, the HPS boots RISC OS 3.70 at 640×480 with 256 colours on the standard !Boot disc.

| Script | Action |
| --- | --- |
| RiscPC_Benchmark | Runs the new CPU then the v0.0.47 burst path with the same workload. No ROM or drive needed. |
| RiscPC_Start | Starts with writable :4 using HD4-46.hdf if present, otherwise HD4.hdf. |
| RiscPC_Demos | Adds Demos.hdf as read-only :5 to the normal boot disc. |
| RiscPC_Editors | Boots only Editors.hdf as writable :4. This separate volume is different from the older Editor.hdf transfer disc. |
| RiscPC_Burst | Starts the regular disc with the v0.0.47 CPU path. |
| RiscPC_Wait | Gives you 120 seconds to select Computer → RiscPC manually. |
| RiscPC_Stop | Cancels a pending launch or asks the session started by Scripts to exit. |

The launcher asks [MiSTer Main](https://github.com/MiSTer-devel/Main_MiSTer/blob/61378e4bd003eb9827ca513c6fcc21ae58c302a3/input.cpp#L6253) to load the bitstream from MENU. If the menu stays open, select Computer → RiscPC manually within 120 seconds. It starts the HPS program once the expected core name appears. The HPS checks the hardware heartbeat before writing to DDR. No SSH, permanent startup service, bootcore change or custom Main is required. Loading just the bitstream shows the local test card. CPU, storage and RISC OS run in the companion process.

**Save and shut RISC OS down first.** After guest confirmation choose F12 → Stop desktop. Wait for the local card and process exit before changing media, restarting or switching cores. The stop action requests host shutdown and cannot save unsaved guest documents. The HPS also stops publishing if the link is lost. A core switch may begin before Linux reports the new name, so always stop first.

### Measuring performance

Read games/RiscPC/Benchmark.log and games/RiscPC/RiscPC.log. The latter rotates to RiscPC.prev.log at about 512 KiB and on startup. A clean menu shutdown ends with `HPS exit=0`. Both benchmark paths execute the same 3 × 20 million timed guest instructions after warm-up, checking PC, SP, registers and RAM checksum `02ffba6c`. Compare the first PASS line with the second. The target is 10 MIPS on a real board. Desktop throughput, audio load and display acknowledgements are measured separately. QEMU verifies behaviour and cannot predict board speed.

The default CPU combines a bounded A32 translator with a decoded instruction cache and the full RPCEmu interpreter. Hot blocks fit within one 1 KiB permission region. Every entry rechecks the grant and live instruction words. Data accesses check current permissions and leave tracked VRAM, page-table writes, I/O and code aliases to the existing memory paths. Generated code is writable during publication and executable afterwards. The decoded path takes over if executable storage is unavailable. The fixed timer and exception boundaries remain in place. Live `burst` includes all accelerated instructions, `native` is the translated subset and `blocks` is cumulative. In native 640×480 indexed video, changes are tracked independently for both banks including old and new cursor areas.

For SSH diagnostics, load RiscPC and run `sh /media/fat/RiscPC.sh` in the foreground. Add `--decoded` for cached decoding only, `--burst` for the older path or `--reference` for the scalar interpreter. Each accepts `--benchmark` without a ROM or loaded core. Direct launches still accept `--no-boot`, `--uk`, `--editors` and an optional demo filename. Never run two desktop sessions at once.

### Verification

The build checks 26-bit and 32-bit execution, aliases, modified instructions, IRQs, SWIs, stereo SD0, 1,024 scanout frames, IDE write protection, a synthetic Wimp desktop, menu process management and the FPGA command ring under DDR backpressure. Quartus must report nonnegative timing slack. The test guest needs no RISC OS files. Real board performance, automatic loading with your version of Main, the editors and individual demos still need hardware tests.

## v0.0.47 — StrongED, the RiscPC bell and faster ARM execution

[Build for DE10-Nano](https://github.com/sidkidd64/RiscPC_MiSTer/actions/workflows/icebird-fpga.yml) · [Test installation media](https://github.com/sidkidd64/RiscPC_MiSTer/actions/workflows/icebird-media.yml)

For the original DE10-Nano, your own RISC OS 3.70 ROM and an ADFS hard disc. The desktop uses 640×480 with 256 colours. The guest has 128 MiB of RAM and 2 MiB of VRAM. Keep backups before testing. Shut down from RISC OS, wait for confirmation, then press Ctrl+C in SSH. Wait for the process to exit before switching media or cores.

### Update an existing v0.0.46 or v0.0.46b system

Extract the ZIP into a new Windows x64 folder and keep the Setup subfolder. Copy the following files from the same package. Use the regular launcher again after the sound test versions.

| File | Destination |
| --- | --- |
| RiscPC.rbf | /media/fat/_Computer/ |
| RiscPC.sh and riscpc-desktop | /media/fat/ |
| Editor.hdf, generated below | /media/fat/games/RiscPC/ |

Keep your existing RISCOS.ROM and discs in /media/fat/games/RiscPC/. The launcher prefers HD4-46.hdf over HD4.hdf for writable drive **:4**. Leave both files in place. Skip setup and --upgrade if you already have the working v0.0.46 desktop. Reload Computer → RiscPC, check **V0.0.47** on the test card, select Source → Auto, USB input → On and Sound → On, then close F12. The FPGA protocol is still RPC46. Check the v0.0.47 banner in SSH as well.

### Install StrongED without replacing the boot volume

1. On Windows run **RiscPC-Update.cmd**, review the download conditions and type **j**. It downloads the two original [StrongED releases](https://stronged.iconbar.com/) and [!System](https://www.riscosopen.org/zipfiles/platform/common/PlingSystem.zip) for personal use. It verifies both editor ZIP hashes, the exact CallASWI module hash and the resulting FileCore files. Allow space for a 128 MiB transfer image plus the downloads. Existing images are never overwritten.
2. Copy the new **Editor.hdf** to the directory above. With the desktop stopped, run the commands below over SSH. Verify **IDE :5 read-only**.

```sh
sh /media/fat/RiscPC.sh --selftest &&
sh /media/fat/RiscPC.sh --check-ide Editor.hdf &&
sh /media/fat/RiscPC.sh Editor.hdf
```

3. Open drive :5 (Editor47). Drag the entire **Editor47** folder to the root of drive :4. Keep !StrED_cfg beside !StrongED. Avoid merging with an existing folder. Start **:4.$.Editor47.!StrongED** from the copy. The old copy under Apps is unchanged. Create a text file, save it in Documents and reopen it.
4. The 4.70a22 loader ensures CallASWI 0.20 is available on 3.70 before the original HeapSort32 check. The module lives inside the app. No !System files are replaced. If the editor still fails, record the exact message. After a clean guest restart, copy **Stable** from :5 to :4 and try the original 4.69f14 in its own session. Both editions require the usual !Boot environment.
5. Shut down as described above. Next time, omit Editor.hdf. The copied editor stays on :4.

### Test a demo disc

Use a copy of a raw ADFS HDD with 512-byte sectors and a valid FileCore boot block. Replace Demos.hdf with the actual name and quote names containing spaces. Drive **:5** is read-only. Copy a demo to :4 if it needs to save settings.

```sh
sh /media/fat/RiscPC.sh --check-ide Demos.hdf &&
sh /media/fat/RiscPC.sh Demos.hdf
```

### Compare speed and sound

Run these separately while the desktop is stopped. The benchmark uses three timed runs of 20 million synthetic guest instructions each, including ROM/RAM transitions, small pages, stack operations and conditional execution. It does not open a ROM, FPGA or HDD. Both paths must report **checksum=02ffba6c**. The second command disables the new instruction grouping. Both paths use the updated MMU cache.

```sh
sh /media/fat/RiscPC.sh --benchmark
sh /media/fat/RiscPC.sh --reference --benchmark
sh /media/fat/RiscPC.sh --sound-test
sh /media/fat/RiscPC.sh
```

- Compare **Live MIPS** on the same board and workload. The counter uses actual guest steps and monotonic time. **burst** is the percentage handled by the grouped interpreter. **ACK_fps** counts FPGA presentations including repeated images. A fast synthetic result cannot establish desktop or demo throughput. Use **--reference** before a disc name to diagnose regressions.
- Grouped execution ends at timer and trace boundaries. It uses live opcode words, checks the current 1 KiB permission grant and delegates exceptions, devices, page-table writes and unusual encodings to the full decoder. The tracer keeps its own instruction path.
- The v0.0.46b bell uses speaker voice 1 and 16-bit guest audio. SD0 takes a coherent bank after in-place conversion. At boot look for **serial16=1**, **source_Hz=20833**, **output_Hz=48000** and **gaps=0**. Start at low volume. The separate sound test plays 500 Hz left, then 1 kHz right.
- Other options include **--uk**, **--no-boot**, **--rom-only** and **--colours**. Diagnostic messages can include guest filenames and error text. Remove private details before sharing logs.

### New installation only

Run **RiscPC-Setup.cmd** on Windows x64 to make a new 128 MiB HD4.hdf with [Universal Boot](https://www.riscos.com/ftp_space/generic/uniboot/index.htm), the corrected Apps.!StrongED and [SparkFS](https://www.davidpilling.com/wiki/index.php/SparkFS). Review the [personal download conditions](https://www.riscos.com/ftp_space/370/index.htm). Copy it alongside your own RISCOS.ROM. Existing v0.0.45 installations can follow the v0.0.46 copy-only migration instructions in the repository. The archive contains the portable Python runtime, its licence, source code and a blank fallback disc. No ROM, application archives or personal data are included.

## v0.0.46 — Native Mode 28 with !Boot and buffered stereo

[Build for DE10-Nano](https://github.com/sidkidd64/RiscPC_MiSTer/actions/workflows/icebird-fpga.yml) · [Test UniBoot and the Windows installer](https://github.com/sidkidd64/RiscPC_MiSTer/actions/workflows/icebird-media.yml)

The RISC OS 3.70 Universal Boot VRAM profile normally asks for 800×600. This build sets the original PreDesk screen profiles to **WimpMode 28** (640×480, 256 colours), keeps !Boot enabled, and leaves the ROM and other startup files alone. Existing images need a one-time migration to change those preferences. Physical hardware and individual ROMs require testing.

### Updating from v0.0.45

1. Shut down RISC OS, wait for confirmation, then press Ctrl+C in SSH. Back up your files. Allow **at least 128 MiB plus filesystem overhead** on the MiSTer SD card for the extra copy.
2. Extract the ZIP and replace **all three** files in the table below. Keep your existing HD4.hdf and ROM in place.
3. While the desktop is stopped, run this once in a root SSH session. No Windows reinstall is needed.

```sh
sh /media/fat/RiscPC.sh --upgrade
```

Wait for **PASS: verified Mode 28 copy**. This command only prepares the new image, it does not boot the computer. It opens HD4.hdf read-only, checks the generated 128 MiB FileCore layout and looks for the original VRAM and NoVRAM files in !Boot.RO370Hook.Boot.PreDesk.Configure and the corresponding Choices.Boot directory. It changes only matching stock profiles in the copy and verifies every byte before publishing **HD4-46.hdf**. It refuses to overwrite an existing target. Custom preferences are preserved. Leave the session running until the command exits.

The launcher automatically uses HD4-46.hdf for :4 whenever present. Subsequent guest writes go to this copy. To return to the original, shut down and move HD4-46.hdf elsewhere. Back up any files created on the copy first. If conversion fails, keep the original safe and use `--no-boot` for diagnosis. Do not run setup over an existing disk.

### Files to copy

| File | MiSTer destination |
| --- | --- |
| RiscPC.rbf | /media/fat/_Computer/ |
| riscpc-desktop and RiscPC.sh | /media/fat/ |
| Your raw RISC OS 3.70 RISCOS.ROM and HD4.hdf | /media/fat/games/RiscPC/ |
| Optional raw second ADFS hard disc, e.g. Demos.hdf | /media/fat/games/RiscPC/ |

### Fresh Windows x64 setup only

Unzip into a new writable directory, keeping the Setup subfolder. Run **RiscPC-Setup.cmd**, review the terms and type **j**. No separate Python or Quartus installation is needed. The script downloads the original archives and verifies their SHA-256 digests, builds a new 128 MiB Icebird ADFS HD4.hdf and reads it back. The two Mode 28 profiles are installed automatically. Do not run --upgrade on this new image. The minimal offline Fallback/Blank.hdf contains only a Desktop command and empty folders.

The personal image includes [Universal !Boot](https://www.riscos.com/ftp_space/generic/uniboot/index.htm) for your existing ROM, [StrongED](https://stronged.iconbar.com/) 4.70a22 under Apps with selected modes that fit ADFS filename and directory limits, and [SparkFS](https://www.davidpilling.com/wiki/index.php/SparkFS) 1.46 under Tools. Review the [personal download conditions](https://www.riscos.com/ftp_space/370/index.htm). Trusted local UniBoot.zip, StrongED.zip and SparkFS.zip in Setup take precedence and bypass the download hashes. The embedded CPython runtime includes its licence. Never upload your ROM or private images.

### Start and test

Reload **Computer → RiscPC** and check **V0.0.46** on the test card. In F12 choose **Source → Auto**, **USB input → On**, **Sound → On**. Close the menu, set low volume and run in SSH.

```sh
sh /media/fat/RiscPC.sh --selftest &&
sh /media/fat/RiscPC.sh --sound-test &&
sh /media/fat/RiscPC.sh
```

The two-second test plays a 500 Hz tone on the left and 1 kHz on the right. The normal start plays the guest's own PCM. Expect **RPC46 heartbeat OK**, **Boot=on**, **screen=640x480/8 output=native** and ongoing ACKs. Verify the desktop and open the Icebird drive. To stop, shut down in RISC OS and wait for confirmation before Ctrl+C in SSH. Wait for the process to finish before changing cores or media.

Use `sh /media/fat/RiscPC.sh Demos.hdf` instead of the last command for a read-only :5 alongside writable :4. Choose the second image at startup. Use raw ADFS HDDs with 512-byte sectors and a valid FileCore boot block. The emulated CMOS is reset at each launch. Other launcher options are `--check-ide Demos.hdf` to test both boot blocks, `--no-boot` to skip !Boot while keeping :4, `--rom-only` for no drives, `--uk` for raw key codes instead of DE translation, and `--colours` for the VGA chart. The optional riscpc-live animation is separate.

### Diagnostics

- **screen** reports decoded guest geometry. **output=scaled** uses a 640×480 indexed preview of alternate VRAM modes. 16/32-bit colour is approximated with RGB332. Native Mode 28 remains pixel-for-pixel. During blanking after a valid frame the HPS keeps sending black frames so input and audio stay connected. Look for HDMI blank or HDMI VIDC20 lines. ACK_fps includes repeated frames.
- Boot audio uses up to 320 ms of prebuffering, normal desktop playback targets 32 ms. **PCM_starved** counts late source slots. **PCM_gaps** counts playback FIFO underruns. Delayed interrupts may raise the first without audible gaps. Check **SD0 first 100ms**, **PCM_queued** and **PCM_late**. Only 16-bit guest DMA is supported.
- **IDE** counts sector reads/writes/errors. **errors** counts Wimp_ReportError calls. The first eight reports print a bounded excerpt. Check the log for private information before sharing it.
- Automated tests exercise the actual installer files, a copy-only upgrade, a synthetic ARM guest, monitor transitions, 208-frame DMA with delayed IRQs and MiSTer RTL. They do not contain or boot your commercial ROM.

## v0.0.45 — Two ADFS drives, German keyboard, stereo sound

[Build the DE10-Nano package](https://github.com/sidkidd64/RiscPC_MiSTer/actions/workflows/icebird-fpga.yml) · [Test the Windows installer](https://github.com/sidkidd64/RiscPC_MiSTer/actions/workflows/icebird-media.yml)

This experimental core targets the original DE10-Nano and the English RISC OS 3.70 ROM. It combines an SA-110 interpreter on the HPS, 128 MiB of RAM and 2 MiB of VRAM with MiSTer video, input and sound. The local test card has a pixel-art redraw of the green acorn and the RiscPC case badge. The F12 menu keeps the Icebird Edition scroll.

### Windows setup

1. Unzip the entire package on your Windows x64 PC in a new writable folder. Keep the **Setup** subfolder next to **RiscPC-Setup.cmd**. No installation of Quartus or Python is needed.
2. Run **RiscPC-Setup.cmd**. Review the download terms and type **j** to build your personal **HD4.hdf**. The script downloads the original archives, checks their SHA-256 digests and creates a new 128 MiB FileCore disc named **Icebird**. It reads back both maps, the directories and every file with its load and execution addresses. It refuses to overwrite an existing image. The ROM stays separate. Never upload your ROM or personal disc to the repository.
3. Stop the previous sender and back up your files. Copy these items to the SD card. Use a copy of your own trusted BINARY RISC OS 3.70 ROM and make backups of both disc images before testing. Only the first drive accepts writes.

| File | Destination on MiSTer |
| --- | --- |
| RiscPC.rbf | `/media/fat/_Computer/RiscPC.rbf` |
| riscpc-desktop and RiscPC.sh | `/media/fat/` |
| HD4.hdf and your RISCOS.ROM | `/media/fat/games/RiscPC/` |
| Optional second hard disc, e.g. Demos.hdf | `/media/fat/games/RiscPC/` |

### Starting and stopping

Reload **Computer → RiscPC**, check **V0.0.45** on the test card, then choose **Source → Auto**, **USB input → On** and **Sound → On** in F12. Close the menu. Start with low speaker volume. In an SSH session as root, run the tests and then start the desktop.

```sh
sh /media/fat/RiscPC.sh --selftest &&
sh /media/fat/RiscPC.sh --sound-test &&
sh /media/fat/RiscPC.sh
```

The two-second colour chart test plays 500 Hz on the left and 1 kHz on the right. It exercises synthetic DMA without the ROM. Normal startup uses **only guest sound**. Look for the RPC45 heartbeat, IDE :4 commands, a VGA desktop and rising PCM_nonzero if the guest plays sound. Try saving a file from !Edit to **ADFS::Icebird.$.Documents**. Shut down from RISC OS and wait for confirmation before pressing **Ctrl+C** in SSH. Wait for the process to finish before changing cores, unplugging storage or starting another session. Reboot and check that the file can be opened.

For a second drive, start with the following command instead. Use quotes around paths containing spaces. Omit the argument on the next launch to detach the disc.

```sh
sh /media/fat/RiscPC.sh Demos.hdf
```

Drive **:4** is read/write and **:5** is read-only. Choose the second image at startup. There is no live hot-swap. Use trusted raw ADFS hard-disc images with 512-byte sectors, 1–16 heads and a valid FileCore boot block, optionally with a 512-byte prefix. Compressed archives, host directories and floppy images cannot be mounted this way. The guest ROM decides which filesystem versions and sizes it can read. A demo may require a different screen mode, CPU speed or write access. Copy such a demo to :4 before trying it.

### What the installer supplies

- **$.!Boot** from [Universal Boot](https://www.riscos.com/ftp_space/generic/uniboot/index.htm) provides the disc-based startup files for your existing ROM. Review the [personal download conditions](https://www.riscos.com/ftp_space/370/index.htm).
- **$.Apps.!StrongED** and **!StrED_cfg** from [StrongED](https://stronged.iconbar.com/) 4.70a22 include a selection of editing modes. Some optional modes, tools and fonts exceed the 10-character names or 77 entries per directory supported here. The original ZIP remains in Setup.
- **$.Tools.!SparkFS** comes from [David Pilling's full 1.46 distribution](https://www.davidpilling.com/wiki/index.php/SparkFS). Open the Tools folder and double-click !SparkFS. Actual application and module compatibility needs testing in the guest.
- For manual installation place trusted RISC OS ZIPs in **Setup** as **StrongED.zip**, **SparkFS.zip** and **UniBoot.zip**. These local overrides are checked for structure and CRC but bypass the automatic download hashes. Keep the archives intact to retain ARC0 metadata. The Windows runtime is the [CPython 3.14.9 embedded package](https://www.python.org/downloads/release/python-3149/) with its licence in Setup/runtime.
- For a minimal offline test, copy **Fallback/Blank.hdf** as **HD4.hdf** only if you have no existing HD4.hdf. This disc contains a short Desktop boot command and empty folders. The full installation is only created on your computer.

### Diagnostics

| Argument to `sh /media/fat/RiscPC.sh` | Function |
| --- | --- |
| `--check-ide Demos.hdf` | Verify both boot blocks through the emulated PIO data port without issuing a sector write |
| `--no-boot` | Keep :4 mounted but skip its !Boot startup sequence |
| `--rom-only` | Boot without either drive |
| `--uk` | Pass raw UK scan codes to the guest, useful for games and guest keyboard drivers |
| `--colours` | Run the VGA chart until Ctrl+C |

The launcher copies the sender into a unique temporary directory for each run. Its direct command line is `riscpc-desktop [--uk] [--mono] [--hd4 FILE [--hd5 FILE] [--no-boot]] ROM`. The optional **riscpc-live** is a separate RGB565 animation.

The default DE adapter maps physical ISO QWERTZ keys for a UK guest. Test **Yy Zz ÄÖÜ äöü ß @ [] {}** and Caps Lock in !Edit. Symbols translated via UK combinations or decimal Alt codes are taps. Latin-1 has no euro sign. PS/2 command ED controls the lock LEDs through MiSTer. Check the low bit of `leds` for Caps Lock. LED support also depends on the physical keyboard and MiSTer Main.

### Engineering notes

The primary IDE channel emulates 16-bit PIO with CHS and LBA28, interrupt delivery and a read-only secondary drive. The host opens only explicitly selected regular images, locks them and flushes completed write commands. CMOS is recreated in memory on every launch. The default profile selects Mode 28, IDE drive count, ADFS :4 and Boot when a disk is mounted, plus Loud and the 16-bit sound DAC.

The live ARM path reduces per-instruction tracing and accelerates scalar operations and LDM/STM within a single MMU permission region. Device accesses and translation table writes retain the checked path. The earlier headless tracer remains separate. Compare MIPS under similar workloads with v0.0.44. The 60 Hz ACK counter includes repeated frames.

Stereo SD0 buffers feed a signed PCM ring at 0x34010000. The FPGA prebuffers samples and plays them at 48 kHz. The upper half of the publication register carries the audio position, session and lock LEDs. Earlier logarithmic sound formats are silent. Check `IDE=reads/writes/errors`, `PCM_nonzero`, `PCM_starved` and `PCM_late` in Live lines. Report any STOP lines together with the last IDE commands. CI tests synthetic guests under QEMU, image creation and readback, PCM, locks, DDR stalls, video, input and Quartus timing. Actual ROM behaviour, audio and speed require the DE10-Nano.

## v0.0.44 — 640 × 480 desktop in 256 colours

[Build the matching DE10-Nano package on GitHub Actions](https://github.com/sidkidd64/RiscPC_MiSTer/actions/workflows/icebird-fpga.yml)

This version starts the RiscPC with Mode 28 selected in volatile CMOS. It targets the English RISC OS 3.70 ROM on an original DE10-Nano running stock MiSTer Linux. The HPS runs the SA-110 interpreter with 128 MiB of guest RAM and 2 MiB of VRAM. Supply your own trusted, raw little-endian ROM. It stays local and unchanged.

1. Stop the previous sender with **Ctrl+C**. Back up the old files outside the core folders. Extract **RiscPC-v0.0.44-DE10-Nano** and replace **both** `/media/fat/_Computer/RiscPC.rbf` and `/media/fat/riscpc-desktop`. The two programs in the package share a lock. The optional `riscpc-live` animation runs separately.
2. Reload **Computer → RiscPC**. Check **V0.0.44** on the test card, select **Source → Auto** and **USB input → On** in F12 and close the menu.
3. Run this in a root SSH session. Adjust the ROM path if necessary.

```sh
cp /media/fat/riscpc-desktop /tmp/riscpc-desktop &&
chmod +x /tmp/riscpc-desktop &&
/tmp/riscpc-desktop --selftest &&
/tmp/riscpc-desktop /media/fat/games/RiscPC/RISCOS.ROM
```

Look for `RPC44 heartbeat OK`, `HDMI VIDC20 640x480 8bpp`, `FPGA ACK` and `Wimp ready`. Earlier monochrome frames or a temporarily black screen are possible. Once the desktop has settled, check for `screen=640x480/8`, T0 near 100 Hz, flyback near 60 Hz and ACK close to 60 fps. ACK counts repeated frames too. Compare idle MIPS with v0.0.43 and try dragging a window in !Draw. The mouse buttons are Select, Menu and Adjust from left to right. F12 remains reserved for MiSTer.

**Stop with Ctrl+C before changing cores or starting another test.** Guest edits are volatile. There is no mass storage or audio output yet. Keep the last Live or STOP lines if a test fails.

### Optional checks

- `/tmp/riscpc-desktop --colours` displays 16 rows of 16 colours using the complete VGA path without a ROM. Stop it with Ctrl+C before starting the desktop.
- `/tmp/riscpc-desktop --mono /media/fat/games/RiscPC/RISCOS.ROM` restores the previous boot configuration for this run, including the 640 × 256 desktop and 50 Hz guest flyback.
- The new sender checks the MiSTer core name, DDR window and advancing RPC44 heartbeat. Mixing versions will fail the handshake. No Quartus installation is needed on the target.

### Boot and scanout

The emulator sets VGA monitor type 3, MouseStep 2, the numbered [Mode 28](https://www.riscos.com/support/users/userguide3/book3b/book3_17.html) and the [CMOS checksum](https://www.riscos.com/support/developers/prm/cmos.html). It selects startup language 10 only if the expected WindowManager and Desktop module headers match the target ROM layout. Other layouts use the Supervisor prompt detector and one-shot keyboard sequence. No guest code is patched. Only testing with the actual ROM can establish compatibility.

The FPGA reads 8-bit pixels from DDR at 0x34100000 and 0x34180000 through a 16 KiB circular buffer. Each slot contains 307,200 pixel indices and 256 little-endian 0x00RRGGBB entries. The FPGA loads the next palette in advance, selects the new bank at vertical blank and acknowledges the ticket. The HPS updates the other bank and skips unchanged blocks. Cursor colours use the nearest available palette colours. The previous indexed 640 × 256 and RGB565 paths remain available.

The live interpreter reuses a fetch pointer within each 1 KiB permission region. Changes to privilege, translation tables and relevant CP15 registers invalidate it. Desktop timers run independently of CPU throughput. The firmware in the source package builds with `CPUFLAGS="-mcpu=cortex-a9 -O3 -flto -DICEBIRD_HDMI" sh build.sh`. CI uses synthetic ARM guests and checks full VGA frames in RTL simulation, including DDR stalls and a mid-frame publication.

## v0.0.43 — RiscPC with USB keyboard and mouse

[Build the matching DE10-Nano package on GitHub Actions](https://github.com/sidkidd64/RiscPC_MiSTer/actions/workflows/icebird-fpga.yml)

This version targets an original DE10-Nano running stock MiSTer Linux and the English RISC OS 3.70 desktop. The SA-110 interpreter, 128 MiB of RAM and 2 MiB of VRAM run on the HPS. Supply your own trusted, raw little-endian ROM locally. No OS image is distributed or uploaded.

1. Stop the previous sender with **Ctrl+C** in its SSH session. Keep any old `Icebird.rbf` backup outside the MiSTer core folders. The new core name and menu entry are both **RiscPC**.
2. Extract **RiscPC-v0.0.43-DE10-Nano**. Copy `RiscPC.rbf` to `/media/fat/_Computer/` and `riscpc-desktop` to `/media/fat/`. Use the two files from the same package. The optional `riscpc-live` animation runs separately.
3. Connect the keyboard and mouse to MiSTer, select **Computer → RiscPC** and check **V0.0.43**. Open F12, select **Source → Auto** and **USB input → On**, then close the menu. The “Icebird Edition” scroll appears at the bottom of the video only while the menu is open.
4. Start the desktop over SSH as root. Adjust the ROM path if necessary.

```sh
cp /media/fat/riscpc-desktop /tmp/riscpc-desktop &&
chmod +x /tmp/riscpc-desktop &&
/tmp/riscpc-desktop --selftest &&
/tmp/riscpc-desktop /media/fat/games/RiscPC/RISCOS.ROM
```

Look for `RPC43 heartbeat OK`, `FPGA ACK`, the automatic Desktop command at the recognised Supervisor prompt, then `Wimp ready`. Input starts at the first Wimp poll after boot. Events queued during startup are discarded. Try a left click on Apps, a middle click for a menu, then open !Edit and type. Right click is Adjust. F12 belongs to MiSTer. Opening the menu, disabling input or losing the video stream instructs the guest side to release held keys and buttons. Only the three main mouse buttons are supported. Key mapping follows the guest keyboard layout.

**Stop the program with Ctrl+C before changing cores.** The local test pattern returns after a short timeout. These programs require the standard MiSTer DDR layout. They check the core name, memory map and advancing RPC43 signature before writing.

### What to measure

After the first full `clock=live` interval, look for `T0_Hz` near 100, `flyback_Hz` near 50 in Mode 0 and `ACK_fps` near 60. The first two count generated timer and display events. Pending interrupts can coalesce. The last counts FPGA frame acknowledgements, including repeated frames. Compare `MIPS` with v0.0.42 at the same idle desktop. `DDR_KiB_s` counts host pixel and palette writes. `keys` and `mouse` count received packets, `releases` counts release-all messages and `lost` counts ring resynchronisations. If input seems stuck, check the OSD options and send the last few Live lines.

The ROM boot keeps its deterministic instruction clock. The desktop uses the host monotonic clock for IOMD T0/T1 and the 50 Hz display IRQ, independent of HDMI refresh. The silent sound DMA and floppy handshake remain instruction-paced. There is no audio output or mass storage. The video link supports linear 640 × 256 indexed modes at 1, 2 and 4 bpp.

### Implementation and tests

MiSTer handles USB devices. Its keyboard and mouse packets go through a 32-event FIFO and a 128-entry DDR ring to the emulated IOMD. The status page at 0x34000000 holds the RPC43 heartbeat, the input sequence at +0x80 and tagged entries at +0x400. No Linux input device grabs are needed. The live interpreter caches 1 KiB translations by privilege and operation, invalidates them on descriptor changes and skips RAM coverage logging. Separate shadows of the two video buffers allow unchanged 256-byte blocks to stay in DDR.

The workflow builds the packaged firmware with `CPUFLAGS="-mcpu=cortex-a9 -O3 -flto -DICEBIRD_HDMI" sh build.sh`. QEMU runs the self-tests and a synthetic guest. RTL simulation checks video timing, the scroll, DDR and input. The internal Quartus project still uses the original source filenames. Real USB behaviour, ROM compatibility and performance need a DE10-Nano test.

## v0.0.42 — RISC OS desktop over HDMI

[Build the matching core and HPS software](https://github.com/sidkidd64/RiscPC_MiSTer/actions/workflows/icebird-fpga.yml)

This test targets the previously traced English RISC OS 3.70 ROM on an original DE10-Nano running stock MiSTer Linux. It keeps the SA-110 interpreter, 128 MiB RAM and 2 MiB VRAM on the HPS. Supply your own trusted, raw little-endian ROM locally. No OS image is distributed or uploaded.

1. Stop the old intro with Ctrl+C. Extract **Icebird-v0.0.42-DE10-Nano** and copy `Icebird.rbf` into `/media/fat/_Computer/` and `icebird-desktop` into `/media/fat/`. The separate `icebird-live` program is the optional crystal animation. Only one sender can run at a time.
2. Select **Computer → Icebird**. The bird should show **V0.0.42**. Choose **Source → Auto** with F12 and close the menu.
3. Run the following in a root SSH session. Adjust the ROM path if necessary.

```sh
cp /media/fat/icebird-desktop /tmp/icebird-desktop &&
chmod +x /tmp/icebird-desktop &&
/tmp/icebird-desktop --selftest &&
/tmp/icebird-desktop /media/fat/games/RiscPC/RISCOS.ROM
```

The test card stays up until the first valid 640 × 256 indexed screen. A black screen during early ROM initialisation is possible. Look for `IB42 heartbeat OK`, `HDMI VIDC20`, `FPGA ACK`, then `Desktop prompt matched` and the first Wimp calls. The emulator types **Desktop** and Return once via keyboard IRQs after two matching prompt samples. A ROM that boots straight into the desktop needs no keystrokes. There is no instruction limit in live mode.

The **Live** line reports guest instruction throughput in MIPS, frame swaps acknowledged per second and Wimp counters. Repeated frames also count. Guest time still uses the diagnostic instruction clock. Real keyboard, mouse, audio output, mass storage and the scripted Paint sequence are outside this first desktop test. The on-screen pointer comes from the guest cursor DMA data.

4. **Press Ctrl+C before changing cores.** The selected local pattern returns after about half a second. If boot stalls, keep the last Live or STOP lines. Check the version and `Source` first. The new sender checks the core name, the memory map and an advancing IB42 signature before writing to the fixed DDR window. The previous IB41 core and programs must be replaced as a set.

### What changes in the video link

The v0.0.41 slot addresses and ACK scheme below are unchanged. The FPGA now advertises IB42. Header byte 0x41 selects RGB565 for the optional intro and 0x42 selects the desktop. Each desktop slot contains 81,920 bytes of packed low-nibble-first indices, then 16 little-endian 0x00RRGGBB entries and zero padding to 82,176 bytes total. The FPGA switches picture and palette together in vertical blank and preserves all 640 columns. Each of the 480 output lines samples source row `floor(y × 8 / 15)`.

Linear VIDC20 modes of 640 × 256 at 1, 2 and 4 bpp are supported. At 4 bpp the pointer uses the nearest available colour. Other modes fall back to the local pattern. The HDMI workflow builds the firmware with `CPUFLAGS="-mcpu=cortex-a9 -DICEBIRD_HDMI" sh build.sh` in the packaged firmware source directory. QEMU tests the ARM binary with a synthetic guest. The RTL tests check both payloads, the palette swap and scaling. Only a hardware run with your ROM can confirm the desktop.

## v0.0.41 — HPS live video

[Build the matching core and sender on GitHub Actions](https://github.com/sidkidd64/RiscPC_MiSTer/actions/workflows/icebird-fpga.yml)

1. Extract **Icebird-v0.0.41-DE10-Nano**. Place `Icebird.rbf` in `/media/fat/_Computer/` and `icebird-live` in `/media/fat/`. Keep any older RBF backup elsewhere.
2. Select **Computer → Icebird**. Check for **V0.0.41** on the test card. In the F12 menu choose **Source → Auto**.
3. On the original DE10-Nano with the standard MiSTer Linux image, run these commands as root over SSH.

```sh
cp /media/fat/icebird-live /tmp/icebird-live &&
chmod +x /tmp/icebird-live &&
/tmp/icebird-live --selftest &&
/tmp/icebird-live
```

Look for **IB41 heartbeat OK**, then **FPGA ACK** and a running frame count. A rotating crystal, moving stars and an HPS LIVE counter should replace the bird. **Source → Test Only** displays any of the four original test patterns while the sender keeps running. Return to **Auto** for live video. The ACK measures buffer swaps even when Test Only hides the live source.

4. **Stop with Ctrl+C before changing cores.** The selected test pattern returns after about half a second. The sender runs in the foreground. No ROM, boot changes, external SDRAM or custom MiSTer Main are needed. This build exercises the video path with an original animation. The RISC OS tracer remains separate.

### Video transport

The [core DDR window](https://github.com/MiSTer-devel/SGIIndy_MiSTer/blob/master/docs/reference/mister-integration.md) is outside the [standard Linux RAM allocation](https://github.com/MiSTer-devel/u-boot_MiSTer/blob/MiSTer/include/configs/socfpga_de10_nano.h#L22). Only use this on a stock board. The sender checks `/tmp/CORENAME` and `/proc/iomem` and requires two changing IB41 ticks before writing via `/dev/mem`. If a check fails, keep the diagnostic and check the loaded version and memory layout.

| Physical byte address | Writer | Contents |
| --- | --- | --- |
| `0x34000000` | FPGA | 64-bit status, high word IB41 signature, low word 8-bit tick and 24-bit acknowledged ticket |
| `0x34000040` | HPS | 32-bit publication, high byte 0x41 and nonzero 24-bit ticket |
| `0x34040000` | HPS | Even tickets, 320 × 240 RGB565 little-endian, 640 bytes per row |
| `0x34080000` | HPS | Odd tickets, same format |

The HPS finishes the pixel stores before publishing and waits for each ACK. The FPGA ignores the initial DDR ticket, reads 600 bursts of 32 words into the inactive M10K bank, checks the ticket again and flips banks in vertical blank. The original 640 × 480 raster doubles each pixel in both axes. Thirty frame periods without a new frame restore the local pattern in Auto mode.

CI builds a static Cortex-A9 sender, runs its self-test under QEMU and feeds a frame generated by that binary to a simulated DDR interface. Separate checks cover the video timing, all four local patterns, 2× scanout, source transitions and Quartus timing. The reports artifact contains frame 134 as raw RGB565 and the Quartus reports.

## v0.0.40 — Icebird FPGA test card

[Build Icebird.rbf on GitHub Actions](https://github.com/sidkidd64/RiscPC_MiSTer/actions/workflows/icebird-fpga.yml)

1. Download **Icebird-v0.0.40-DE10-Nano** from a successful FPGA run and extract the ZIP.
2. Copy only `Icebird.rbf` into `/media/fat/_Computer/` on the MiSTer SD card.
3. Choose **Computer → Icebird** in the MiSTer menu. Look for the bird, the version and an orange marker moving along the scale.
4. Press **F12** or the OSD button. Change **Pattern** and check that switching back to **Icebird** restores the card.

| OSD setting | What to check |
| --- | --- |
| Pattern | Icebird, eight colour bars, 40-pixel grid with cyan axes, 16 greyscale steps |
| Sweep | Run or pause the orange marker on the card |
| Aspect ratio | Default 4:3 or Full Screen |
| Restart Sweep | Return the marker to the left edge |

The FPGA produces a 640×480 progressive source at 60 Hz. HDMI output follows the MiSTer scaler settings. The target is the original DE10-Nano with the standard MiSTer pin configuration. This standalone video and OSD test needs no RISC OS ROM, external SDRAM or SSH command. The v0.0.39 HPS program below runs independently. Live video from the emulated Risc PC is still to come.

The [FPGA workflow](.github/workflows/icebird-fpga.yml) pins [Template_MiSTer](https://github.com/MiSTer-devel/Template_MiSTer/tree/d6324f239f43d3b357ddcd82326e10533e32af6e) and a Quartus 17.0.2 container. It prepares the project with `bash fpga/prepare.sh framework build`, generates the original indexed artwork, simulates four video frames with Icarus and runs Quartus for the Cyclone V. The download includes the assembled source project and a checksum. The separate reports artifact contains compiler and timing diagnostics.

## v0.0.39 — SA-110 reset tracer

[Cloud builds](https://github.com/sidkidd64/RiscPC_MiSTer/actions/workflows/icebird.yml)

Download the **icebird-v0.0.39-armv7** artifact from a successful run. Extract the ZIP and copy only `icebird` to `/media/fat/` on MiSTer. In an SSH shell:

```sh
cp /media/fat/icebird /tmp/icebird
chmod +x /tmp/icebird
/tmp/icebird --selftest
```

Expect PASS after 200 guest instructions. The built-in program adds 40 and 2, stores the result in RAM, copies it to video memory, reads it back and checks a fixed CPU ID. The remaining instructions spin in a branch loop. This tests the interpreter integration, not full CPU compatibility or performance.

For a reset trace use a trusted, locally held, raw little-endian 2, 4 or 8 MiB ROM. Adjust the example path. Keep ROMs, screenshots of ROM contents and private disk images out of GitHub.

```sh
/tmp/icebird /media/fat/games/RiscPC/RISCOS.ROM
```

The tracer prints up to 16 PC/opcode pairs. Exit 3 is an intentional diagnostic stop. Report the Last fetch and STOP lines and any preceding CP15 value. Exit 4 indicates a fatal error such as a bad image size. No boot changes are needed.

### Draw a black diagonal and ICEBIRD in !Paint

The v0.0.38 MiSTer run opened the editor for `newsprite` at 640×256 in mode 0. This test targets that English RISC OS 3.7 layout. Choose a fresh BMP name for each run. Allow four billion instructions for the full sequence.

```sh
ICEBIRD_DRAW=1 ICEBIRD_SHOTS=1 ICEBIRD_BMP=/media/fat/icebird39.bmp /tmp/icebird /media/fat/games/RiscPC/RISCOS.ROM 4000000000
```

`ICEBIRD_DRAW=1` includes the Desktop, Apps and Paint tests. For just the diagonal, use `ICEBIRD_DRAW=line` with a fresh filename and a budget of `2200000000`. The previous `ICEBIRD_PAINT=1` test alone still stops sending input at the blank editor.

Icebird checks the window edges, tool label, colour cells and blank strip above the tools. It clicks the black swatch and waits for Paint to highlight it. Each stroke holds Select and moves the IOMD counters one pixel at a time because [Paint's pixel tool](https://github.com/stardot/RiscOS_371/blob/master/Sources/Apps/Paint/c/Tools#L626-L725) samples individual points. The first dot establishes the offset from the visible arrow tip. Each subsequent move waits for guest sampling, cursor position and black ink. Only the guest updates the sprite and framebuffer.

| Capture suffix | Expected result |
| --- | --- |
| `-paint-result.bmp` | Blank editor |
| `-paint-black.bmp` | Black selected in Colours |
| `-paint-diagonal.bmp` | 25 black pixels in a rising diagonal, pointer moved away |
| `-paint-icebird.bmp` | Diagonal and seven hand-drawn capitals, 390 black pixels in total |
| `-paint-error.bmp` | Diagnostic capture on a rejected layout, guest error or timeout |

Look for `Draw diagonal verified` and `Draw ICEBIRD verified`. Both compare the entire drawing strip in raw VRAM with the expected path, excluding the hardware cursor. At the final stop, `Draw phase=done strokes=11 diagonal=25 pixels=390` and `final_match=1` confirm the image is still present. The separate `sprite_changes` counter checks white-to-black bit transitions in the private mono sprite across successful [OS_SpriteOp 42](https://www.riscos.com/support/developers/prm/sprites.html) calls. The expected count is 390, or 25 for the line alone. If a counter differs, keep the Draw lines and BMPs for diagnosis. The captures are screenshots. The sprite itself remains in guest memory only.

CI exercises the ARMv7 binary through sprite creation under QEMU. A native build runs the longer mouse and drawing tests with a synthetic ARM guest, including a stalled redraw that must release Select. Both tests run without private ROMs. Confirm the full application on MiSTer.

### Double-click !Paint and create a blank sprite

The v0.0.37 MiSTer captures showed an open Apps directory after 14 pointer adjustments and a single Select click. The following test uses that English RISC OS 3.7 layout at 640×256 in two colours. Use a fresh BMP name for each run. Existing captures are never overwritten.

```sh
ICEBIRD_PAINT=1 ICEBIRD_SHOTS=1 ICEBIRD_BMP=/media/fat/icebird38.bmp /tmp/icebird /media/fat/games/RiscPC/RISCOS.ROM 2000000000
```

`ICEBIRD_PAINT=1` includes the Desktop and Apps tests. With only `ICEBIRD_APPS=1` the sequence still ends after opening Apps. The [Paint tutorial](https://www.riscos.com/support/users/userguide3/book2ab/e_2a.html) describes the sequence. Icebird keeps the proposed name `newsprite`, dimensions and colours. The sprite lives in guest memory until the tracer exits. There is no save to disc.

| Capture suffix | What to check |
| --- | --- |
| `-after.bmp` | Apps directory open with !Paint in the second row |
| `-paint-target.bmp` | Arrow over !Paint before the double-click |
| `-paint-bar.bmp` | Arrow over the new Paint icon to the left of Display |
| `-paint-dialog.bmp` | Create new sprite dialog |
| `-paint-ok.bmp` | Arrow over the OK button |
| `-paint-result.bmp` | Screen after sprite creation, selection and a window open |
| `icebird38.bmp` | Final screen, also written if a stage is still waiting |

Two Select presses start eight flybacks apart under normal sampling (160 ms of emulated time). Both counters stay still between presses. Icebird checks the file and label before the first press, since selection can change both the icon and the pointer. The next click requires a successful Paint task initialisation, creation of the right-hand !paint icon and new pixels in the previously blank part of the bar. The final click uses the first button in the English Create new sprite window and the visible bounds and scroll offsets returned by [Wimp_OpenWindow](https://github.com/stardot/RiscOS_371/blob/master/Sources/OS_Core/Desktop/Wimp/s/Wimp02#L3554-L3565). These checks are specific to this ROM family and screen layout.

The tracer observes direct calls and [StrongARM SWI veneers](https://www.riscos.com/support/developers/strongarm/sasupport.htm). It checks the return PC, mode and overflow flag. It never issues Wimp calls for the guest. The [Paint sprite creation path](https://github.com/stardot/RiscOS_371/blob/master/Sources/Lib/RISC_OSLib/rlib/c/sprite#L316-L341) uses OS_SpriteOp 15 followed by 24 for the same sprite area and name. Look for `Paint sprite created`, `Paint sprite selected`, `Paint window opened after sprite` and `Paint phase=done`. Confirm the editor visually in the final BMP. If a check fails, keep the lines starting with `Paint`, the STOP line and the latest images. A reported error can also produce `-paint-error.bmp`.

The automated ARM test supplies synthetic icons, a mock window and SWI responses. It checks click timing, cursor feedback, translated arguments and image checkpoints without shipping any OS ROM or user captures. The actual application needs a separate MiSTer run.

### Move the pointer and click Apps once

The v0.0.36 MiSTer run reached Wimp_PollIdle at 191,716,760 steps and Wimp_Poll at 193,201,050. The 300, 400 and 500 million step captures showed the RISC OS 3.7 welcome panel, icon bar and pointer. The following test targets that layout. Choose an unused image name for each run.

```sh
ICEBIRD_APPS=1 ICEBIRD_SHOTS=1 ICEBIRD_BMP=/media/fat/icebird37.bmp /tmp/icebird /media/fat/games/RiscPC/RISCOS.ROM 1600000000
```

`ICEBIRD_APPS=1` includes the scripted Desktop launch below. It seeds [MouseStep](https://riscos.com/support/developers/prm/vdu.html) with 2 in temporary CMOS and sets the checksum. [Logical byte 194](https://riscos.com/support/developers/prm/cmos.html) maps to PCF8583 address 0x12 using [RPCEmu's mapping](https://github.com/andrewtimmins/rpcemu-extended/blob/94f7c9aed4af04a4b26bcb47e181da1e5480ef57/src/cmos.c). Nothing is saved to a CMOS file. Omit the Apps option to retain the previous behaviour.

After a Wimp poll, the tracer checks the bar, icon and label in the 640×256 monochrome framebuffer across three flybacks. It moves the [quadrature counters](https://github.com/andrewtimmins/rpcemu-extended/blob/94f7c9aed4af04a4b26bcb47e181da1e5480ef57/src/keyboard.c) towards (26,238) with the guest handling mouse sampling and cursor updates. The visible arrow tip starts at (321,127), 21 pixels to the right of the reported cursor origin. The test allows four pixels of horizontal and three pixels of vertical error. It stops sending motion after 80 adjustments.

A single Select press requires a stable tip over the recognised icon. The test allows up to five seconds of emulated time for the welcome panel to disappear once it finds the icon. If the panel persists, the test still clicks the exposed icon. It releases after four flybacks, waiting up to ten if the guest has yet to sample the press. The button port at 0x03310000 changes from 0x70 to 0x30 and back. A different layout or missing pointer can leave the test waiting.

With checkpoints enabled, compare these images in order.

- `icebird37-before.bmp` shows the detected icon bar before movement.
- `icebird37-target.bmp` shows the tip immediately before the press.
- `icebird37-after.bmp` shows the screen 25 flybacks after release.
- `icebird37.bmp` shows the final state at the diagnostic stop.

The two `Apps guest read Select` lines record whether the guest sampled both levels. Window SWIs after the press and VRAM writes provide further clues. Look for an [Apps directory display](https://riscos.com/support/users/userguide3/bookb/book_3.html) in the captures to confirm the result. The QEMU test uses synthetic pixel counts, cursor feedback and a response marker. It exercises input delivery without the OS ROM or any user screenshots.

### Cursor DMA during Desktop startup

On MiSTer v0.0.35 echoed the Desktop command at the Supervisor prompt. The ROM read Return at step 170,402,343, called OS_CLI and first entered Wimp_Initialise at step 174,148,305. Before any observed Wimp poll, STR r0,[r12,#0x1C4] at PC 0x038150E4 wrote 0x10003800 to CURSINIT and stopped the run at step 174,402,459. The pending keyboard byte belonged to the release of Return.

The [IOMD functional specification](https://bitsavers.computerhistory.org/components/arm/IOMD_Functional_Specification_199406.pdf#page=14) defines two 29-bit read/write cursor addresses. Icebird copies CURSINIT (0x032001C4) to CURSCUR (0x032001C0) on each simulated flyback when VIDCR bit 5 is set. This frame-level model does not advance CURSCUR per DMA burst or generate a separate interrupt.

The BMP exporter overlays the [VIDC20 pointer](https://github.com/andrewtimmins/rpcemu-extended/blob/94f7c9aed4af04a4b26bcb47e181da1e5480ef57/src/vidc20.c) using signed screen coordinates and the three cursor colours. Each row has 32 two-bit pixels, with zero transparent. The shape must fit in contiguous simulated SIMM0 or VRAM. A hidden or invalid pointer leaves the indexed image unchanged. Pixel counts still describe the framebuffer before the overlay. Raw monochrome previews omit the pointer.

### Start Desktop from the Supervisor prompt

The v0.0.34 MiSTer run displayed the RISC OS Supervisor prompt by 200 million steps. All four images from 200 to 500 million matched. The guest continued servicing interrupts and made no observed direct Wimp initialisation or poll calls.

To request one [Desktop command](https://www.riscos.com/support/developers/prm/wimp.html) from the guest, use a fresh BMP name and the same local ROM as before.

```sh
ICEBIRD_DESKTOP=1 ICEBIRD_SHOTS=1 ICEBIRD_BMP=/media/fat/icebird36.bmp /tmp/icebird /media/fat/games/RiscPC/RISCOS.ROM 500000000
```

With `ICEBIRD_DESKTOP=1`, Icebird samples the observed 640×256 1 bpp layout once per million steps. It looks for ten occupied character cells at row 40 and a lone star at row 56, measuring rows in pixels from the top of VRAM. It requires two consecutive matches, an enabled keyboard, unmasked receive interrupts and no previous Wimp initialisation or polling. Other fonts, resolutions or prompt positions can leave it waiting. Without this option the normal reset trace is unchanged.

Icebird sends `desktop` and Return once through the [PS/2 keyboard](https://github.com/andrewtimmins/rpcemu-extended/blob/94f7c9aed4af04a4b26bcb47e181da1e5480ef57/src/keyboard.c), using [scan code set 2](https://www.sra.uni-hannover.de/Lehre/WS21/L_BST/doc/ps2keyboardset2.html). Replies take priority. Each byte waits for the guest to read KBDDAT. A keyboard reset or disable cancels the remaining input. This leaves the ROM and CMOS startup configuration alone.

After the guest reads the Return make code, the test supplies an approximate 50 Hz flyback even on a static screen. Each rising edge latches IRQ A bit 3 until acknowledged. IOCR bit 7 stays high for 1 ms of diagnostic time. This approximates the [RPCEmu frame event](https://github.com/andrewtimmins/rpcemu-extended/blob/94f7c9aed4af04a4b26bcb47e181da1e5480ef57/src/vidc20.c) independently of the programmed video mode.

- Check `icebird36-typed.bmp` for the text echoed immediately before Return. This image uses the same optional checkpoint settings and exclusive file creation as the numbered images.
- `read=24/24` confirms receipt of the eight key presses and releases. The guest can dispatch the command before the last two release bytes arrive.
- With checkpoints enabled, the first direct Wimp_Poll or Wimp_PollIdle after Return also requests `icebird36-poll.bmp`. Compare it with the final image. Entry into a SWI alone cannot confirm a successful desktop boot.
- The tracer logs the first direct OS_CLI, OS_Byte 19 (wait for vsync) and Wimp_ReportError calls after Return. Compare the Wimp summary, later images and STOP line to determine how far the desktop got.

The QEMU test in `firmware/test_desktop.py` generates an ARM fixture with a simulated prompt and checks the IRQ handler, receive parity, reply ordering, image timing, cursor registers, flyback reload and overlay colours. A real desktop boot still requires testing with a locally held OS ROM.

### First visible boot text and longer traces

The v0.0.33 MiSTer run reached its 100 million instruction limit with 50,243 SWIs, 58 IRQs and 24 silent SD0 buffer switches. The 640×256 preview showed the RISC OS memory and StrongARM banner in 675 white pixels. The desktop has yet to be verified.

To keep the 100 million instruction image for comparison and continue the same boot, choose a fresh filename ending in `.bmp` and run

```sh
ICEBIRD_SHOTS=1 ICEBIRD_BMP=/media/fat/icebird34.bmp /tmp/icebird /media/fat/games/RiscPC/RISCOS.ROM 500000000
```

With a supported display mode, this saves `icebird34-100M.bmp`, `icebird34-200M.bmp`, `icebird34-300M.bmp` and `icebird34-400M.bmp` as the guest reaches each checkpoint. The final image uses `icebird34.bmp` even on an earlier diagnostic stop. Existing files are never overwritten. Omit `ICEBIRD_SHOTS` for the final image only. Previews still require linear indexed VRAM at 1, 2, 4 or 8 bits per pixel.

Progress lines include cumulative SWI entries and sound buffer switches. The tracer logs the first direct call to each of [Wimp_Initialise, Wimp_Poll and Wimp_PollIdle](https://www.riscos.com/support/developers/prm_index/alphaswilist.html) and counts both plain and [X forms](https://www.riscos.com/support/developers/prm/swis.html). These counters record attempts. Check the images for visible desktop activity. Report the first Wimp lines and the log from 100 million steps through STOP.

### Sound DMA channel 0

The v0.0.32 MiSTer run serviced the COM1 transmit interrupt, reached 6,679 SWI entries and stopped at step 80,014,845. STR r1,[r0,#0x180] at PC 0x039CDA24 wrote 0x84 to SD0CURA at 0x03200180. This programs a buffer address. The separate control register SD0CR at 0x03200190 controls initialization (bit 7) and enable (bit 5).

The model follows the pinned [IOMD](https://github.com/andrewtimmins/rpcemu-extended/blob/94f7c9aed4af04a4b26bcb47e181da1e5480ef57/src/iomd.c) and [sound](https://github.com/andrewtimmins/rpcemu-extended/blob/94f7c9aed4af04a4b26bcb47e181da1e5480ef57/src/sound.c) paths. Writing a current or end address clears the channel interrupt while preserving the active buffer bit. Address reads return zero on this non-Kinetic model. SD0ST and DMAST expose status, and DMAMSK gates the request on DMA bit 0x10.

Buffer timing is approximate. Icebird uses the VIDC20 serial sound rate or a 41,666 Hz initial fallback. It checks every 4,000 diagnostic ticks and limits catch-up to one completion per poll. The frames counter reports nominal stereo frames for valid SIMM0 ranges. No sample data is read or played. The 44,100 Hz QEMU test uses synthetic 128- and 64-frame buffers and a deliberate stop at 0x03200198.

Use an unused preview filename and report from the first SD0 line through STOP.

```sh
ICEBIRD_BMP=/media/fat/icebird33.bmp /tmp/icebird /media/fat/games/RiscPC/RISCOS.ROM 100000000
```

### Serial port startup

The v0.0.31 MiSTer trace reached LDRB lr,[r11] at PC 0x039CB214 after 79,984,407 steps. Physical address 0x03010FE0 selects COM1 port 0x3F8. The previous unsupported-access log printed a placeholder before the read completed.

Icebird models two detached 16550 UARTs at 0x3F8 and 0x2F8. Each has separate divisor latches, scratch and control registers. COM1 drives IRQB bit 0x04 when OUT2 is set and a UART interrupt is pending. COM2 interrupts remain local. The register layout follows [RPCEmu Super I/O](https://github.com/andrewtimmins/rpcemu-extended/blob/94f7c9aed4af04a4b26bcb47e181da1e5480ef57/src/superio.c). Local loopback supports a 16-byte receive FIFO when enabled. Transmission is immediate. There is no host serial connection, baud timing, FIFO trigger timing or modem delta interrupt support.

Use a fresh preview filename and report from the first COM line through STOP.

```sh
ICEBIRD_BMP=/media/fat/icebird32.bmp /tmp/icebird /media/fat/games/RiscPC/RISCOS.ROM 100000000
```

### Parallel port startup

The v0.0.30 MiSTer run resumed at 0x0397109C after the FPA probe with r4 = 0x44. At step 79,455,361 the ROM executed STRBNE r1,[r0],#0 at PC 0x0398492C. Physical address 0x030119E8 selects the LPT2 extended control register (port 0x67A).

Following the [pinned RPCEmu parallel register model](https://github.com/andrewtimmins/rpcemu-extended/blob/94f7c9aed4af04a4b26bcb47e181da1e5480ef57/src/superio.c), Icebird exposes independent LPT1 and LPT2 registers. The standard port groups start at 0x378 and 0x278. Extended groups start at 0x778 and 0x678. ECR readback retains bits 2 through 4 and reports an empty FIFO, so writing 0x30 yields 0x11. The bus is idle. No printer, ACK timing, DMA or parallel interrupts are simulated.

Use a new preview filename. Report from the first LPT line through STOP.

```sh
ICEBIRD_BMP=/media/fat/icebird31.bmp /tmp/icebird /media/fat/games/RiscPC/RISCOS.ROM 100000000
```

### Floating-point coprocessor probe

The v0.0.29 MiSTer run released the floppy controller reset, serviced IRQB bit 0x10 and read C0 00 from Sense Interrupt Status. At step 79,283,887 it reached RFC r4 (EE504110) at 0x03971098.

Icebird models a machine without an external FPA. It uses RPCEmu's undefined-instruction exception path for opcodes dispatched to the FPA hook. The guest [vector at 0x04](https://www.riscos.com/support/developers/prm/hardvecs.html) can handle the probe in software. Icebird does not link the optional RPCEmu FPA10 arithmetic implementation. Other undefined instructions still stop the tracer.

The synthetic QEMU regression installs a handler in translated RAM that writes a sentinel to r4. It checks conditional execution, vector fetch, link address and flag restoration. The sentinel is test data only. The first resume line reports execution at the next address in the original mode. It does not establish correct floating-point arithmetic.

Use an unused preview filename and report from the first FPA line through STOP.

```sh
ICEBIRD_BMP=/media/fat/icebird30.bmp /tmp/icebird /media/fat/games/RiscPC/RISCOS.ROM 100000000
```

### Floppy controller startup

The v0.0.28 MiSTer run reached STRB lr,[r0,#8] at PC 0x0394DC44 after 74,643,849 steps. The byte at physical 0x03010FC8 was zero, holding the controller in reset. Use a fresh preview filename and report from the first FDC line through STOP.

```sh
ICEBIRD_BMP=/media/fat/icebird29.bmp /tmp/icebird /media/fat/games/RiscPC/RISCOS.ROM 100000000
```

The startup model follows [RPCEmu FDC](https://github.com/andrewtimmins/rpcemu-extended/blob/94f7c9aed4af04a4b26bcb47e181da1e5480ef57/src/fdc.c) for reset results, IRQB bit 0x10 and main status acknowledgement. A rising DOR bit 2 starts a ten-tick reset delay. The simplified FIFO handles Specify, Sense Drive Status, Recalibrate, Sense Interrupt Status and Configure. Timing is approximate. Configuration parameters are consumed without simulating drive timing. There is no disk image, media transfer or floppy DMA. Unsupported commands stop the tracer.

The QEMU regression exercises the observed DOR store, reset release, interrupt status, motor-bit changes without another reset, command parameters and result bytes. Its final FF command deliberately triggers a diagnostic stop.

### Empty 0x033A I/O window

The v0.0.27 MiSTer run wrote zero to both mouse counters, reached IRQ entry 9 and logged 4,259 SWI entries. It stopped at STRB r0,[r10] at PC 0x03936AB8 after 74,579,519 steps. The [pinned RPCEmu decoder](https://github.com/andrewtimmins/rpcemu-extended/blob/94f7c9aed4af04a4b26bcb47e181da1e5480ef57/src/mem.c) tentatively labels the 0x033A0000 through 0x033AFFFF range as Econet. Icebird models an empty window. Byte and word writes are discarded. Byte reads return FF and word reads return zero. The test uses synthetic data and checks both adjacent addresses.

Report from the first IO033A line through STOP. The previous 640x256 preview had no set pixels. A new preview is useful if the picture changes.

```sh
ICEBIRD_BMP=/media/fat/icebird28.bmp /tmp/icebird /media/fat/games/RiscPC/RISCOS.ROM 100000000
```

### Quadrature mouse counters

The v0.0.26 MiSTer run acknowledged timer 0 through IRQRQA and reached STR r0,[lr,#0xA0] at PC 0x0390F364 after 72,349,736 steps. Following [RPCEmu IOMD](https://github.com/andrewtimmins/rpcemu-extended/blob/94f7c9aed4af04a4b26bcb47e181da1e5480ef57/src/iomd.c), MOUSEX (0x032000A0) and MOUSEY (0x032000A4) hold independent 16-bit values. A word store keeps the low 16 bits and a byte store replaces the counter with the zero-extended byte. The counters start at zero. The optional Apps test adds relative motion and controls the Select button separately.

Use an unused preview filename and report from the first MOUSEX line through STOP.

```sh
ICEBIRD_BMP=/media/fat/icebird27.bmp /tmp/icebird /media/fat/games/RiscPC/RISCOS.ROM 100000000
```

### Timer IRQ and IOMD request banks

The v0.0.25 MiSTer run recorded 1,024 gap reads and 2,551 SWIs. The second IRQ showed A=20 (timer 0) and reached conditional LDRB at PC 0x01F017A4, reading IRQRQD at 0x03200074. The preview remained black. Nonzero VRAM data started at 0x02028000.

The [pinned RPCEmu model](https://github.com/andrewtimmins/rpcemu-extended/blob/94f7c9aed4af04a4b26bcb47e181da1e5480ef57/src/iomd.c) labels banks C and D as ARM7500/FE but exposes their request registers on the Risc PC path too. Icebird starts C and D with status 00 and 18, respectively, and masks both off. Request reads apply the mask. D request writes leave the event levels unchanged. Icebird recomputes the IRQ line immediately on D mask writes. No new external event sources are simulated.

Run with a fresh preview filename and report from IRQ entry=2 through STOP.

```sh
ICEBIRD_BMP=/media/fat/icebird26.bmp /tmp/icebird /media/fat/games/RiscPC/RISCOS.ROM 100000000
```

### Data reads between ROM and VRAM

The v0.0.24 MiSTer run probed all eight IOC and EASI slots and recorded 700 SWI entries. At step 70,805,413 LDR r10,[r11],#32 at 0x03816B74 read physical address 0x01000000. Icebird follows the pinned [RPCEmu mem_phys_read32 and mem_phys_read8 defaults](https://github.com/andrewtimmins/rpcemu-extended/blob/94f7c9aed4af04a4b26bcb47e181da1e5480ef57/src/mem.c) for physical data reads from 0x01000000 through 0x01FFFFFF. Word reads return zero and byte reads return FF. Writes and instruction fetches here still stop. The first eight reads log the virtual and physical addresses. The regression checks writeback, the last byte, VRAM and a deliberate write stop.

The 640x256 1 bpp preview contained no set bits. The first nonzero VRAM byte was 0x02028000, beyond the preview at 0x02000000 through 0x02004FFF. For a new preview using the programmed palette, use a fresh filename and report from the first GAP line through STOP.

```sh
ICEBIRD_BMP=/media/fat/icebird25.bmp /tmp/icebird /media/fat/games/RiscPC/RISCOS.ROM 100000000
```

### Empty expansion slots and monochrome diagnostics

On MiSTer v0.0.23 reached LDRB r0,[r1],#0 at PC 0x0382E1CC after 70,729,937 steps. Physical 0x033C0000 selects IOC slot 0. Following the pinned [memory decoder](https://github.com/andrewtimmins/rpcemu-extended/blob/94f7c9aed4af04a4b26bcb47e181da1e5480ef57/src/mem.c) and [empty slot defaults](https://github.com/andrewtimmins/rpcemu-extended/blob/94f7c9aed4af04a4b26bcb47e181da1e5480ef57/src/podules.c), all eight IOC and EASI slots discard writes and read FF for bytes. Word loads return 0000FFFF for IOC and FFFFFFFF for EASI. Logs show the first read and write per slot and bus.

The 640x256 1 bpp preview covers 20,480 bytes. To inspect the raw bits regardless of palette, use a fresh filename:

```sh
ICEBIRD_MONO=1 ICEBIRD_BMP=/media/fat/icebird24.bmp /tmp/icebird /media/fat/games/RiscPC/RISCOS.ROM 100000000
```

At 1 bpp this renders index 0 black and index 1 white without changing guest state. Other formats retain the palette. The BMP summary counts pixels with nonzero indices and separately counts pixels whose original RGB is nonblack. VRAM nonzero first/last gives physical addresses across the entire buffer, including off-screen data. Report from the first PODULE line through STOP.

### Empty network slot and optional VRAM preview

The v0.0.22 MiSTer run configured the 665GT, recorded 212 SWI entries and stopped at step 70,729,920 on STRB r8,[r8] (E5C88000). The destination was 0x0302B000. The [RPCEmu byte read decoder](https://github.com/andrewtimmins/rpcemu-extended/blob/94f7c9aed4af04a4b26bcb47e181da1e5480ef57/src/mem.c) identifies an empty network podule. Icebird returns FF and discards byte writes at 0x0302B000–0x0302B3FF and 0x0302B800–0x0302BBFF. Other unmapped accesses still stop.

To request a local BMP at the diagnostic stop, choose an unused filename:

```sh
ICEBIRD_BMP=/media/fat/icebird23.bmp /tmp/icebird /media/fat/games/RiscPC/RISCOS.ROM 100000000
```

The optional preview uses VIDINIT, display bounds and palette for tightly packed linear 1/2/4/8 bpp VRAM up to 2048 pixels per axis. The export skips unsupported modes or wrapping buffers and never replaces an existing file. It omits per-transfer DMA timing, blanking, border and aspect correction. It may show memory even when video output is disabled. Keep previews local. Report the first NET line and the final VIDC20, BMP and STOP lines.

### StrongARM Risc PC Super I/O configuration

The v0.0.21 MiSTer run returned to 0x03809D08 and recorded 68 SWI entries. At step 69,966,388 the ROM executed STRB lr,[r0,#0xFC0] at 0x03829010 with destination 0x03010FC0. The value was not recorded. Use the 100 million step command below and report from the first SuperIO line through STOP.

The [RPCSA model](https://github.com/andrewtimmins/rpcemu-extended/blob/94f7c9aed4af04a4b26bcb47e181da1e5480ef57/src/rpcemu.c) uses the [FDC37C665GT](https://github.com/andrewtimmins/rpcemu-extended/blob/94f7c9aed4af04a4b26bcb47e181da1e5480ef57/src/superio.c). Two consecutive writes of 0x55 to port 0x3F0 enter configuration. Select a register with the low four index bits and use 0x3F1 for data. Write 0xAA to the index port to exit. Normal reads on these two ports return zero. Configuration latches have no device side effects. See the FDC startup section for additional supported ports.

The QEMU test supplies a synthetic 0x55, checks interrupted entry, ID, revision, word readback, register persistence and exit, then probes an unsupported port deliberately.

### Guest SWI dispatch

The v0.0.20 MiSTer run wrote F0 to the button port and reached EF02001D at 0x03809D04 after 68,725,452 steps. This is [OS_Heap](https://www.riscos.com/support/developers/prm_index/numswilist.html) with the [X bit](https://www.riscos.com/support/developers/prm/swis.html) set. Use the 100 million step command below and report from the first SWI entry through STOP.

SWIs enter the guest supervisor vector at 0x08 via RPCEmu. The ROM implements the service. The first twelve calls log the SWI number, argument registers and vector fetch. The first resume line means the tracer observed the following instruction in the original CPU mode. It does not establish that the call succeeded. The cpsr field is RPCEmu's raw register 16. In 26-bit modes live flags reside in R15. There is no host SWI passthrough.

The synthetic QEMU regression installs a short handler in translated RAM that returns 42 and changes flags before MOVS pc,lr. It checks the return address, restored Z flag, conditional execution and dispatch of both X and ordinary SWIs. It does not exercise the proprietary ROM's heap implementation.

### Board port byte write

On MiSTer v0.0.19 touched 33,554,430 of the 33,554,432 RAM word slots, received I2C acknowledgements at address 0x50 and reached STRB r1,[r0],#0 at PC 0x03812520 after 66,282,521 steps. Use the 100 million step command below to reach this point.

Following the [pinned RPCEmu byte write path](https://github.com/andrewtimmins/rpcemu-extended/blob/94f7c9aed4af04a4b26bcb47e181da1e5480ef57/src/mem.c), byte writes at physical 0x03310000 leave the button inputs unchanged. The tracer logs the first eight. The synthetic translated test uses 0xA5 as test data, checks both read widths and expects diagnostic stops on a word store and an adjacent byte store. The original trace did not record the outgoing byte.

### RAM write progress

On MiSTer v0.0.18 touched every VRAM byte and left all 2 MiB zero. The same PC (0x0381541C) appeared at every million steps through 10 million. That sampling alone cannot distinguish a memory clear from a wait loop. For a longer run use the existing optional budget:

```sh
/tmp/icebird /media/fat/games/RiscPC/RISCOS.ROM 100000000
```

RAM stores and new_words in progress lines are deltas since the previous report. New words count physical four-byte slots touched for the first time, including byte writes. Repeated and mirrored writes count as stores but do not add slots. The 4 MiB bitmap tracks coverage only. At stop, W32 and W8 are cumulative, zero32 counts full-word stores of zero, and unique_words counts distinct slots. The last physical address and writer PC persist across idle intervals. Zero new words alone does not establish a hang.

The synthetic QEMU test clears 128 MiB using STMIA, writes one byte through a mirror and spins. This exercises the counters independently of the real ROM.

### Extended boot trace and VRAM coverage

The v0.0.17 MiSTer run reached its 100,000 instruction limit with 113,662 VRAM writes. The default budget is now 10 million instructions. An optional decimal argument after the ROM path sets a multiple of 200 from 200 through 4000000000. Numbered BMPs are requested every 100 million steps through 500 million, then every 500 million before the final stop. For example, append `100000` to reproduce the previous budget. Progress is printed at 1 and 2 million instructions, then every 5 million through 100 million and every 25 million after that.

At a diagnostic stop, the VRAM range shows the inclusive lowest and highest physical bytes written after folding mirrors. It may contain gaps. The unique byte count excludes repeated writes. The nonzero byte count reflects the final contents of those touched bytes. W32 and W8 count individual word and byte stores, including repeats. Zero stores count writes of a zero value. No pixel format or visible image is inferred from these counts.

### IRQ delivery

On MiSTer v0.0.16 sent FF to KBDDAT and stopped at step 30,001 with 1,782 VRAM writes. RPCEmu passes 0x1C to its exception hook for IRQ, then fetches at 0x18. The v0.0.17 MiSTer trace confirmed B=80, a branch at vector 0x18 and a KBDDAT read of AA at PC 0x03812048 that dropped the IRQ line.

The tracer now allows RPCEmu to enter IRQ mode and logs the first twelve entries. The QEMU regression installs a small-page IRQ handler in RAM, reads the keyboard reply to clear the interrupt and returns to translated ROM with SUBS pc,lr,#4.

### IOMD keyboard startup

The v0.0.15 MiSTer trace confirmed the ROM jump (0x03815C44 to physical 0x00015C44), a small-page store (0x225 to physical 0x10008225) and translated IOMD reads. At step 27,996 the ROM wrote 0x08 to KBDCR at 0x03200008 from PC 0x03811FB8.

The tracer now models KBDCR and KBDDAT using [RPCEmu keyboard behaviour](https://github.com/andrewtimmins/rpcemu-extended/blob/94f7c9aed4af04a4b26bcb47e181da1e5480ef57/src/keyboard.c) with approximate delays. The synthetic QEMU test repeats the translated enable write, sends reset (FF) and enable scanning (F4), checks replies AA and FA and verifies that reading data clears the receive interrupt. The final unsupported read at 0x032001FC ends the test intentionally. The MiSTer trace confirmed the enable, ready poll and reset command.

### First translated execution

The v0.0.14 hardware run reached PC 0x15C34 after 27,941 steps with TTBR 0x10024000, DACR 1 and control 0x127D. Six VRAM stores were recorded. They may be memory probes. VIDCR 0x08 has video DMA disabled.

The interpreter now walks the guest tables on each instruction and data access. It supports 1 MiB sections and coarse tables with 4 KiB and 64 KiB pages. Client accesses check AP, S/R and privilege. Manager domains bypass AP. Descriptor reads are physical. The build generates fetch.c from the pinned interpreter to dereference one translated instruction at a time. This prioritizes diagnostics over speed.

On a fault the tracer prints the virtual address, access type, descriptors, domain and permissions and stops. It does not deliver guest abort exceptions or model TLB or cache timing. For a failed fetch, Last fetch is the last successfully fetched instruction. Report the lines from CP15 TTBR onward. The QEMU test uses synthetic tables and a deliberate protection fault. The actual ROM tables remain local to the board.

### SIMM detection

The v0.0.13 hardware run reached LDR r2,[r0],#0 at PC 0x15D90 with r0 = 0x18000000 after 1,404 steps. The 128 MiB configuration fills SIMM0 (0x10000000 through 0x17FFFFFF). SIMM1 is absent. Following [RPCEmu memory decoding](https://github.com/andrewtimmins/rpcemu-extended/blob/94f7c9aed4af04a4b26bcb47e181da1e5480ef57/src/mem.c), data reads at 0x18000000 through 0x1FFFFFFF return zero for words and 0xFF for bytes. Writes are discarded. Physical data addresses use 29 bits. The 2 MiB VRAM repeats throughout 0x02000000 through 0x02FFFFFF. The memory summary counts accesses, including any test patterns written by firmware.

The synthetic regression checks both ends of each SIMM, a high RAM alias and a VRAM mirror. Its stop at 0x04000000 is a deliberate check of the unmapped range.

### IOMD timers

The 4 MiB ROM on MiSTer wrote 0x1F to T0LOW at PC 0x12294 after masking IRQA, FIQ and DMA and setting IRQMSKB to 0x80. The next run recorded T0HIGH = 0x4E and T0GO. Timer 0 was loaded with 0x4E1F (19,999 ticks) and had not expired when the ROM probed SIMM1.

Both timer banks (0x040–0x04C and 0x050–0x05C) implement byte-wise reload setup, GO, LAT and stable low/high reads of the snapshot. GO sets the counter to reload minus one. Underflow with nonzero reload sets IRQA bit 5 or 6 and reloads the counter. Zero reload wraps silently. The first 24 timer accesses and final counters are logged separately.

The tracer advances one nominal 500 ns tick per 100 guest instruction hooks for reproducible polling tests. This is a diagnostic approximation. It does not measure host time or model instruction costs. The synthetic ARM test chooses periods of 31 and 258 ticks to check snapshots, repeated expiry and interrupt acknowledgement. These are test inputs, not measured ROM settings.

### IOCR and temporary CMOS

The 4 MiB ROM on MiSTer reprogrammed VIDC20 for a 640 by 256 display window inside an 832 by 288 border. At PC 0x12274 it wrote 0xFF to IOMD IOCR (0x03200000). This releases SCL and SDA. It does not by itself establish that the ROM has addressed a device.

IOCR now exposes clock and data on bits 1 and 0, bit 2 high and flyback low until the optional Desktop test submits Return. The PCF8583 model at 7-bit address 0x50 supports pointer writes, sequential data, repeated START and ACK/NACK. Its 256 bytes start at zero unless the Apps test seeds MouseStep and the checksum. Calendar registers 1–6 are refreshed from host UTC on reads of the low register block, with hundredths set to zero. There is no settings file, alarm or persistent state. A synthetic ARM test writes and verifies A5 and 5A and checks rejection of address 0x51. Only the initial IOCR store comes from the hardware observation.

### SA-110 CP15 before address translation

On the DE10-Nano, the 4 MiB ROM reached MCR p15,0,r2,c1,c0,0 at PC 0x155D4 with r2 = 0x70. This preserves the reset control value. Bit zero remains clear, so physical addressing continues.

The tracer records up to 32 CP15 accesses. It supports the CPU ID, selected little-endian control values, a 16 KiB aligned table base, domain access and fault register latches. Cache and TLB maintenance invalidate the interpreter fetch pointer. There is no cache timing simulation. Enabling the MMU prints the requested control value, TTBR and DACR. Include these lines in test reports.

The QEMU test replays the observed write and then uses synthetic values to check register readback and the translation boundary. Its stop at PC 0x15610 is deliberately constructed.

### IOMD I/O timing and external DMA control

The 4 MiB ROM on MiSTer advanced past DMARQ and set both ROM control registers to 0x02 and VREFCR to 0x41. At PC 0x155A8 it issued STRB r0,[r12,#0xC4] with value 0x14. The tracer now stores the low byte of writes to IOTCR (0x032000C4), ECTCR (0x032000C8) and DMAEXT (0x032000CC) independently, following the original Risc PC variant in RPCEmu. These registers support readback only in terms of device behaviour. Bus wait states and external DMA transfers are still pending.

The regression reconstructs the last four observed stores and adds synthetic writes to ECTCR and DMAEXT. The guest verifies all three registers and VREFCR using both word and byte loads before deliberately stopping at 0x032001FC.

### DMA register writes and border-only video

The 4 MiB ROM sent 29 VIDC20 commands and reached STRB r12,[r12,#0x1F4] at PC 0x1553C. Following RPCEmu, writes to DMAST and DMARQ are logged and ignored. They neither change DMAMSK nor acknowledge an interrupt. VIDCUR, VIDEND, VIDSTART, VIDINIT and VIDCR support register readback with IOMD masks. The tracer does not transfer video data.

The observed border spans 768−128 by 513−33, or 640 by 480. The vertical display end (32) precedes its start (33), so RPCEmu would show only the border. The last border colour was 0x707070. A later trace may program different bounds. The QEMU regression replays these bounds and the observed store, adds synthetic readback tests and deliberately stops on 0x032001FC.

### VIDC20 command trace

On the DE10-Nano the 4 MiB ROM reached STRNE r0,[r1],#0 at PC 0x16C8 with a write to 0x03400000. The v0.0.7 trace did not record r0. The destination alone cannot identify the command.

Following [RPCEmu's decoder](https://github.com/andrewtimmins/rpcemu-extended/blob/94f7c9aed4af04a4b26bcb47e181da1e5480ef57/src/vidc20.c), word stores in 0x03400000–0x037FFFFF select registers through the data word. The tracer logs the first 64 control and four palette data writes, tracks the palette index and stores raw register values. At a stop, it reports counts and a display window if all four display bounds form a valid rectangle. This is diagnostic state only. It does not generate pixels, sound or timing events.

The synthetic test supplies its own command words, including a palette wrap from 255 to 0 and a 640 by 480 window. Neither the first command nor the test resolution is a prediction of the real ROM's settings.

### Risc PC board input

The 4 MiB ROM read IOMD ID bytes E7 and D4, wrote VREFCR = 01 again and reached opcode E4900000 at PC 0x16B4. The board port at 0x03310000 returns 0x70 for byte and word reads. This follows RPCEmu's iomd_mouse_buttons_read with all three active-low buttons released, VGA selected and 16-bit sound indicated. The Apps test can press Select by clearing bit 6. Host mouse events, video output and audio playback are still pending.

The QEMU regression checks the value loaded into r0 by the observed opcode and a separate byte load. It deliberately probes 0x03310004 to verify the port has not been mapped too broadly. That probe is synthetic.

### Interrupt state at power-on

The 4 MiB ROM on MiSTer wrote VREFCR = 01 at PC 0x15D8 and read IRQSTA at PC 0x15E8. The expected initial status is 0x90 (power-on reset 0x10 and permanent force bit 0x80). All masks start at zero. IRQRQA reads return masked status. Writing ones clears the corresponding status bits except the force bit.

The tracer models status, request and mask registers for IRQA, IRQB, IRQC, IRQD, FIQ and DMA. In the IOMD log, lines=0 means neither CPU line is asserted, 1 means IRQ, 2 means FIQ and 3 means both. These are line levels before the CPU's own interrupt masks. FIQ still stops the tracer. The synthetic regression recreates the two observed accesses and then exercises acknowledgement and masking with test instructions.

### IOMD reset registers

The 4 MiB hardware trace reached STR r2,[r1] at PC 0x15D8, targeting 0x0320008C (VREFCR). The tracer now models the low-byte latches for VREFCR and ROMCR0/1 and returns Risc PC chip ID bytes E7/D4 and version 0. It accepts DRAMCR and FSIZE writes without simulating their timing, following the [RPCEmu IOMD implementation](https://github.com/andrewtimmins/rpcemu-extended/blob/94f7c9aed4af04a4b26bcb47e181da1e5480ef57/src/iomd.c). The first 32 supported IOMD accesses are logged. Other registers stop the trace.

The synthetic test supplies its own R2 value, checks readback and deliberately reads an unsupported register at 0x032001FC. This final stop is a test assertion and does not predict the real ROM's next access.

### ROM mirror regression

The first hardware trace stopped at PC 0x680 on a read from 0x0080065C. Following RPCEmu's physical read mapping, the high 8 MiB of the 16 MiB ROM window repeat the low half. Thus the read returns the word at offset 0x65C. The cloud tests use synthetic 2, 4 and 8 MiB images with a load at the observed PC followed by a branch into the mirror. The 4 MiB hardware run progressed beyond that read to the VREFCR write.

### Scope

The headless harness runs RPCEmu Extended's C interpreter with CPUModel_SA110, starting at address zero. Data accesses use a minimal physical map (ROM at zero repeated through 16 MiB, 2 MiB VRAM at 0x02000000 and 128 MiB RAM at 0x10000000). All are ordinary process memory. Instruction fetch supports ROM, RAM and VRAM. The harness stops at unsupported accesses, MMU faults, unhandled exceptions or the selected instruction limit. Host keyboard input, live VIDC20 scanout, audio playback and DMA data transfers are still missing. The Desktop and Apps tests use scripted guest input and static BMP captures. No FPGA bitstream is included.

### Sources and reproduction

The [pinned RPCEmu Extended revision](https://github.com/andrewtimmins/rpcemu-extended/tree/94f7c9aed4af04a4b26bcb47e181da1e5480ef57) provides arm.c, arm_common.c and their headers. The build uses TEST to omit host SWIs and snapshots and filters their unused includes in a generated common.c. The new tracer and build script use GPL-2.0-only. See the accompanying source/COPYING and upstream file notices. The ZIP includes the matching source, build recipe and relinkable objects. In its source directory run `sh build.sh` with gcc-arm-linux-gnueabihf installed, or `CC=gcc CPUFLAGS='' sh build.sh` for a native Linux test on a little-endian host.

## v0.0.1 — HPS diagnostic

Build a Linux ARMv7 diagnostic using GitHub Actions. No boot configuration changes are required. ROMs and demo binaries are not distributed here.

Download the icebird-hps-probe artifact from Actions, extract it, transfer the executable to MiSTer, and run `chmod +x icebird-hps-probe && ./icebird-hps-probe` from an executable filesystem over SSH. The probe allocates ordinary process memory, not reserved DMA memory.
