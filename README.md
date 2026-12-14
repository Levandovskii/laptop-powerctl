# laptop-powerctl

Power policy and discrete GPU control for laptops.

`laptop-powerctl` follows the power source and applies the policy for it: the
power-profiles-daemon profile, kernel power knobs, the discrete GPU state and
the hooks from `hooks.d`. A small daemon watches AC and battery; a setuid
helper performs the privileged steps.

## Features

- AC/battery policy with a manual profile override until the source changes.
- Executable hooks in `hooks.d`, run after the built-in settings.
- Power for the discrete GPU per source: runtime PM with D3cold support, the
  legacy ACPI `_OFF`/`_ON` path, or nothing; AMD support is experimental.
- `gpu on`, `gpu off`, `gpu load`, `gpu unload`, `gpu pin` and `gpu run`.
- Separate per-source power (`AC_GPU`, `BATTERY_GPU`) and method
  (`GPU_OFF_METHOD`) settings.
- Backlight policy with `AC_BRIGHTNESS`, `BATTERY_BRIGHTNESS` and `BACKLIGHT`;
  manual control stays with `brightnessctl`.
- Global battery care with `CHARGE_LIMIT`, Lenovo `CONSERVATION_MODE` and `charge`.
- Configuration layers, `config show`/`validate`, a man page and shell
  completions for bash, zsh and fish.

## Requirements

- Linux laptop.
- `power-profiles-daemon` and `powerprofilesctl`.
- C++23 compiler, CMake 3.25+ and Ninja.
- Catch2 3 only when building the tests.
- Optional: `notify-send` for desktop notifications.

## Build and test

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DLAPTOP_POWERCTL_WERROR=ON
cmake --build build
ctest --test-dir build
```

## Install

Build as your user, install as root:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build build
doas ./install.sh
```

`install.sh` accepts `--prefix`, `--destdir`, `--build-dir`, `--uninstall`,
`--purge`, `--dry-run` and `--help`. It installs the binaries, the setuid
helper, the man page, completions, the hook example, the OpenRC oneshot and
`/etc/laptop-powerctl.conf`. It does not edit `~/.config`; it reports only the
user steps that are still missing.

### Boot service

`install.sh` installs a oneshot service that applies the policy once at boot,
before the display manager. The discrete GPU is then already off when a
compositor starts, so its DRM nodes never appear. The service waits up to 30
seconds for udev to settle first; the wait is skipped when `udevadm` is not
available.

Both init systems are installed side by side. Enable the one the machine runs:

```sh
# OpenRC
rc-update add laptop-powerctl-boot default
# systemd
systemctl enable laptop-powerctl-boot.service
```

`install.sh` prints the command that is still missing for the running init and
never enables the service itself. The unit is installed under the libdir of the
prefix, `/usr/local/lib/systemd/system` when the libdir is `lib`; with a prefix
other than `/usr/local`, copy it to `/etc/systemd/system` before enabling it.

| Dependency | Needed for |
| --- | --- |
| `power-profiles-daemon` | required: the PPD profile is part of every policy |
| `acpi_call` | optional: `GPU_OFF_METHOD = acpi` |
| `nvidia-smi` | optional: GPU draw on NVIDIA, shown by `status` and `gpu status` |
| `notify-send` | optional: desktop notification after a policy |
| `udev` | optional: the boot wait; it is skipped when `udevadm` is missing |

A profile changed by hand is deliberate: set it with `powerprofilesctl set
<profile>`, and the running watch keeps it until the power source changes.

The oneshot covers boot only. The user session starts the watch, which follows
AC and battery changes afterwards. For niri, add this line to
`~/.config/niri/config.kdl` if it is missing:

```kdl
spawn-at-startup "laptop-powerctl" "watch"
```

then restart niri so it reads the configuration.

## Quick start

```sh
laptop-powerctl status
laptop-powerctl policy apply --source battery --dry-run
laptop-powerctl policy show
```

## Commands

| Command | Purpose |
| --- | --- |
| `status [--json]` | source, charge, PPD profile, power draw, GPU state |
| `policy apply [--source ac\|battery\|auto] [--dry-run]` | apply the policy |
| `policy show [--json]` | resolved policy for the current source |
| `gpu status [--json]` | vendor, method, draw, runtime state, pin, busy |
| `gpu on\|off [--dry-run]` | cut or restore discrete GPU power now |
| `gpu load\|unload [--dry-run]` | load or unload the NVIDIA modules |
| `gpu pin on\|off` | prevent or allow power-off; does not power on |
| `gpu run <command> [args...]` | power on, run, power off (alias: `gpu-run`) |
| `charge [--json]` | battery charge limit, start threshold, conservation mode |
| `charge set <percent\|on\|off>` | set the threshold or conservation through the helper |
| `watch [--once]`, `watch status`, `watch reload` | follow AC/battery |
| `config show\|path\|validate` | inspect the configuration |
| `completion bash\|zsh\|fish` | print a completion script |

