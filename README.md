# laptop-powerctl

[![CI](https://github.com/Levandovskii/laptop-powerctl/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/Levandovskii/laptop-powerctl/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
[![Latest release](https://img.shields.io/github/v/release/Levandovskii/laptop-powerctl)](https://github.com/Levandovskii/laptop-powerctl/releases)
[![C++23](https://img.shields.io/badge/C%2B%2B-23-blue.svg)](https://en.cppreference.com/w/cpp/23)
[![Platform: Linux](https://img.shields.io/badge/platform-Linux-lightgrey.svg)]

**English** | [Русский](README.ru.md)

Power policy and discrete GPU control for laptops.

`laptop-powerctl` follows the AC adapter and applies one policy per power
source: the power-profiles-daemon profile, kernel power knobs, the backlight,
battery care, the discrete GPU state and the hooks from `hooks.d`. A user-level
`watch` process reacts to source changes; a short-lived setuid helper performs
the privileged writes. There is no root daemon.

The same binary is installed as the short `lpctl` symlink.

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

The steps that set a kernel knob skip an attribute that is absent on the
machine (reported at info level, visible with `--verbose`), so the rest of the
policy still applies. A configured backlight failure, a GPU failure, a hook
failure or a failed PPD profile marks the application as failed; battery care
and conservation problems are warnings only.

`watch` runs as the desktop user, applies the policy once when it starts,
polls the AC adapter and applies the policy again when the source changes.
Once running, changing the PPD profile by hand is treated as a deliberate
choice and is kept until the source changes. The boot oneshot is a separate
root process that applies the policy once and exits; it reads the system
configuration and the invoking root user's own configuration
(`${XDG_CONFIG_HOME:-$HOME/.config}/laptop-powerctl/config`, typically
`$HOME/.config` for root). The user configuration is applied when `watch`
starts in the session.

Privileged writes go through `laptop-powerctl-helper`, a setuid binary that
runs one fixed operation per invocation and exits. It is not a daemon and does
not stay running. A PPD profile change goes through the helper when possible
and falls back to `powerprofilesctl set`, which polkit may authorise without
the helper. The helper's temporary state lives in `/run/laptop-powerctl`: the
last USB autosuspend value used by the udev rule and, on the ACPI power path,
the record needed by `gpu on` after `_OFF`. Concurrent operations are
serialised with a lock file.

## Requirements

Build dependencies:

- a C++23 compiler and standard library: GCC 14+ or Clang 20+ (both are tested
  in CI);
- CMake 3.25+ and Ninja;
- Catch2 3 when building the tests (`BUILD_TESTING` defaults to `ON`).

Runtime:

- a Linux laptop with the usual `power_supply`, `backlight` and PCI sysfs;
- `power-profiles-daemon` and `powerprofilesctl`; the daemon must be running
  and must be the only CPU frequency/power manager. Tools that set
  `scaling_governor` or fight over `intel_pstate` can make profile changes
  fail with `EBUSY`.

Optional:

| Dependency | Needed for |
| --- | --- |
| `acpi_call` | `GPU_OFF_METHOD = acpi`; the helper loads the module with `modprobe` when needed |
| `nvidia-smi` | NVIDIA GPU draw in `status` and `gpu status` |
| `notify-send` | desktop notification after a policy |
| `udev` | the boot wait and USB hotplug handling |
| `niri`, `jq` | only the example hook in `contrib/` |

`brightnessctl` is not a dependency: use any tool for manual brightness
control; `laptop-powerctl` writes sysfs directly through its helper.

## Build and test

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DLAPTOP_POWERCTL_WERROR=ON
cmake --build build
ctest --test-dir build
```

`-DLAPTOP_POWERCTL_WERROR=ON` is optional; release builds do not enable it by
default. Because `BUILD_TESTING` defaults to `ON`, `ctest` needs Catch2 3. For
a build that only installs the binaries, use `-DBUILD_TESTING=OFF`.

The built binary can be run from the build tree for read-only commands and
dry-runs:

```sh
./build/laptop-powerctl status
./build/laptop-powerctl config show
./build/laptop-powerctl policy apply --source auto --dry-run
```

Privileged writes and `watch`'s policy steps need the installed setuid
`laptop-powerctl-helper`, which only exists after installation.

## Install

Build as your normal user, then install as root with `sudo ./install.sh` (or
`doas ./install.sh`) from your own account:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build build
sudo ./install.sh
```

Run the installer from your normal account, not from a root shell: it uses
`SUDO_USER`/`DOAS_USER` to find your user and installs the helper with group
`wheel` or `sudo`. Your user must be a member of one of those groups. If the
installer is started without an invoking user (for example from a root shell)
and no `wheel` group exists, the helper becomes `root:root` and only root can
call it.

Do not run `laptop-powerctl` itself with `sudo`: it would read root's
configuration and skip hooks; the setuid helper is invoked by the tool.

`install.sh` accepts `--prefix`, `--destdir`, `--build-dir`, `--uninstall`,
`--purge` (with `--uninstall`), `--dry-run` and `--help`. It installs:

- `laptop-powerctl`, the `laptop-powerctl-helper` setuid helper and the `lpctl`
  symlink;
- the man page, bash/zsh/fish completions and the hook example;
- the systemd unit and the OpenRC oneshot;
- the udev rule for USB autosuspend;
- `/etc/laptop-powerctl.conf` when it does not exist yet.

An existing configuration is kept. If it predates the installed sample,
`install.sh` lists the keys that are missing from it; those keys keep their
defaults until you add them. The script does not edit your user
configuration; it prints the boot-service command for the running init and a
reminder for starting `watch`.

The helper is installed as `root:wheel` or `root:sudo`, mode `4750`, and the
installer refuses a real install on a `nosuid` mount. Users outside the chosen
group cannot call it. With `--destdir` the staged install does not set the
ownership or mode itself; the script prints the required `root:<wheel|sudo>`
and `4750` step for the package.

After a real install or uninstall the script reloads the udev rules when
`udevadm` is available (skipped with `--destdir` or `--dry-run`). The rule is
installed under `<prefix>/lib/udev/rules.d/`; udev reads that directory for
both `/usr` and `/usr/local`. With any other prefix, copy the rule to
`/etc/udev/rules.d/`.

The systemd unit is installed under `<prefix>/lib/systemd/system/`; `/usr` and
`/usr/local` are standard systemd search paths, while for another prefix copy
it to `/etc/systemd/system/` before enabling it. The example hook is installed
at `<prefix>/share/laptop-powerctl/examples/display-niri.sh` (`/usr/local` by
default).

## Quick start

Run these as your normal desktop user, without `sudo`:

```sh
laptop-powerctl status
laptop-powerctl policy show
laptop-powerctl policy apply --source auto --dry-run
laptop-powerctl policy apply --source auto
laptop-powerctl watch
```

`policy apply` applies the policy once; `--dry-run` prints what it would do
without changing anything. For automatic switching when the AC adapter is
plugged or unplugged, start `laptop-powerctl watch` with your session (see
Watch and session startup below).

## What changes and how to revert

With the defaults from `etc/laptop-powerctl.conf` the policy touches only:

- the PPD profile: `balanced` on AC and `power-saver` on battery;
- audio power saving (`AUDIO_POWER_SAVE = 1`): `snd_hda_intel/power_save`
  is set to 1 on battery and 0 on AC;
- USB charging: set to 1 on AC and 0 on battery when the platform exposes a
  `usb_charging` attribute.

`USB_AUTOSUSPEND`, `WIFI_POWER_SAVE`, backlight (`AC_BRIGHTNESS`,
`BATTERY_BRIGHTNESS`), GPU (`AC_GPU`, `BATTERY_GPU`) and battery care
(`CHARGE_LIMIT = keep`, `CONSERVATION_MODE = auto`) are off or untouched by
default.

Charge limit and conservation are firmware/EC settings: they persist across a
reboot and after uninstall. Setting `CHARGE_LIMIT = keep` or
`CONSERVATION_MODE = auto` only stops `laptop-powerctl` from changing them; it
does not restore a previous value. Use `charge set` or the firmware settings
to change them back. `AC_GPU = off`/`BATTERY_GPU = off` with
`GPU_OFF_METHOD = acpi` is invasive (see Discrete GPU), and `gpu pin on` does
not expire. `install.sh --uninstall` removes installed files only; it does not
revert runtime settings, stop `watch` or disable the boot service.

## Boot service

`install.sh` installs a systemd unit and an OpenRC script side by side and
prints the command for the running init system, but never enables the service
itself. The service is a oneshot that applies the policy once at boot, before
the display manager. If `AC_GPU = off` or `BATTERY_GPU = off` is configured
for the boot source (both default to `keep`), the ACPI path leaves the
discrete GPU powered off and off the bus before a compositor starts, so its
DRM nodes do not appear. With runtime PM the driver stays bound and its DRM
nodes exist although the device is suspended; with `keep` the oneshot leaves
the GPU alone.

Enable the service for the init system your machine runs, using `sudo`:

```sh
# systemd
sudo systemctl enable --now laptop-powerctl-boot.service
```

```sh
# OpenRC
sudo rc-update add laptop-powerctl-boot default
sudo rc-service laptop-powerctl-boot start
```

The service waits up to 30 seconds for udev to settle before applying the
policy. The systemd unit runs `udevadm settle --timeout=30 || true`, so a
missing `udevadm` does not block boot; the OpenRC script runs the wait only
when `udevadm` is available. On other init systems, run
`laptop-powerctl policy apply --source auto` from your boot script, or start
`watch` in the user session.

## Watch and session startup

`watch` follows the AC adapter in the foreground. It is not installed as a
system service; start it with your desktop session as your normal user. It
applies the policy immediately when it starts (and after `watch reload`), then
again whenever the power source changes:

```sh
laptop-powerctl watch            # follow until interrupted
laptop-powerctl watch --once     # apply once and exit
laptop-powerctl watch status     # running? PID?
laptop-powerctl watch reload     # re-read configuration and re-apply
```

Only one long-running `watch` instance may run; it holds
`$XDG_RUNTIME_DIR/laptop-powerctl-watch.lock`, falling back to
`~/.cache/laptop-powerctl/watch.lock` (or a private directory under `/tmp`
when `HOME` is also unset). `watch --once` applies the policy once and exits
without taking the lock. `watch reload` signals the running process with
`SIGUSR1` and re-applies the configuration; it does not replace the binary, so
restart `watch` after an upgrade. `POLL_INTERVAL_MS` controls the polling
interval (minimum 200 ms). `watch` runs as the desktop user, so hooks are
executed, which is not the case for the root boot oneshot. Stop it with
Ctrl-C when running in the foreground, or terminate the reported PID.

For niri, add this line to `~/.config/niri/config.kdl` if it is missing:

```kdl
spawn-at-startup "laptop-powerctl" "watch"
```

then restart niri so it reads the configuration. Other desktop environments
can start `watch` through an XDG autostart entry, for example
`${XDG_CONFIG_HOME:-$HOME/.config}/autostart/laptop-powerctl-watch.desktop`:

```ini
[Desktop Entry]
Type=Application
Name=laptop-powerctl watch
Exec=laptop-powerctl watch
```

The entry must run in your graphical user session; do not start `watch` with
`sudo` or from a root service.

## Commands

| Command | Purpose |
| --- | --- |
| `status [--json]` | source, charge, PPD profile, power draw, GPU state |
| `policy apply [--source ac\|battery\|auto] [--dry-run] [--json]` | apply the policy |
| `policy show [--source ac\|battery\|auto] [--json]` | resolved policy for a source (default: current) |
| `gpu status [--json]` | vendor, method, draw, runtime state, pin, busy |
| `gpu on\|off [--dry-run] [--json]` | cut or restore discrete GPU power now |
| `gpu load\|unload [--dry-run] [--json]` | load or unload the NVIDIA modules |
| `gpu pin on\|off` | prevent or allow power-off; does not power on |
| `gpu run <command> [args...]` | power on, run, power off (alias: `gpu-run`) |
| `charge [show] [--json]` | battery charge limit, start threshold, conservation mode |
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
| `-h`, `--help` | print usage and exit; recognized before a command |
| `--version` | print the version; recognized before a command |

Commands with `--json` print one object per call; field names are stable:
`status`, `policy apply`, `policy show`, `gpu status`, `gpu on|off`,
`gpu load|unload`, `charge` (and `charge show`), `charge set`, `watch status`
and `config show`. `policy apply --json` carries `source`, `ok` and the
resolved `gpu` state.

## Configuration

Configuration is read in layers, later layers win:

1. `/etc/laptop-powerctl.conf`
2. `${XDG_CONFIG_HOME:-$HOME/.config}/laptop-powerctl/config`
3. every `--config <file>` passed on the command line

The sample in `etc/laptop-powerctl.conf` documents every key. Most laptops
only need a few of them, such as `AC_PROFILE`, `BATTERY_PROFILE`,
`AC_GPU`/`BATTERY_GPU`, `CHARGE_LIMIT` and the brightness keys. Use:

```sh
laptop-powerctl config show
laptop-powerctl config path
laptop-powerctl config validate
```

To create or edit the user configuration:

```sh
mkdir -p "${XDG_CONFIG_HOME:-$HOME/.config}/laptop-powerctl"
"${EDITOR:-vi}" "${XDG_CONFIG_HOME:-$HOME/.config}/laptop-powerctl/config"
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
| `AUDIO_POWER_SAVE` | `1` | when 1, set `/sys/module/snd_hda_intel/parameters/power_save` to 1 on battery and 0 on AC; 0 leaves it alone |
| `WIFI_POWER_SAVE` | `0` | when 1, set `/sys/module/iwlwifi/parameters/power_save` to Y on battery and N on AC; 0 leaves it alone |
| `USB_AUTOSUSPEND` | `0` | when 1, set USB `power/control` to `auto` on battery and `on` on AC; 0 leaves devices alone and clears the recorded value |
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

Boolean keys accept `1`/`true`/`on` and `0`/`false`/`off`.

## Policy details

`policy apply --source auto` reads the current source from the `power_supply`
devices. The default is `auto`. With `--dry-run` the command prints the
resolved actions and calls neither the helper nor the hooks; it applies no
sysfs, PPD or battery setting.

`watch` applies the policy at startup and on every source change. A profile
changed by hand with `powerprofilesctl set` while `watch` is running is kept
until the power source changes; `policy apply` restores the configured profile
without touching the cable.

A failed PPD profile, a failed configured backlight, a failed GPU step or a
failed hook marks the application as failed. Kernel knob failures, battery
care and conservation warnings do not fail the policy: they are best-effort
because the attributes differ between laptops.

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
normally root-only. For manual brightness control use any tool you like, for
example `brightnessctl`; `laptop-powerctl` does not depend on it and writes
sysfs directly through its helper.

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
`charge_control_end_threshold`; if no battery device is found at all, `charge`
exits with an error. The `conservation` line is omitted when the platform has
no `conservation_mode`. With `--json` the object always carries `device`,
`limit`, `start`, `conservation` and `conservation_device`, with `null` for
missing values.

```sh
laptop-powerctl charge            # current values
laptop-powerctl charge --json     # stable JSON object
laptop-powerctl charge set 80     # percent threshold through the helper
laptop-powerctl charge set on     # Lenovo conservation mode on
laptop-powerctl charge set off    # Lenovo conservation mode off
```

`charge set <percent>` requires a battery that exposes
`charge_control_end_threshold`; `charge set on|off` requires a platform device
with `conservation_mode`. The start threshold is read-only.

`policy apply` enforces `CHARGE_LIMIT` and `CONSERVATION_MODE` whenever they are
not `keep`/`auto`; with `keep` or `auto` it leaves the current firmware value
alone, so a one-off `charge set` stays until another tool changes it.

## Kernel power knobs

The policy applies these attributes when they exist:

- `AUDIO_POWER_SAVE`: when 1, set
  `/sys/module/snd_hda_intel/parameters/power_save` to 1 on battery and 0 on
  AC; 0 leaves it unchanged.
- `WIFI_POWER_SAVE`: when 1, set
  `/sys/module/iwlwifi/parameters/power_save` to Y on battery and N on AC; 0
  leaves it unchanged.
- USB charging: a platform `usb_charging` attribute to 1 on AC and 0 on battery,
  when the platform exposes it.
- `USB_AUTOSUSPEND`: when 1, every USB device `power/control` to `auto` on
  battery and `on` on AC. It is off by default because some input devices wake
  slowly.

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
one line per line, prefixed with `hook <filename>: `, up to 4096 bytes per
hook; longer output ends with `... (truncated)`. `HOOK_TIMEOUT` seconds
(default 10, clamped to 1..600) limit each hook; on timeout the whole process
group is killed. A non-zero exit or a timeout marks the policy application as
failed, while the built-in settings stay applied and the remaining hooks still
run. Hooks run only as the desktop user: whenever the process runs as root
(effective UID 0), including the boot oneshot or `sudo laptop-powerctl`, hooks
are skipped.

`hook list` shows every entry and its state: `ok`, `not executable` or
`skipped`. `hook run ac|battery` runs the hooks now with the configured
profile and GPU action for that source. Running `hook run` as root prints that
hooks are skipped and exits 0.

The repository ships one example for niri. Copy it only if you want that
behaviour, then inspect and run the hooks by hand:

```sh
config_dir="${XDG_CONFIG_HOME:-$HOME/.config}/laptop-powerctl"
mkdir -p "$config_dir/hooks.d"
cp /usr/local/share/laptop-powerctl/examples/display-niri.sh \
    "$config_dir/hooks.d/10-display-niri.sh"
chmod +x "$config_dir/hooks.d/10-display-niri.sh"
laptop-powerctl hook list
laptop-powerctl hook run battery
```

Adjust the `/usr/local` path if the project was installed with another prefix.
The example reads `LAPTOP_POWERCTL_EVENT` and sets the refresh rate and
variable refresh rate of the first niri output, keeping the current resolution:
165 Hz with VRR on for AC, 60 Hz with VRR off on battery. It needs `niri`, `jq`
and a live `NIRI_SOCKET`. Adjust the rates in the copied script to match the
panel; preview it without changing the display:

```sh
LAPTOP_POWERCTL_EVENT=ac \
    "${XDG_CONFIG_HOME:-$HOME/.config}/laptop-powerctl/hooks.d/10-display-niri.sh" \
    --dry-run
```

`laptop-powerctl hook run` has no `--dry-run` and runs the hooks for real.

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
  or when it is an AMD device; otherwise it resolves to `none` and the power
  commands fail as unsupported. It never guesses ACPI.
- `runtime-pm` forces runtime PM and fails when the device does not support it.
- `acpi` forces the legacy ACPI `_OFF`/`_ON` path (NVIDIA only; rejected on
  AMD) and fails when the firmware path or `acpi_call` is missing.
- `none` never touches GPU power; `gpu on`/`gpu off` fail as unsupported, and
  combining it with `AC_GPU` or `BATTERY_GPU` set to `on` or `off` makes a
  real `policy apply` fail with exit code 1 (a `--dry-run` prints the warning
  and exits 0).

`auto` does not fall back to ACPI because the firmware method is invasive: it
unbinds the driver and the device leaves the bus until `_ON` runs. Requiring
`GPU_OFF_METHOD = acpi` keeps that choice explicit.

`gpu status` reports the driver state, vendor, resolved method, PCI power
state, draw, pin, busy processes and stale NVIDIA nodes; with `--json` it also
carries `reason` (empty when `safe_to_off` is true). The human output does not
include `reason`. The driver state is `loaded`, `partial`, `unloaded` or
`unknown` for NVIDIA; for AMD it reports the runtime status (`active`,
`suspended` or `unknown`) instead. On NVIDIA, draw is read with `nvidia-smi`
only when a module is already loaded (the tool never loads the driver just to
query draw); on AMD it comes from the `amdgpu` hwmon node when the platform
exposes it. A partial NVIDIA stack is left alone by `keep`; run `gpu load` to
finish it.

On AMD, runtime PM is supported and module commands do not apply; the AMD path
is experimental and has not been verified on hardware in this repository. For
runtime PM, a bound driver is normal and does not by itself make the device
unsafe to power off; processes holding the DRM or NVIDIA nodes do.

`gpu pin on` is a latch for a job you start yourself; it does not power the
device on and does not expire. Use `gpu pin off` when the job is done.
`gpu run` creates the pin, powers the GPU on, runs the command and powers it
off, then releases the pin; it returns the command exit status unchanged. If
no method resolves, it falls back to loading and unloading the modules. A
cleanup failure is printed as a warning and does not change the command exit
status.

Powering off refuses to run while the GPU is pinned or while a process holds
its device nodes, with exit code 3. On the runtime PM path, `gpu off` sets
`power/control` to `auto` and waits for `D3cold`; it does not unload modules.
On the ACPI path, if the driver is loaded but the GPU is runtime-suspended in
`D3cold`, `gpu off` first wakes it to `D0` and then unloads it; a wake failure
keeps the `reboot required` error. The ACPI path unloads the NVIDIA modules,
unbinds every function of the slot, calls `_OFF` and waits for `D3cold` or the
device to leave the bus. It never unloads the shared `snd_hda_intel` module.

On a machine without a discrete GPU, `gpu status` reports `none`, `gpu
on|off|load|unload|pin` are successful no-ops, and `gpu run` executes the
command directly.

### `gpu run` and compositors

Under a running compositor the compositor keeps the DRM node open, so the
final power-off can fail. `gpu run` prints a warning, preserves the exit
status of the command it ran, and releases the pin; direct `gpu off` and
`gpu unload` refuse with exit code 3 while the device is pinned or busy.
`gpu run` also warns when other processes already hold the device. Use it at
boot, before the compositor starts, or in a session without one.

## Status

`status` prints the power source, battery capacity and state, the active PPD
profile, the battery power draw, the CPU package power when the platform
exposes RAPL, and the discrete GPU state, power state, draw and method. The
capacity is coloured by level (red below 15 percent, yellow below 30).

The battery power draw is the instantaneous `power_now` (or
`current_now * voltage_now`), so it already covers the whole system; `cpu_w`
is a separate RAPL diagnostic and is not a component to add to it.

`status --json` carries `source`, `capacity`, `state`, `profile`, `power_w`,
`charging`, `cpu_w`, `gpu` (`state`, `power`, `draw_w`, `method`),
`charge_types` and `charge_type`. Missing numeric values are `null`.

`gpu status --json` carries `state`, `vendor`, `method`, `runtime`, `pinned`,
`busy` (objects with `pid` and `name`), `stale_nodes`, `power_state`, `draw_w`,
`acpi_path`, `functions`, `safe_to_off`, `reason` and `stuck_module`.

## Privileges and security

The binary itself runs as the user. Privileged operations are performed by
`laptop-powerctl-helper`, which is installed setuid root with mode `4750`. The
installer chooses group `wheel` or `sudo` from the invoking user and refuses a
user outside both; without an invoking user and with no `wheel` group it falls
back to `root:root` and only root can call it. It accepts callers that are root
or members of its group, clears the environment and exposes only fixed
operations:

- GPU power, module load/unload and the ACPI calls;
- runtime PM writes;
- kernel knob writes, USB autosuspend and USB charging;
- PPD profile and action changes;
- backlight and battery care writes;
- the read-only CPU package power query.

Each call is a separate process with a caller-imposed timeout; mutating helper
operations are serialised with a lock in `/run/laptop-powerctl`, while the
read-only CPU package power query takes no lock. There is no long-running root
process. The helper never accepts an arbitrary command or path. `gpu run`
executes the user command as the user, not through the helper; only its GPU
power and module steps use the helper.

## Files and paths

| Path | Purpose |
| --- | --- |
| `/etc/laptop-powerctl.conf` | system configuration |
| `${XDG_CONFIG_HOME:-$HOME/.config}/laptop-powerctl/config` | user configuration |
| `${XDG_CONFIG_HOME:-$HOME/.config}/laptop-powerctl/hooks.d/` | user hooks |
| `$XDG_RUNTIME_DIR/laptop-powerctl-gpu.pin` | manual or `gpu run` pin |
| `$XDG_RUNTIME_DIR/laptop-powerctl-watch.lock` | running `watch` PID and lock |
| `/run/laptop-powerctl/usb-autosuspend` | last applied USB autosuspend value |
| `/run/laptop-powerctl/gpu-off` | ACPI off record used by `gpu on` |
| `/run/laptop-powerctl/laptop-powerctl-helper.lock` | helper serialisation |
| `<prefix>/lib/udev/rules.d/90-laptop-powerctl-usb.rules` | USB hotplug rule |
| `<prefix>/lib/systemd/system/laptop-powerctl-boot.service` | systemd boot oneshot |
| `/etc/init.d/laptop-powerctl-boot` | OpenRC boot oneshot |
| `<prefix>/share/laptop-powerctl/examples/display-niri.sh` | niri example hook |

The pin and watch lock paths fall back to `~/.cache/laptop-powerctl/` when
`XDG_RUNTIME_DIR` is unset: the pin is `laptop-powerctl-gpu.pin` and the watch
lock is `watch.lock`. If `HOME` is also unset they fall back to a private
directory under `/tmp` named `laptop-powerctl-<uid>`.

## Troubleshooting

- **PPD profile fails with `EBUSY` or cannot be applied:** make sure
  `power-profiles-daemon` is installed, enabled and running, and that no other
  tool (for example a CPU governor or `intel_pstate` manager) is changing the
  CPU frequency settings.
- **Hooks do not run:** `laptop-powerctl` is running as root, for example via
  `sudo` or the boot oneshot. Run policy commands as the desktop user.
- **`gpu off` or `gpu unload` exits with code 3:** the GPU is pinned or busy.
  `laptop-powerctl gpu status` lists the pin state and the processes holding
  the device nodes. Release the pin with `gpu pin off` or wait for those
  processes to exit.
- **`GPU_OFF_METHOD = acpi` fails:** the `acpi_call` module or the ACPI firmware
  path is missing. Install `acpi_call` and check `gpu status --json` (`reason`
  is `no-acpi-path` or `acpi-unsupported`); use runtime PM instead when the
  device supports it.
- **Privileged steps fail with a permission error:** the helper must be setuid
  and your user must be in its group; check its ownership, group and `4750`
  mode (see Install).
- **Configuration errors (exit code 2):** run `laptop-powerctl config
  validate` and `laptop-powerctl config show` to see unknown keys, invalid
  values and which layer supplied each value.
- **GPU commands report `none` or unsupported:** the machine has no discrete
  GPU, or it has an Intel discrete GPU that is not recognized; those commands
  are no-ops in the first case and fail in the second.

## Exit codes

| Code | Meaning |
| --- | --- |
| `0` | success |
| `1` | runtime or hardware failure: policy step failed, unsupported, `watch reload` with no running `watch` |
| `2` | usage error, unknown command or invalid configuration |
| `3` | refused by a precondition: GPU pinned or busy in a `gpu` command, another `watch` instance |

`gpu run` returns the exit status of the command it ran (from `0` to `255`)
once that command starts. `policy apply` reports a pinned or busy GPU as a
failed policy step (exit code 1); `gpu off` and `gpu unload` return 3 directly.

## Shell completion

```sh
source <(laptop-powerctl completion bash)   # bash
mkdir -p ~/.zsh/completions
laptop-powerctl completion zsh > ~/.zsh/completions/_laptop-powerctl  # zsh, directory on fpath
laptop-powerctl completion fish | source    # fish
```

`install.sh` installs the bash, zsh and fish completion files under the
install prefix. The same scripts complete both `laptop-powerctl` and the `lpctl`
symlink.

## Uninstall

Stop `watch` and disable the boot service first:

```sh
# systemd
sudo systemctl disable --now laptop-powerctl-boot.service
# OpenRC
sudo rc-update del laptop-powerctl-boot default
```

Then remove the installed files:

```sh
sudo ./install.sh --uninstall
sudo ./install.sh --uninstall --purge   # also remove /etc/laptop-powerctl.conf
```

Uninstall reads the manifest from the same build directory (`build` by default,
or pass `--build-dir`), so keep the build tree until you uninstall. The
manifest removes the installed files; `--purge` additionally removes the
system configuration. The user configuration and hooks are never touched.
Uninstall does not revert runtime settings (PPD profile, backlight, GPU power,
charge limit or conservation); see What changes and how to revert above.

## License

MIT. See [LICENSE](LICENSE).
