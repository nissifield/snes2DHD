# Playtesting

The Linux build supports stock 2D playback, audio, save states and Controller 1 keyboard and gamepad input. The [M2 preview guide](./m2-preview.md) explains how to reproduce both original HD-2D test scenes.

## Get the technical preview

Download a Linux preview from the [releases page](https://github.com/nissifield/snes2DHD/releases). It includes a Linux binary tarball (`snes2dhd-linux-x86_64.tar.gz`, requiring a Fedora 44-era runtime and system SDL3), the matching source tarball and `SHA256SUMS`. For game playtests, bring your own legally obtained ROM.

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

On the M2 preview, launch with `snes2dhd --profile /path/to/profile.json /path/to/game.sfc` and press **F2** to switch between stock 2D and HD-2D in the same scene. Look for missing tiles, misplaced sprites, distracting lighting or depth, and anything that makes the game harder to read. Note the profile and preview version you used.

## File a Playtest report

Open the repository's [issue forms](https://github.com/nissifield/snes2DHD/issues/new/choose) and choose **Playtest**. Include:

- **Game**, including region (for example, Terranigma PAL/EU or Chrono Trigger US).
- **Revision hash prefix:** the first 8 hex characters of your ROM's SHA-256 only.
- **Profile version** tested.
- **What looked wrong:** where it happened, how to reach it, and whether toggling the profile off fixed it.
- **Screenshot of the emulator output** showing the problem; attach it to the report, not the repository.

Never attach ROMs or save files. Keep real-game FrameState dumps local too.
