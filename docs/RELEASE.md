# 1.1.0 release candidate

This branch is a staging candidate, not a published release. The default application is now the Qt 6 desktop interface; the old SDL frontend can still be built explicitly.

## Changes since the original release

- CHIP-8, modern SUPER-CHIP and XO-CHIP compatibility profiles.
- Qt desktop window, native ROM picker and searchable library, recent files, four palettes and controller support.
- Interactive debugger with CPU registers, timers, stack, disassembly, memory, stepping, breakpoints and rewind.
- ROM-bound, validated save states and regular-file/size checks on loaded ROMs and states.
- Linux, Windows/UCRT64 and wrapped Nix CI build/test coverage, including reference ROM tests and Linux sanitizers.

## Candidate artifacts

The Release candidate workflow creates an archive, its SHA-256 checksum and real app-window PNGs. It also builds and smoke-tests Linux under Xvfb for screenshots. Download artifacts from the successful workflow run for the exact commit you intend to publish.

For a local Windows/UCRT64 candidate, run in the MSYS2 UCRT64 shell at the repository root:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
bash scripts/package-windows.sh build chip8-windows-x64
```

Package staging copies the Qt Windows platform plugin and executable's transitive DLL imports from the same UCRT64 installation. It includes the bundled smoke ROM, this project's license and README, and installed license files and identities of owning packages. The workflow creates a ZIP and uses the extracted application with a system-only PATH and the Windows Qt backend. Screenshots are emitted by the application's existing smoke path, showing the actual library, display, debugger and compact window.

## Publication checklist (not satisfied solely by green CI)

- [ ] Review candidate changes and ensure the final commit is green on both Build and test and Release candidate.
- [ ] Extract the exact Windows ZIP on a Windows 10/11 x64 machine without Qt or MSYS2. Open a ROM, toggle the debugger (F9), exercise controller/sound if available, save/load and close/reopen. Do not assume hosted-CI testing replaces this check.
- [ ] Inspect captured Qt screenshots; use only the actual app and avoid including private local paths. Update README screenshots after this review.
- [ ] Verify the wrapped Nix package on NixOS. Ordinary Linux users may build from source; the Nix closure is not advertised as a generic portable Linux archive.
- [ ] Review redistribution terms and provide corresponding source/build material for the GPL app and shipped dependencies where required. Package notices alone do not prove all obligations are satisfied.
- [ ] With owner approval, merge the reviewed candidate, tag v1.1.0, publish exact tested assets and checksums, and verify the release downloads.

This workflow only produces candidate artifacts; it cannot tag or publish releases.
