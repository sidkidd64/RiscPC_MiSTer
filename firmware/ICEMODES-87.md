# Icebird 87 on an existing 86 HD installation

Update the matching ARM helper and RBF and add the tool floppy. Keep your ROM and hard drives.

* `_Computer/RiscPC.rbf`
* `games/RiscPC/Icebird/cpu82`
* `games/RiscPC/IceModes.adf`

Restart MiSTer so the helper is reloaded. If needed, start Scripts → RiscPC_82 for the current session. Select Computer → RiscPC, then hold either Windows key and press F12 to open the OSD. The new title card shows WIN+F12. With the OSD closed, F1 through F12 are available in RISC OS.

## First test

Leave Boot :4 at HD4-46. Choose the desired data drive, Floppy :0 → IceModes, Load IceModes → Manual, Diagnostics → Off and Start desktop. Open :0 in RISC OS. Double-click Doom320 for a 320 × 200 desktop with 256 colours or Modes for 800 × 600 with 256 colours. Both commands replace the mode list for this session. No game is included or launched. Check the game itself for its display settings. The live log should say `screen=320x200/8` during gameplay.

With StrongARM 128M and the HD4-46 or HD4-Plus preset, Load IceModes → At boot optionally selects the tool disk monitor file in the temporary PreDesk overlay. Stop the desktop after a RISC OS shutdown. Select Empty and restart for the original monitor. The temporary changes to :4 are discarded at Stop.

## Limits

The 40 timings are for the emulated VIDC20 only. RISC OS chooses which depths to offer. The transport remains VGA or SVGA. The test matrix exercises 230 raster/depth pairs in 2 MiB. It does not imply 230 desktop menu options or compatibility with every numbered mode.

The controller reports a single drive. It reads raw sector dumps at 360, 640, 720, 800, 1440 and 1600 KiB. Select ADF, ADL, IMG or DSK in From SD → Select :0 before Start. Writes, format, flux data, unusual track layouts and live swapping are unsupported. Index timing is 300 rpm. Transfer timing is approximate.

The observed SA-110 CP8 read can enter the guest Undefined handler. Test the installed application on hardware before treating that as compatibility.

## Reproduce both disks

From the repository root, with new output names

```sh
python3 -B firmware/icemodes87.py firmware/IceModes.mdf IceModes.adf
python3 -B firmware/mdf_hdf87.py firmware IceModes.hdf
```

The optional data-only hard disk can be used via Data :5 → From SD to test the mode list independently of :0. It occupies the second drive. Open Messung87.html locally for log analysis. The source distribution retains its GPL licences.
