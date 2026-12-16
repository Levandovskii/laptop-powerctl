# laptop-powerctl

[![CI](https://github.com/Levandovskii/laptop-powerctl/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/Levandovskii/laptop-powerctl/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
[![Latest release](https://img.shields.io/github/v/release/Levandovskii/laptop-powerctl)](https://github.com/Levandovskii/laptop-powerctl/releases)
[![C++23](https://img.shields.io/badge/C%2B%2B-23-blue.svg)](https://en.cppreference.com/w/cpp/23)
[![Platform: Linux](https://img.shields.io/badge/platform-Linux-lightgrey.svg)]

Power policy and discrete GPU control for laptops.

`laptop-powerctl` follows the AC adapter and applies one policy per power
source: the power-profiles-daemon profile, kernel power knobs, the backlight,
battery care, the discrete GPU state and the hooks from `hooks.d`. A user-level
`watch` process reacts to source changes; a short-lived setuid helper performs
the privileged writes. There is no root daemon.

The same binary is available as the short `lpctl` symlink.

## Features

- AC/battery policy with a manual profile override until the source changes
  while `watch` is running.
- power-profiles-daemon profile per source (`AC_PROFILE`,
  `BATTERY_PROFILE`).
- Kernel power knobs: HDA audio power saving, iwlwifi power saving, USB
  charging and USB autosuspend.
- Backlight policy per source (`AC_BRIGHTNESS`, `BATTERY_BRIGHTNESS`,
  `BACKLIGHT`); the write goes through the helper.
- Global battery care: a percent charge threshold (`CHARGE_LIMIT`) and Lenovo
  `conservation_mode` (`CONSERVATION_MODE`), independent of each other.
- Discrete GPU power per source (`AC_GPU`, `BATTERY_GPU`) with runtime PM,
  the legacy ACPI `_OFF`/`_ON` path, or no action (`GPU_OFF_METHOD`).
- `gpu status`, `gpu on`, `gpu off`, `gpu load`, `gpu unload`, `gpu pin` and
  `gpu run`; NVIDIA and AMD runtime PM, with the AMD path experimental.
- `charge`, `charge set` and the policy step for battery care.
- Executable hooks in `hooks.d` with the resolved event, profile and GPU
  action in the environment.
- Configuration layers, `config show`/`path`/`validate`, a man page and shell
  completions for bash, zsh and fish.
- Graceful no-ops on machines without a discrete GPU.

## How it works

`policy apply` runs the whole set for one source, in this order:

1. the PPD profile;
2. the backlight;
3. the kernel power knobs;
4. battery care;
5. the discrete GPU action;
6. the PPD trickle-charge action;
7. the hooks.

The steps that only set a kernel or firmware knob warn and continue when the
attribute is absent, so the rest of the policy still applies. A configured
backlight failure, a GPU failure, a hook failure or a failed PPD profile marks
the application as failed.

`watch` runs as the desktop user, polls the AC adapter and applies the policy
when the source changes. Changing the PPD profile by hand is treated as a
deliberate choice and is kept until the source changes. The boot oneshot is a
separate root process that applies the policy once and exits; it reads the
system configuration and the invoking root user's own configuration
(`$HOME/.config/laptop-powerctl/config` for `HOME=/root`). The user
configuration is applied when `watch` starts in the session.

Privileged writes go through `laptop-powerctl-helper`, a setuid binary that
runs one fixed operation per invocation and exits. It is not a daemon and does
not stay running; the only state it records is the last USB autosuspend value
in `/run/laptop-powerctl` for the udev rule. Concurrent operations are
serialised with a lock file.

## Requirements

- Linux laptop with the usual `power_supply`, `backlight` and PCI sysfs.
- `power-profiles-daemon` and `powerprofilesctl`.
- A C++23 compiler, CMake 3.25+ and Ninja to build.
- Catch2 3 only when building the tests.

| Dependency | Needed for |
| --- | --- |
| `power-profiles-daemon` | required: the PPD profile is part of every policy |
| `acpi_call` | optional: `GPU_OFF_METHOD = acpi` |
| `nvidia-smi` | optional: NVIDIA GPU draw in `status` and `gpu status` |
| `notify-send` | optional: desktop notification after a policy |
| `udev` | optional: the boot wait and USB hotplug handling |
| `brightnessctl` | not used; manual backlight control only |
| `niri`, `jq` | only the example hook in `contrib/` |

## Build and test

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DLAPTOP_POWERCTL_WERROR=ON
cmake --build build
ctest --test-dir build
```

`-DLAPTOP_POWERCTL_WERROR=ON` is optional; release builds do not enable it by
default.

## Install

Build as your user, install as root:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build build
sudo ./install.sh
```

`install.sh` accepts `--prefix`, `--destdir`, `--build-dir`, `--uninstall`,
`--purge`, `--dry-run` and `--help`. It installs:

- `laptop-powerctl`, the `laptop-powerctl-helper` setuid helper and the `lpctl`
  symlink;
- the man page, bash/zsh/fish completions and the hook example;
- the systemd unit and the OpenRC oneshot;
- the udev rule for USB autosuspend;
- `/etc/laptop-powerctl.conf` when it does not exist yet.

An existing configuration is kept. If it predates the installed sample,
`install.sh` lists the keys that are missing from it; those keys keep their
defaults until you add them. The script does not edit `~/.config`; it prints
only the user steps that are still missing.

The helper is installed as `root:wheel` or `root:sudo`, mode `4750`, and the
installer refuses a prefix on a `nosuid` mount. Users outside those groups
cannot call it.

After a real install the script reloads the udev rules. The rule is installed
under `<prefix>/lib/udev/rules.d/`; udev reads that directory for both `/usr`
and `/usr/local`.

### Boot service

`install.sh` installs a oneshot that applies the policy once at boot, before
the display manager. If `AC_GPU = off` or `BATTERY_GPU = off` is configured
for the boot source (both default to `keep`), the discrete GPU is then already
off when a compositor starts, so its DRM nodes never appear; with `keep` the
oneshot leaves the GPU alone. The service waits up to 30 seconds for udev to
settle first; the wait is skipped when `udevadm` is not available.

Both init systems are installed side by side. Enable the one the machine runs:

```sh
# OpenRC
rc-update add laptop-powerctl-boot default
# systemd
systemctl enable laptop-powerctl-boot.service
```

`install.sh` prints the command that is still missing for the running init and
never enables the service itself. The systemd unit is installed under
`<prefix>/lib/systemd/system`; with another prefix, copy it to
`/etc/systemd/system` before enabling it.

The oneshot only covers boot. Start `watch` with the session so later AC and
battery changes are handled. For niri, add this line to
`~/.config/niri/config.kdl` if it is missing:

```kdl
spawn-at-startup "laptop-powerctl" "watch"
```

then restart niri so it reads the configuration.

### Uninstall

```sh
sudo ./install.sh --uninstall
sudo ./install.sh --uninstall --purge   # also remove /etc/laptop-powerctl.conf
```

The manifest removes the installed files. `--purge` additionally removes the
system configuration; the user configuration and hooks are never touched.

## Quick start

```sh
laptop-powerctl status
laptop-powerctl policy show
laptop-powerctl policy apply --source battery --dry-run
laptop-powerctl policy apply --source battery
```

## Commands

| Command | Purpose |
| --- | --- |
| `status [--json]` | source, charge, PPD profile, power draw, GPU state |
| `policy apply [--source ac\|battery\|auto] [--dry-run] [--json]` | apply the policy |
| `policy show [--json]` | resolved policy for the current source |
| `gpu status [--json]` | vendor, method, draw, runtime state, pin, busy |
| `gpu on\|off [--dry-run]` | cut or restore discrete GPU power now |
| `gpu load\|unload [--dry-run]` | load or unload the NVIDIA modules |
| `gpu pin on\|off` | prevent or allow power-off; does not power on |
| `gpu run <command> [args...]` | power on, run, power off (alias: `gpu-run`) |
| `charge [--json]` | battery charge limit, start threshold, conservation mode |
| `charge set <percent\|on\|off> [--dry-run] [--json]` | set the threshold or conservation through the helper |
| `hook list` | show every entry in `hooks.d` and its state |
| `hook run ac\|battery` | run the hooks now for one event |
| `watch [--once]` | follow AC/battery in the foreground |
| `watch status [--json]` | report whether `watch` is running |
| `watch reload` | ask the running `watch` to re-read the configuration |
| `config show [--json]` | effective configuration with origins |
| `config path` | paths of the system and user configuration |
| `config validate` | fail on unknown keys or invalid values |
| `completion bash\|zsh\|fish` | print a completion script |
| `version` | print the version |
| `help [command]` | print help |

Global options:

| Option | Meaning |
| --- | --- |
| `--root <dir>` | alternate sysfs root; intended for tests |
| `--config <file>` | extra configuration layer, applied last |
| `--color auto\|always\|never` | colour mode for human output |
| `-v`, `--verbose` | log informational messages to stderr |
| `-q`, `--quiet` | suppress warnings and confirmations, never errors or JSON |

`policy apply --json` prints one object with `source`, `ok` and the resolved
`gpu` state. `status --json`, `policy show --json`, `gpu status --json`,
`charge --json`, `watch status --json` and `config show --json` print their own
objects; field names are stable.

## Configuration

Configuration is read in layers, later layers win:

1. `/etc/laptop-powerctl.conf`
2. `~/.config/laptop-powerctl/config`
3. every `--config <file>` passed on the command line

The sample in `etc/laptop-powerctl.conf` documents every key. Use:

```sh
laptop-powerctl config show
laptop-powerctl config path
laptop-powerctl config validate
```

`config show` prints each value and its origin. `config validate` fails with
exit code 2 on an unknown key or an invalid value. Unknown keys are reported,
not silently accepted.

### All keys

| Key | Default | Meaning |
| --- | --- | --- |
| `AC_PROFILE` | `balanced` | PPD profile on AC: `performance`, `balanced`, `power-saver` |
| `BATTERY_PROFILE` | `power-saver` | PPD profile on battery |
| `AUDIO_POWER_SAVE` | `1` | set `snd_hda_intel/power_save` to 1 on battery, 0 on AC |
| `WIFI_POWER_SAVE` | `0` | set `iwlwifi/power_save` to Y on battery, N on AC |
| `USB_AUTOSUSPEND` | `0` | set USB `power/control` to `auto` on battery and `on` on AC |
| `TRICKLE_CHARGE` | `auto` | PPD `trickle_charge` action: `auto`, `on`, `off` |
| `BACKLIGHT` | empty | backlight device from `/sys/class/backlight`; empty selects automatically |
| `AC_BRIGHTNESS` | `keep` | `keep` or a percent from 1 to 100 on AC |
| `BATTERY_BRIGHTNESS` | `keep` | `keep` or a percent from 1 to 100 on battery |
| `CHARGE_LIMIT` | `keep` | `keep` or a percent from 1 to 100 in `charge_control_end_threshold` |
| `CONSERVATION_MODE` | `auto` | Lenovo `conservation_mode`: `auto`, `on`, `off` |
| `AC_GPU` | `keep` | dGPU action on AC: `on`, `off`, `keep` |
| `BATTERY_GPU` | `keep` | dGPU action on battery |
| `GPU_OFF_METHOD` | `auto` | `auto`, `runtime-pm`, `acpi`, `none` |
| `NOTIFY` | `1` | show a desktop notification after a successful policy |
| `POLL_INTERVAL_MS` | `2000` | `watch` polling interval, at least 200 |
| `HOOK_TIMEOUT` | `10` | seconds per hook, clamped to 1..600 |
| `COLOR` | `auto` | `auto`, `always`, `never` |

USB charging is not a key: when the platform exposes a `usb_charging`
attribute, the policy sets it to 1 on AC and 0 on battery.

## Policy details

`policy apply --source auto` reads the current source from the `power_supply`
devices. The default is `auto`. With `--dry-run` the command prints the
resolved actions and calls neither the helper nor the hooks; no file or kernel
setting is changed.

A profile changed by hand with `powerprofilesctl set` is kept by `watch` until
the power source changes; `policy apply` restores the configured profile
without touching the cable.

A failed PPD profile, a failed configured backlight, a failed GPU step or a
failed hook marks the application as failed. Kernel knobs, battery care and
conservation warnings do not fail the policy: they are best-effort because the
attributes differ between laptops.

## Backlight policy

The screen backlight is part of the policy, not a command of its own:

| Key | Default | Meaning |
| --- | --- | --- |
| `BACKLIGHT` | empty | backlight device name; empty selects automatically |
| `AC_BRIGHTNESS` | `keep` | `keep` or a percent from 1 to 100 |
| `BATTERY_BRIGHTNESS` | `keep` | `keep` or a percent from 1 to 100 |

Without `BACKLIGHT`, the device is the backlight whose `device` symlink reaches
the PCI device with `boot_vga` set to 1, falling back to the first backlight in
name order with a positive `max_brightness`. Set `BACKLIGHT = intel_backlight`
(or another entry from `/sys/class/backlight`) when the automatic choice is
wrong.

The write goes through the setuid helper, because the `brightness` attribute is
normally root-only. Manual changes are left to `brightnessctl`: it is not a
dependency, and `laptop-powerctl` writes sysfs directly through its helper.

## Battery care

Battery care is independent of the power source, so both keys are global:

| Key | Default | Meaning |
| --- | --- | --- |
| `CHARGE_LIMIT` | `keep` | `keep` or a percent from 1 to 100 |
| `CONSERVATION_MODE` | `auto` | `auto`, `on` or `off` |

`keep` leaves the firmware threshold alone. A percent is written to
`charge_control_end_threshold`. `CONSERVATION_MODE` is the Lenovo/ideapad
`conservation_mode` platform attribute: the embedded controller applies a fixed
limit, not a percentage, and `auto` leaves it alone. Both are written by
`policy apply` through the setuid helper; not every laptop exposes either
attribute. A configured mechanism that is absent produces a warning and does
not stop the rest of the policy. The two mechanisms are independent, so a
machine with only one of them is fully usable.

`charge` shows what the firmware exposes:

```text
device: BAT0
limit: 80%
start: 75%
conservation: off
```

`limit: not supported` means the battery has no
`charge_control_end_threshold`; the `conservation` line is omitted when the
platform has no `conservation_mode`. With `--json` the object always carries
`device`, `limit`, `start`, `conservation` and `conservation_device`, with
`null` for missing values.

```sh
laptop-powerctl charge            # current values
laptop-powerctl charge --json     # stable JSON object
laptop-powerctl charge set 80     # percent threshold through the helper
laptop-powerctl charge set on     # Lenovo conservation mode on
laptop-powerctl charge set off    # Lenovo conservation mode off
```

`charge set <percent>` requires a battery threshold; `charge set on|off`
requires a conservation device. The start threshold is read-only.

`policy apply` enforces `CHARGE_LIMIT` and `CONSERVATION_MODE` whenever they are
not `keep`/`auto`; with `keep` or `auto` it leaves the current firmware value
alone, so a one-off `charge set` stays until another tool changes it.

## Kernel power knobs

The policy applies these attributes when they exist:

- `AUDIO_POWER_SAVE`: `snd_hda_intel/power_save` to 1 on battery and 0 on AC.
- `WIFI_POWER_SAVE`: `iwlwifi/power_save` to Y on battery and N on AC.
- USB charging: a platform `usb_charging` attribute to 1 on AC and 0 on battery,
  when the platform exposes it.
- `USB_AUTOSUSPEND`: every USB device `power/control` to `auto` on battery and
  `on` on AC. It is off by default because some input devices wake slowly.

`USB_AUTOSUSPEND` is also applied to devices plugged in after the policy run.
`policy apply` records the resolved value in
`/run/laptop-powerctl/usb-autosuspend`, and the installed udev rule calls
`laptop-powerctl-helper usb-autosuspend-device` for every new USB device. When
`USB_AUTOSUSPEND = 0`, the recorded value is cleared and the rule does nothing.

`TRICKLE_CHARGE` enables, disables or leaves untouched the `trickle_charge`
action of power-profiles-daemon.

## Hooks

Hooks are executable files in
`${XDG_CONFIG_HOME:-$HOME/.config}/laptop-powerctl/hooks.d/`, run after the
built-in settings for the resolved source. Only regular files with a name that
does not start with `.` and with an executable bit are used; subdirectories and
other files are skipped. Symlinks to executable files are followed. Hooks run
in filename byte order.

Each hook is executed directly, without a shell, with `/dev/null` as standard
input, `$HOME` as the working directory (or `/` when `HOME` is unset), and the
current environment plus:

| Variable | Value |
| --- | --- |
| `LAPTOP_POWERCTL_EVENT` | `ac` or `battery` |
| `LAPTOP_POWERCTL_PROFILE` | the configured profile for that source |
| `LAPTOP_POWERCTL_GPU` | `on`, `off` or `keep` for that source |

Standard output and standard error are captured and printed to standard error,
one line per line, prefixed with `hook <filename>: `. `HOOK_TIMEOUT` seconds
(default 10, clamped to 1..600) limit each hook; on timeout the whole process
group is killed. A non-zero exit or a timeout marks the policy application as
failed, while the built-in settings stay applied and the remaining hooks still
run. Hooks run only in a user session: they are skipped when the process runs
as root, including the boot oneshot, because a root context has no compositor
session.

`hook list` shows every entry and its state: `ok`, `not executable` or
`skipped`. `hook run ac|battery` runs the hooks now with the configured
profile and GPU action for that source. Running `hook run` as root prints that
hooks are skipped and exits 0.

The repository ships one example for niri. Copy it only if you want that
behaviour, then inspect and run the hooks by hand:

```sh
mkdir -p ~/.config/laptop-powerctl/hooks.d
cp /usr/local/share/laptop-powerctl/examples/display-niri.sh \
    ~/.config/laptop-powerctl/hooks.d/10-display-niri.sh
chmod +x ~/.config/laptop-powerctl/hooks.d/10-display-niri.sh
laptop-powerctl hook list
laptop-powerctl hook run battery
```

The example reads `LAPTOP_POWERCTL_EVENT` and sets the refresh rate and
variable refresh rate of the first niri output, keeping the current resolution:
165 Hz with VRR on for AC, 60 Hz with VRR off on battery. It needs `niri`, `jq`
and a live `NIRI_SOCKET`. Adjust the rates in the copied script to match the
panel; run it with `--dry-run` for a manual check.

Refresh rate is deliberately not built in: display control is compositor
specific, and a hook is the extension point.

## Discrete GPU

The discrete GPU is the display controller that is not the boot VGA device.
NVIDIA and AMD vendors are recognised. An Intel discrete GPU is currently not
recognised: `gpu status` reports `vendor: none`, the power commands fail as
unsupported, `gpu load|unload` print that they manage NVIDIA modules only, and
`gpu pin` is a no-op. On a machine whose only display controller is the boot
VGA device there is no discrete GPU, and the GPU commands are no-ops.

Two independent axes control the GPU:

- `gpu on` and `gpu off` cut or restore power; `AC_GPU` and `BATTERY_GPU`
  choose the same action per source with `on`, `off` or `keep` (default
  `keep`).
- `gpu load` and `gpu unload` only load or unload the NVIDIA modules, for
  example to repair a partial stack or to prepare PRIME. They are independent
  of the power settings and are a no-op on AMD.

`GPU_OFF_METHOD` selects how power is cut:

- `auto` (default) uses runtime PM when the device reports runtime D3 support,
  or when it is an AMD device; otherwise it does nothing. It never guesses ACPI.
- `runtime-pm` forces runtime PM and fails when the device does not support it.
- `acpi` forces the legacy ACPI `_OFF`/`_ON` path and fails when the firmware
  path or `acpi_call` is missing.
- `none` never touches GPU power; combining it with `AC_GPU` or `BATTERY_GPU`
  set to `on` or `off` makes the policy fail with an unsupported error.

`auto` does not fall back to ACPI because the firmware method is invasive: it
unbinds the driver and the device leaves the bus until `_ON` runs. Requiring
`GPU_OFF_METHOD = acpi` keeps that choice explicit.

`gpu status` reports the driver state, vendor, resolved method, PCI power
state, draw, pin, busy processes and stale NVIDIA nodes; with `--json` it also
carries a short `reason` when the device is not safe to power off. The human
output does not include `reason`. The driver state is `loaded`, `partial` or
`unloaded` for NVIDIA; for AMD it reports the runtime status (`active`,
`suspended`) instead. Draw comes from `nvidia-smi` on NVIDIA and from the
`amdgpu` hwmon node on AMD when the platform exposes it. A partial NVIDIA
stack is left alone by `keep`; run `gpu load` to finish it.

On AMD, runtime PM is supported and module commands do not apply; the AMD path
is experimental and has not been verified on hardware in this repository. For
runtime PM, a bound driver is normal and does not by itself make the device
unsafe to power off; processes holding the DRM or NVIDIA nodes do.

`gpu pin on` is a latch for a job you start yourself; it does not power the
device on and does not expire. Use `gpu pin off` when the job is done.
`gpu run` does power-on, pin, command and power-off around one command; it
returns the command exit status unchanged. If no method resolves, it falls
back to loading and unloading the modules. A cleanup failure is printed as a
warning and does not change the command exit status.

Powering off refuses to run while the GPU is pinned or while a process holds
its device nodes, with exit code 3. If the driver is loaded but the GPU is
runtime-suspended in `D3cold`, `gpu off` first wakes it to `D0` and then
unloads it; a wake failure keeps the old `reboot required` error. The ACPI path
unloads the NVIDIA modules, unbinds every function of the slot, calls `_OFF`
and waits for `D3cold` or the device to leave the bus. It never unloads the
shared `snd_hda_intel` module.

On a machine without a discrete GPU, `gpu status` reports `none`, `gpu
on|off|load|unload|pin` are successful no-ops, and `gpu run` executes the
command directly.

### `gpu run` and compositors

Under a running compositor the compositor keeps the DRM node open, so the
final power-off can be refused with exit code 3 and the GPU stays on. `gpu run`
warns when other processes already hold the device. Use it at boot, before the
compositor starts, or in a session without one. The command exit status is
still propagated.

## Status

`status` prints the power source, battery capacity and state, the active PPD
profile, the battery power draw, the CPU package power when the platform
exposes RAPL, and the discrete GPU state, power state, draw and method. The
capacity is coloured by level (red below 15 percent, yellow below 30).

`status --json` carries `source`, `capacity`, `state`, `profile`, `power_w`,
`charging`, `cpu_w`, `gpu` (`state`, `power`, `draw_w`, `method`),
`charge_types` and `charge_type`. Missing numeric values are `null`.

`gpu status --json` carries `state`, `vendor`, `method`, `runtime`, `pinned`,
`busy` (objects with `pid` and `name`), `stale_nodes`, `power_state`, `draw_w`,
`acpi_path`, `functions`, `safe_to_off`, `reason` and `stuck_module`.

## Watch

`watch` follows the AC adapter in the foreground:

```sh
laptop-powerctl watch            # follow until interrupted
laptop-powerctl watch --once     # apply once and exit
laptop-powerctl watch status     # running? PID?
laptop-powerctl watch reload     # re-read configuration and re-apply
```

Only one instance may run; it holds a lock file. `watch reload` signals the
running process with `SIGUSR1`; it does not replace the binary, so restart
`watch` after an upgrade. The polling interval is `POLL_INTERVAL_MS` (minimum
200 ms). `watch` runs as the desktop user; hooks are therefore executed, which
is not the case for the root boot oneshot.

## Privileges and security

The binary itself runs as the user. Privileged operations are performed by
`laptop-powerctl-helper`, which is installed setuid root with mode `4750` and
group `wheel` or `sudo`. It accepts callers that are root or members of those
groups, clears the environment and exposes only fixed operations:

- GPU power, module load/unload and the ACPI calls;
- runtime PM writes;
- kernel knob writes, USB autosuspend and USB charging;
- PPD profile and action changes;
- backlight and battery care writes;
- the read-only CPU package power query.

Each call is a separate process with a timeout and a lock in
`/run/laptop-powerctl`; there is no long-running root process. The helper never
accepts an arbitrary command or path. `gpu run` executes the user command as
the user, not through the helper; only its pin and power steps are privileged.

## Files and paths

| Path | Purpose |
| --- | --- |
| `/etc/laptop-powerctl.conf` | system configuration |
| `~/.config/laptop-powerctl/config` | user configuration |
| `~/.config/laptop-powerctl/hooks.d/` | user hooks |
| `$XDG_RUNTIME_DIR/laptop-powerctl-gpu.pin` | manual or `gpu run` pin |
| `/run/laptop-powerctl/usb-autosuspend` | last applied USB autosuspend value |
| `/run/laptop-powerctl/laptop-powerctl-helper.lock` | helper serialisation |
| `<prefix>/lib/udev/rules.d/90-laptop-powerctl-usb.rules` | USB hotplug rule |
| `<prefix>/lib/systemd/system/laptop-powerctl-boot.service` | systemd boot oneshot |
| `/etc/init.d/laptop-powerctl-boot` | OpenRC boot oneshot |

The pin path falls back to `~/.cache/laptop-powerctl/` when `XDG_RUNTIME_DIR`
is unset.

## Exit codes

| Code | Meaning |
| --- | --- |
| `0` | success |
| `1` | runtime or hardware failure: policy step failed, unsupported |
| `2` | usage error, unknown command or invalid configuration |
| `3` | refused by a precondition: GPU pinned or busy, another `watch` instance |

## Shell completion

```sh
source <(laptop-powerctl completion bash)   # bash
source <(laptop-powerctl completion zsh)    # zsh
laptop-powerctl completion fish | source    # fish
```

`install.sh` installs the zsh and fish files under the install prefix. The same
scripts complete both `laptop-powerctl` and the `lpctl` symlink.

## License

MIT. See [LICENSE](LICENSE).
