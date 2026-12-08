# niri-powerctl

Power policy, display mode and discrete GPU control for niri laptops.

`niri-powerctl` follows the power source and applies the policy for it: the
power-profiles-daemon profile, the niri output mode and VRR, kernel power knobs,
and the discrete GPU state. A small daemon watches AC and battery; a setuid
helper performs the privileged steps.

## Features

- AC/battery policy with a manual profile override until the source changes.
- Output mode and variable refresh rate through niri.
- Runtime power management for D3cold-capable GPUs, NVIDIA module unloading
  otherwise; AMD support is experimental.
- `gpu on`, `gpu off`, `gpu pin` and `gpu run` for the discrete GPU.
- Automatic discrete GPU power-off on battery when `GPU_ECO` is enabled.
- Configuration layers, `config show`/`validate`, a man page and shell
  completions for bash, zsh and fish.

## Requirements

- Linux laptop running niri.
- `power-profiles-daemon` and `powerprofilesctl`.
- C++23 compiler, CMake 3.25+ and Ninja.
- Catch2 3 only when building the tests.
- Optional: `notify-send` for desktop notifications.

## Build and test

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DNIRI_POWERCTL_WERROR=ON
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
helper, the man page, completions and `/etc/niri-powerctl.conf`. It does not
edit `~/.config`; it reports only the user steps that are still missing.

If `~/.config/niri/config.kdl` does not already contain it, add:

```kdl
spawn-at-startup "niri-powerctl" "watch"
```

then restart niri so it reads the configuration.

## Quick start

```sh
niri-powerctl status
niri-powerctl policy apply --source battery --dry-run
niri-powerctl policy show
```

## Commands

| Command | Purpose |
| --- | --- |
| `status [--json]` | source, charge, PPD profile, GPU state, display mode |
| `policy apply [--source ac\|battery\|auto] [--dry-run]` | apply the policy |
| `policy show [--json]` | resolved policy for the current source |
| `display get [--json]` | output, mode, refresh rate and VRR |
| `display set [--refresh hz] [--vrr on\|off] [--dry-run]` | change the output |
| `gpu status [--json]` | vendor, power mode, runtime state, pin, busy |
| `gpu on\|off [--dry-run]` | power the discrete GPU now |
| `gpu pin on\|off` | prevent or allow unloading; does not power on |
| `gpu run <command> [args...]` | load, run, unload (alias: `gpu-run`) |
| `watch [--once]`, `watch status`, `watch reload` | follow AC/battery |
| `config show\|path\|validate` | inspect the configuration |
| `completion bash\|zsh\|fish` | print a completion script |

`watch reload` re-reads the configuration. It does not replace the running
binary; restart the daemon after an upgrade.

## Configuration

Configuration is read in layers, later layers win:

1. `/etc/niri-powerctl.conf`
2. `~/.config/niri-powerctl/config`
3. every `--config <file>` passed on the command line

The sample in `etc/niri-powerctl.conf` documents every key. Output and modes
are detected from niri when left unset. Use:

```sh
niri-powerctl config show
niri-powerctl config validate
```

## GPU control

`gpu status` reports `loaded`, `partial` or `unloaded`. On battery, when
`GPU_ECO` is enabled, the policy powers the discrete GPU off; on AC a partial
NVIDIA stack is completed so PRIME works. `gpu pin on` is a latch for a job you
start yourself; `gpu run` does both around one command. See `man niri-powerctl`
for details.

## Shell completion

```sh
source <(niri-powerctl completion bash)
```

`install.sh` installs the zsh and fish files under the install prefix. The same
scripts complete both `niri-powerctl` and the `npctl` symlink.

## License

MIT. See [LICENSE](LICENSE).
