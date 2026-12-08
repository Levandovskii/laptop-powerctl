# Changelog

All notable changes to niri-powerctl are documented here.
The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and the project uses [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [Unreleased]

### Changed

- GPU unloading is driven by `GPU_ECO` and the power source: with `GPU_ECO=1`
  the policy powers the discrete GPU off on battery, and on AC it completes a
  partial NVIDIA stack.

### Removed

- The `session` command and the generated `~/.config/niri/power-mode.kdl`
  include with its `ignore-drm-device` entries.

## [0.3.1] - 2026-11-30

### Added

- MIT license.

### Changed

- Documentation and examples use generic output modes.
- `install.sh` reports only the user steps that are still missing.

### Removed

- The legacy power-supply name fallback; the AC and battery devices must expose `type`.

## [0.3.0] - 2026-11-30

### Added

- Display output, AC mode and battery mode are detected from niri when the
  configuration leaves them empty; the battery mode is the one closest to 60 Hz.
- The GPU power mode is chosen per platform: runtime PM with D3cold support,
  otherwise NVIDIA module unloading. AMD uses runtime PM and remains experimental.
- `gpu status` distinguishes `loaded`, `partial` and `unloaded`; `partial` means
  some NVIDIA modules are present without the DRM module.
- Fish completion, and subcommand-aware zsh completion for both `niri-powerctl`
  and `npctl`.
- CMake install rules with `GNUInstallDirs`, generated man page, generated
  completions under the install prefix, and `PREFIX`/`DESTDIR` support.
- `install.sh` accepts `--prefix`, `--destdir`, `--build-dir`, `--uninstall`,
  `--purge`, `--dry-run` and `--help`.

### Changed

- `install.sh` no longer builds as root and no longer edits `~/.config`; it
  prints the user steps instead.
- `watch reload` re-reads the configuration. It does not replace the running
  binary; restart the daemon after a binary upgrade.
- The helper is resolved next to the `niri-powerctl` binary, so changing the
  install prefix no longer breaks privileged operations.
- Release is the default CMake build type; warnings-as-errors is opt-in with
  `-DNIRI_POWERCTL_WERROR=ON`.

### Fixed

- `AC_PROFILE` and `BATTERY_PROFILE` are validated; `config validate` rejects
  unknown power-profiles-daemon profiles.
- `fallbackDevice` no longer reports an NVIDIA GPU on machines that only have
  `/sys/module`.
- `gpu pin on --dry-run` no longer writes the pin file.
- A normal session now completes a partial NVIDIA stack, so PRIME works after
  switching from eco.
- `watch status` and `watch reload` verify the daemon's lock instead of trusting
  a PID from a stale file.
- `runCaptured` has a timeout; a hung `niri` or `powerprofilesctl` no longer
  blocks the daemon.
- Helper exit codes are propagated, so `Busy` and usage errors are reported
  correctly.
- GPU pin creation is atomic and does not follow symlinks.
- `session set` writes `power-mode.kdl` atomically.
- The success notification is suppressed when the GPU step failed.
- niri output matching is exact; a shorter output name no longer matches a longer one.
- AC and battery devices are detected by `type`.
- `jsonEscape` escapes all control characters below 0x20.

### Security

- The setuid helper clears the environment before running external tools,
  preventing `PYTHONPATH`/`PYTHONHOME` code execution through the Python-based
  `powerprofilesctl`.
- The helper sets a fixed working directory and umask, and the executables are
  built with stack protection and RELRO.
- Lock and pin files use `O_NOFOLLOW` and per-user runtime directories.

## [0.2.0]

- Initial public version: power policy, display mode, eco session, GPU control,
  watch daemon, configuration layers, man page and shell completions.
