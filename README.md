# RiscPC MiSTer — Icebird Edition

Built for the Demoscene.

Experimental HPS/FPGA hybrid Acorn RiscPC implementation for the original DE10-Nano. Target: StrongARM SA-110 compatibility, 128 MiB RAM (optional 96 MiB), 2 MiB VRAM, IOMD and VIDC20, RISC OS 3.70. Reference demo: https://www.pouet.net/prod.php?which=22327

## Milestone 0

Build a Linux ARMv7 diagnostic using GitHub Actions. This is not yet a RiscPC emulator or FPGA core. No boot configuration changes are required. ROMs and demo binaries are not distributed here.

Download the icebird-hps-probe artifact from Actions, extract it, transfer the executable to MiSTer, and run `chmod +x icebird-hps-probe && ./icebird-hps-probe` from an executable filesystem over SSH. The probe allocates ordinary process memory, not reserved DMA memory.
