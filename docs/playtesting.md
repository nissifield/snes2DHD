# Playtesting

The Linux build supports stock 2D playback, audio, save states and Controller 1 keyboard and gamepad input. The [M2 preview guide](./m2-preview.md) explains how to reproduce both original HD-2D test scenes.

## Get the desktop preview

Download [Desktop Preview 3](https://github.com/nissifield/snes2DHD/releases/tag/desktop-preview-3) for Fedora 45 on Linux x86-64. Extract the desktop archive and run `python3 launcher.py` in the extracted folder. Select your own legally obtained ROM and enable HD-2D. The launcher recognises supported revisions by file hash. A matching source archive and SHA256SUMS are on the same release page.

## Check playback timing

Try the same area in a window and in fullscreen. Listen for interruptions in the music while walking, opening the pause menu and resuming. Compare Stock 2D and HD-2D with **F2**. If the sound stutters, report the game revision, scene, display resolution, graphics mode, **F3** setting, GPU and audio device. Keep your saves and ROM private.

## Check your ROM revision

Calculate the ROM file's SHA-256 locally. Replace the example path with your own file.

Linux (`sha256sum`):

```sh
sha256sum "/path/to/your-game.sfc"
```

Windows PowerShell (`Get-FileHash`):

```powershell
Get-FileHash -Algorithm SHA256 "C:\Games\your-game.sfc"
```

Compare the full hash locally with the profile's supported ROM hashes to check the revision. For a public report, use **only the first 8 hex characters** of the SHA-256 as the revision hash prefix.

## Compare profile on and off

In gameplay, press **F2** to switch between stock 2D and HD-2D in the same scene. Look for missing tiles, misplaced sprites, distracting lighting or depth, and anything that makes the game harder to read. Note the profile and preview version you used. In Chrono Trigger, try the fountain at Leene Square and the command window in the Gato fight. In Terranigma, compare the rooflines and doorways in Crysta.

## File a Playtest report

Open the repository's [issue forms](https://github.com/nissifield/snes2DHD/issues/new/choose) and choose **Playtest**. Include:

- **Game**, including region (for example, Terranigma PAL/EU or Chrono Trigger US).
- **Revision hash prefix:** the first 8 hex characters of your ROM's SHA-256 only.
- **Profile version** tested.
- **What looked wrong:** where it happened, how to reach it, and whether toggling the profile off fixed it.
- **Screenshot of the emulator output** showing the problem; attach it to the report, not the repository.

Never attach ROMs or save files. Keep real-game FrameState dumps local too.
