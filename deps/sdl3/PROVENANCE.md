# SDL3 binaries

`bin/` and `include/` hold files from the official SDL 3.2.22 release, used for
Windows builds:

- Release: https://github.com/libsdl-org/SDL/releases/tag/release-3.2.22
  (tag commit `a96677bdf6b4acb84af4ec294e5f60a4e8cbbe03`)
- Archive: `SDL3-devel-3.2.22-VC.zip`, SHA-256
  `093821fcd2b0eafedc86e93713687136872a6556966db036feba2672f58586ed`
  (matches the digest GitHub shows for the release asset)
- `bin/<arch>/` is `lib/<arch>/` from the archive, `include/` is `include/`.

| File | SHA-256 |
|---|---|
| x64/SDL3.dll | `aef021c0dcad063d28817507509ae1df156b4bc33a20cd352ddae68c3c9c5210` |
| x64/SDL3.lib | `bee99e146dfcc3f502a3a4fb811fdcf0570c38de410cb9b39ce8a988f50cd5e2` |
| x64/SDL3.pdb | `4014c7e942351f8e243c0fa8581427d2db75ba753c7c577801cedeab8b45feed` |
| x64/SDL3_test.lib | `0181172eda98bdb83489f8680c32b3ebf704ea6af7eab250e861a9790e49e4ca` |
| x86/SDL3.dll | `51ab4807d02e4b99c59e232df692f287d955538d3e685fa4e4930694b5b39c3f` |
| x86/SDL3.lib | `69fa48b23ec31b15fd5fdf880f844c5c26f31efdaf8a1c4e24625250bf6b38bb` |
| x86/SDL3.pdb | `df04297187b0cf89933738405a7e9f44936f80024c1814cd943ef0eb4c2f403f` |
| x86/SDL3_test.lib | `e80274a53756d9afdef8df2e0d69fd8261b01b805850c26e507aa507a0a9910f` |

`cmake/verify-sdl3.cmake` checks the DLL and import library hashes at configure
time and stops the build if they differ. To update SDL, replace the files from
the new official `-VC.zip`, then update this file, the hashes in
`cmake/verify-sdl3.cmake`, and the pinned commit used on Linux and macOS in
`deps/CMakeLists.txt` and `client/CMakeLists.txt`.

To check the files yourself:

```
sha256sum deps/sdl3/bin/*/*
```
