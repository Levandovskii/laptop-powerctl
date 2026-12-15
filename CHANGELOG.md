# Changelog

All notable changes to laptop-powerctl are documented here.
The format follows [Keep a Changelog](https://keepachangelog.com/en/1.1.0/),
and the project uses [Semantic Versioning](https://semver.org/spec/v2.0.0.html).

## [0.9.0] - 2026-12-15

### Added

- `CHARGE_LIMIT` and the `charge` / `charge set` commands: a global battery
  charge limit written to `charge_control_end_threshold` and applied by
  `policy apply`. `charge_control_start_threshold` is read only.
- `CONSERVATION_MODE` and `charge set on|off`: the Lenovo/ideapad
  `conservation_mode` attribute, a fixed EC limit applied by `policy apply`.
  The percent threshold and the boolean mode are independent and both are
  firmware-dependent, so a laptop that exposes only one of them is fully
  usable.
- A udev rule plus the `/run/laptop-powerctl/usb-autosuspend` state file: a USB
  device plugged in after the policy was applied now receives the same
  autosuspend value instead of keeping the kernel default.
- A saved off record for ACPI `gpu off`: if the firmware removes the device
  from the PCI bus, `gpu status` still sees it, `gpu on` restores the parent
  bridge and the device with `_ON`, rescan and module load, and runtime PM or
  an already-on `gpu on` clears a stale record.

### Changed

- `gpu run` and `gpu-run` pass every argument after the subcommand verbatim to
  the wrapped command, including `--config`, `--root`, `-v` and `-q`; use one
  leading `--` to separate the command when needed.
- `gpu run` warns when other processes already hold the dGPU and forwards
  termination signals to the command before cleaning up. The documentation
  explains that under a running compositor the final power-off can be refused
  and the GPU stays on.
- `--dry-run --json` prints plan lines on standard error and keeps standard
  output as one valid JSON object; `charge set --dry-run --json` prints the
  current state object.
- `charge set` reports the state read back after the helper instead of echoing
  the requested value.
- The shipped sample configuration keeps the conservative GPU settings:
  `BATTERY_GPU = keep` and `GPU_OFF_METHOD = auto`. Existing configurations
  are not changed.
- CLI commands reject irrelevant and extra arguments, and shell completions
  advertise the options actually supported for each subcommand.
- `watch` no longer queries the PPD profile on every healthy tick, keeps a
  genuine manual profile choice after a failed apply, and retries the policy
  when the profile observed at failure time has not changed; hook output is
  bounded while the pipe is drained.
- The boot oneshot documentation notes that root also reads its own config
  layer; the service still applies the policy only when `AC_GPU` or
  `BATTERY_GPU` is configured to `off`.

### Removed

- The `brightness` and `brightness set` commands. The per-source
  `AC_BRIGHTNESS` and `BATTERY_BRIGHTNESS` policy is still applied by
  `policy apply`; manual control is left to `brightnessctl`.

### Fixed

- `install.sh` generates the systemd unit, OpenRC script, udev rule and man page
  at install time with the actual prefix, including `--prefix` and `DESTDIR`.
  Uninstall validates the manifest against an exact allowlist built from the
  build cache, derives the prefix only from the installed main binary entry,
  honors a custom `LAPTOP_POWERCTL_SYSCONFDIR`, and removes only its own files.
- `policy apply --source auto` fails when the power source cannot be
  determined; an explicit `--config` layer must be readable; malformed
  configuration lines are reported and make `config validate` fail.
- AMD: `gpu status` reports `safe_to_off` honestly under runtime PM, draw is
  read from the `amdgpu` hwmon node, module commands are no-ops, and
  `GPU_OFF_METHOD = acpi` is refused instead of touching NVIDIA modules.
- `gpu off` under runtime PM confirms that the device reached `D3cold` before
  reporting success, propagates detection errors and rejects a present
  `power_state` that stays non-`D3cold`, wakes a runtime-suspended device
  before the ACPI path, and the already-on/off shortcut validates the method,
  pin and busy state.
- `gpu pin` is a no-op for an unrecognized vendor and reports pin removal
  failures; removal errors from `gpuPinWrite` are no longer discarded.
- USB autosuspend clears its recorded state when disabled, treats an absent USB
  tree as support absent rather than an I/O error, and rejects malformed helper
  values and dot names.
- Hook timeouts account for output limits and spawn failures are reported as
  such instead of as timeouts.
- The test suite no longer depends on the host `/sys`, `/proc`, `/dev`, D-Bus,
  PPD, NVIDIA, installed helper or current uid, and is safe under parallel
  `ctest`.

### Security

- The helper lock is created with mode `0600`, verified as a regular file owned
  by root and re-chmodded if an older file was `0644`, so an unprivileged user
  cannot hold the helper lock.
- Helper name validation rejects `.`, `..` and hidden names; `usb-autosuspend`
  accepts only `auto` or `on`; uninstall validates manifest paths and uses
  `rm -f --`.
- Core libraries are compiled with `-fstack-protector-strong`; executable link
  hardening remains `-z relro -z now`.

## [0.8.0] - 2026-12-14

### Added

- `install.sh` compares the keys of an existing `/etc/laptop-powerctl.conf` with
  the shipped sample and names the keys that are missing. New settings used to
  appear only in `config show` as defaults, so an upgraded configuration
  silently kept old behaviour.

### Changed

- The human output no longer prints the ACPI namespace path of the dGPU;
  `gpu status --json` keeps `acpi_path`.

### Fixed

- `gpu off` resumes a runtime-suspended GPU before unloading, so a driver-loaded
  device in `D3cold` no longer demands a reboot; only a resume failure does.

## [0.7.2] - 2026-12-14

### Fixed

- The niri display example passed millihertz to `niri msg output`, which
  silently ignored the mode; it now passes hertz (`60.008`, not `60008`).
- `gpu off` no longer reports "already off" while the driver is still loaded.
  The helper also refuses to unload the driver from a powered-off device and
  asks for a reboot, because that unload is the path that used to hang.
- CLI and policy tests no longer read the host `/proc/driver/nvidia` state, so
  they do not change behaviour when the NVIDIA driver version changes its
  runtime D3 report.

## [0.7.1] - 2026-12-10

### Fixed

- A helper lock failure that is not a competing operation, such as an
  unwritable run directory, reports the error and the setuid requirement
  instead of "another operation is in progress"; only a busy lock keeps that
  message and exit code 3.
- A symlink in `hooks.d` is followed, so a linked hook runs; a broken link or
  a link to a non-regular file is still skipped and a link to a
  non-executable file is reported as not executable.
- The policy brightness step is a warning when `BACKLIGHT` is unset and no
  device is found, instead of failing the whole application; an explicitly
  configured device still fails.
- `hook run` as root prints that hooks are skipped as root and exits 0
  instead of producing no output.
- `config validate` rejects an invalid `BACKLIGHT` name and reports it as an
  invalid key.
- `policy show --json` prints `auto` for an unset `BACKLIGHT`, like the text
  output.
- `brightness set` accepts a trailing `%` in absolute and relative values.
- A backlight at 0 reads as 0% instead of 1%; setting 0 is still impossible.
- The exclusive helper lock is no longer taken by the read-only `cpu-power`
  operation, so the `cpu:` line no longer disappears from `status` while
  another helper operation runs.

## [0.7.0] - 2026-12-10

### Added

- `laptop-powerctl brightness` prints the backlight device and its current
  level, as two lines or as one JSON object with `device`, `percent` and `max`.
- `laptop-powerctl brightness set <percent|+step|-step>` sets the backlight
  through `laptop-powerctl-helper brightness-set`, clamping the result to
  1..100; `--dry-run` prints the action and `--quiet` suppresses the
  confirmation.
- The policy applies the brightness for the resolved source after the profile
  and before the sysfs knobs. A failure marks the policy application as failed
  while the remaining steps still run.
- `BACKLIGHT`, `AC_BRIGHTNESS` and `BATTERY_BRIGHTNESS` configuration keys;
  `config show` lists them with their origins and `policy show` prints them in
  text and JSON.
- Automatic device selection prefers the backlight whose `device` symlink
  reaches the PCI device with `boot_vga` set to 1, then the first name with a
  positive `max_brightness`.
- The command appears in help, the bash/zsh/fish completions and the man page.

## [0.6.2] - 2026-12-10

### Changed

- The man page no longer presents the niri display example as part of the normal
  setup. It is one optional example, described as such, like in the README.

## [0.6.1] - 2026-12-10

### Changed

- `install.sh` no longer prints instructions for installing the niri display
  example. The example is one optional contribution, not a step of the
  installation; the README describes it as such.

## [0.6.0] - 2026-12-10

This release replaces the command-in-config hooks with a hooks directory.

### Changed

- Hooks are executable files in
  `${XDG_CONFIG_HOME:-$HOME/.config}/laptop-powerctl/hooks.d/`, run in
  filename byte order after the built-in settings. Each file is executed
  directly, without a shell, from `$HOME` with standard input on `/dev/null`;
  its output is printed to standard error prefixed with `hook <filename>: `.
  Subdirectories and non-executable files are skipped.
- Hooks receive `LAPTOP_POWERCTL_EVENT`, `LAPTOP_POWERCTL_PROFILE` and
  `LAPTOP_POWERCTL_GPU` in the environment. A non-zero exit or a timeout still
  marks the policy application as failed, but the remaining hooks run.
- The example `contrib/display-niri.sh` is event-driven and argument-free: it
  reads `LAPTOP_POWERCTL_EVENT` and selects 165 Hz with VRR on for AC or 60 Hz
  with VRR off for battery. `install.sh` prints the copy and `chmod` steps for
  `~/.config/laptop-powerctl/hooks.d/` instead of writing into a user's home.
- The execution layer takes a `SpawnOptions` working directory, environment and
  process-group flag, built with `posix_spawn`; the existing captured runner is
  unchanged for its callers.

### Removed

- The `HOOK_ON_AC` and `HOOK_ON_BATTERY` configuration keys. They are now
  unknown keys. `HOOK_TIMEOUT` remains the per-hook timeout.

### Added

- `laptop-powerctl hook list` shows the hooks directory and every entry as
  `ok`, `not executable` or `skipped`; a missing directory prints `no hooks`.
- `laptop-powerctl hook run ac|battery` runs the hooks now with the configured
  profile and GPU setting and exits 1 when any hook failed.
- The commands appear in help, the bash/zsh/fish completions and the man page.

## [0.5.0] - 2026-12-10

### Added

- A systemd oneshot, `laptop-powerctl-boot.service`, installed under
  `<prefix>/lib/systemd/system` next to the OpenRC script. `install.sh` detects
  the running init and prints the matching enable command; it never enables the
  service itself.

### Changed

- `modprobe` is resolved through `PATH` instead of a hardcoded
  `/sbin/modprobe`, and the OpenRC script no longer calls `/usr/bin/udevadm`
  directly. This fixes eudev and split-usr systems; the helper still runs
  external tools with a fixed `PATH` of `/usr/sbin:/sbin:/usr/bin:/bin`.
- The README documents both boot services and their dependencies, and states
  that a manual `powerprofilesctl set <profile>` is kept until the power source
  changes.

## [0.4.2] - 2026-12-10

### Changed

- The text output no longer uses parentheses. The GPU block and the list of
  processes that hold the device are trees, and `gpu status` names the module
  state `driver:` so that `state:` always means the PCI power state. The JSON
  output is unchanged.

## [0.4.1] - 2026-12-10

Fixes three failures found on real hardware after 0.4.0.

### Fixed

- The boot oneshot waits for udev to settle, up to 30 seconds, before it
  applies the policy. Without it the oneshot could power the GPU off while udev
  was still loading `nvidia`, which left a half-initialised driver.
- A module stuck in the `Unloading` state is detected before `delete_module` is
  called, so the helper no longer blocks in an uninterruptible sleep; it
  reports that a reboot is required. `gpu status` shows `stuck_module` and
  `safe_to_off: false` with reason `stuck`.
- GPU operations in the helper are serialised with a lock file in
  `/run/laptop-powerctl`, so the watch and a manual `gpu off` can no longer
  unload the same module at the same time.

## [0.4.0] - 2026-12-09

This release makes the tool the full power policy for the machine:
per-source GPU power with a selectable method, user hooks after the
built-in settings, an OpenRC oneshot for boot, and the rename to
laptop-powerctl. It also hardens the runtime: a signal still cleans up
`gpu run`, timeouts kill whole pipelines, USB-C chargers count as AC, and
configuration, sysfs, lock-file and ACPI errors are reported instead of
hidden.

### Added

- An OpenRC oneshot, `laptop-powerctl-boot`, applies the power policy once at
  boot in the default runlevel before the display manager starts, so the
  discrete GPU is already off when a compositor starts. It runs after
  `power-profiles-daemon`, and `install.sh` reports the missing `rc-update`
  step.
- `HOOK_ON_AC` and `HOOK_ON_BATTERY` run a shell command after the built-in
  settings for the resolved power source; `HOOK_TIMEOUT` caps it at 10 seconds
  by default. Hooks are skipped as root, and a failing hook marks the policy
  application as failed while the built-in settings stay applied.
- `contrib/display-niri.sh`, installed as
  `share/laptop-powerctl/examples/display-niri.sh`, sets the refresh rate and VRR
  of the niri output from a hook.
- `AC_GPU` and `BATTERY_GPU` (`on`, `off`, `keep`, default `keep`) choose the
  GPU power action per source, and `GPU_OFF_METHOD` (`auto`, `runtime-pm`,
  `acpi`, `none`, default `auto`) chooses how power is cut. `auto` never falls
  back to ACPI.
- `gpu load` and `gpu unload` load or unload the NVIDIA modules independently
  of the power settings.
- `gpu status` reports the resolved `method`, `safe_to_off` and a short
  `reason`; `status` and `status --json` report the GPU `power_state` and
  `method`.

### Changed

- GPU power is driven by `AC_GPU`, `BATTERY_GPU` and `GPU_OFF_METHOD` instead
  of `GPU_ECO`. `gpu on` and `gpu off` cut or restore power; module loading and
  unloading moved to `gpu load` and `gpu unload`. `gpu run` powers the device
  on and off when a method resolves and falls back to modules otherwise.
- The project is renamed to `laptop-powerctl`. The short symlink is now `lpctl`
  and the system configuration file is `/etc/laptop-powerctl.conf`; the niri
  compositor is no longer a requirement.

### Fixed

- The helper loads `acpi_call` with modprobe when `/proc/acpi/call` is absent, so
  `GPU_OFF_METHOD=acpi` works on a fresh boot.
- `usb-autosuspend` skips USB devices that disappear during boot instead of
  failing the whole policy, and names the device on a real write error.
- `status` prints the GPU state, power and method on one line.
- `install.sh --uninstall` also removes the last file listed in the install
  manifest; that entry was skipped when it had no trailing newline.

### Removed

- `GPU_ECO`; an existing configuration that sets it now reports an unknown key
  in `config validate`.
- The `session` command and the generated `~/.config/niri/power-mode.kdl`
  include with its `ignore-drm-device` entries.
- The `display` command and the niri output handling behind it; user hooks
  replace it.
- The `OUTPUT_NAME`, `AC_MODE`, `BATTERY_MODE`, `AC_VRR` and `BATTERY_VRR`
  configuration keys, and the output name, mode and refresh rate fields of
  `status`, `status --json` and `policy show`. An existing configuration that
  sets them now reports unknown keys in `config validate`.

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