`watch reload` re-reads the configuration. It does not replace the running
binary; restart the daemon after an upgrade.

## Configuration

Configuration is read in layers, later layers win:

1. `/etc/laptop-powerctl.conf`
2. `~/.config/laptop-powerctl/config`
3. every `--config <file>` passed on the command line

The sample in `etc/laptop-powerctl.conf` documents every key. Use:

```sh
laptop-powerctl config show
laptop-powerctl config validate
```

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

A configured brightness is written through the setuid
`laptop-powerctl-helper` after the profile and before the sysfs knobs; a
failure marks the policy application as failed while the remaining steps still
run. Manual changes are left to `brightnessctl`: it is not a dependency, and
`laptop-powerctl` writes sysfs through its helper.

## Battery care

Battery care is independent of the power source, so both keys are global:

| Key | Default | Meaning |
| --- | --- | --- |
| `CHARGE_LIMIT` | `keep` | `keep` or a percent from 1 to 100 |
| `CONSERVATION_MODE` | `auto` | `auto`, `on` or `off` |

`keep` leaves the firmware threshold alone. A percent is written to
`charge_control_end_threshold`. `CONSERVATION_MODE` is the Lenovo/ideapad
`conservation_mode` attribute: the embedded controller applies a fixed limit,
not a percentage, and `auto` leaves it alone. Both are written by `policy apply`
through the setuid helper; not every laptop exposes either attribute, and the
policy only warns when one is missing, so the other mechanisms and the rest of
the policy still apply. The two are independent, so a machine with only one of
them is fully usable.

```sh
laptop-powerctl charge            # device: BAT0 / limit: 80% / start: 75%
laptop-powerctl charge set 80     # percent threshold through the helper
laptop-powerctl charge set on     # Lenovo conservation mode on
laptop-powerctl charge --json     # JSON: device, limit, start, conservation
```

`policy apply` enforces `CHARGE_LIMIT` and `CONSERVATION_MODE` whenever they are
not `keep`/`auto`; with `keep` or `auto` it leaves the current firmware value
alone, so a one-off `charge set` stays until another tool changes it. The start
threshold is shown but never written.

## Hooks

Hooks are executable files in
`${XDG_CONFIG_HOME:-$HOME/.config}/laptop-powerctl/hooks.d/`, run after the
built-in settings for the resolved source. Only regular files with a name that
does not start with `.` and with an executable bit are used; subdirectories and
other files are skipped. Hooks run in filename byte order.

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

## Discrete GPU

Two independent axes control the discrete GPU:

- `gpu on` and `gpu off` cut or restore power; `AC_GPU` and `BATTERY_GPU`
  choose the same action per source with `on`, `off` or `keep` (default
  `keep`).
- `gpu load` and `gpu unload` only load or unload the NVIDIA modules, for
  example to repair a partial stack or to prepare PRIME. They stay available
  whatever the power settings say.

`GPU_OFF_METHOD` selects how power is cut:

- `auto` (default) uses runtime PM only when the device reports runtime D3
  support, and otherwise does nothing. It never guesses ACPI.
- `runtime-pm` forces runtime PM and fails when the device does not support it.
- `acpi` forces the legacy ACPI `_OFF`/`_ON` path and fails when the firmware
  path or `acpi_call` is missing.
- `none` never touches GPU power; combining it with `AC_GPU` or `BATTERY_GPU`
  set to `on` or `off` makes the policy fail with an unsupported error.

`auto` does not fall back to ACPI because the firmware method is invasive: it
unbinds the driver and the device leaves the bus until `_ON` runs. Requiring
`GPU_OFF_METHOD = acpi` keeps that choice explicit.

`gpu status` reports `loaded`, `partial` or `unloaded`, the resolved method,
the draw, whether the GPU is safe to power off, and a short reason when it is
not. A partial NVIDIA stack is left alone by `keep`; run `gpu load` to finish
it.
`gpu pin on` is a latch for a job you start yourself; `gpu run` does power-on,
pin, command and power-off around one command. See `man laptop-powerctl` for
details.

Under a running compositor the compositor keeps the DRM node open, so the final
power-off can be refused with exit code 3 and the GPU stays on; `gpu run` is
meant for boot, before the compositor starts, or for a session without one. The
exit status of the command is still propagated.

## Shell completion

```sh
source <(laptop-powerctl completion bash)
```

`install.sh` installs the zsh and fish files under the install prefix. The same
scripts complete both `laptop-powerctl` and the `lpctl` symlink.

## License

MIT. See [LICENSE](LICENSE).
