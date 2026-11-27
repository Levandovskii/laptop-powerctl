# powerctl

Профили питания, режим экрана и управление дискретной GPU для Lenovo Legion 5 Pro
16ITH6H на Gentoo/OpenRC + niri.

## Что делает

- Применяет политику при смене источника питания: профиль `power-profiles-daemon`, режим
  экрана и VRR, sysfs-ручки питания, выгрузка dGPU в eco-сессии.
- Уважает ручной выбор профиля (GUI, `powerprofilesctl`) до следующей смены источника.
- Никогда не вызывает `nvidia-smi`: любой NVML-запрос будит карту.

## Сборка и тесты

```sh
cmake -S . -B build -G Ninja
cmake --build build
ctest --test-dir build
```

Нужен `g++` с `-std=c++23` и `dev-cpp/catch` (Catch2 v3) для тестов.

## Установка

```sh
doas sh install.sh
powerctl session set auto
powerctl status
```

`install.sh` ставит бинари в `/usr/local/bin`, делает `powerctl-helper` setuid root:wheel (4750),
ставит `/etc/powerctl.conf`, man-страницу, zsh/bash completion, добавляет в
`~/.config/niri/config.kdl` строки `include "power-mode.kdl"` и
`spawn-at-startup "powerctl" "watch"`, выключает PPD-действие `trickle_charge`.

После обновления бинаря демон перезапускается командой `powerctl watch reload` — `killall`
больше не нужен.

## Команды

```sh
powerctl status [--json]          # capacity %, charge_type, mode, пороги цвета
powerctl policy apply [--source ac|battery|auto] [--dry-run]
powerctl policy show [--json]
powerctl display get [--json]
powerctl display set [--refresh 60|165] [--vrr on|off] [--dry-run]
powerctl session get [--json]
powerctl session set eco|normal|auto
powerctl gpu status [--json]
powerctl gpu on|off [--dry-run]
powerctl gpu pin on|off
powerctl gpu run <command> [args...]      # алиас: gpu-run
powerctl watch [--once] | watch status | watch reload
powerctl config show|path|validate [--json]
powerctl completion bash|zsh
powerctl version | help [command]
```

Цвет: по умолчанию `auto` — только на терминале, с учётом `NO_COLOR` и `TERM=dumb`;
`--color auto|always|never` или ключ `COLOR` в конфиге. `--json` не окрашивается никогда.
Загруженные состояния помечаются `●`, выгруженные — `○` (в `TERM=dumb` — `*` и `o`).

Коды возврата: `0` успех, `1` ошибка выполнения, `2` ошибка использования или конфигурации,
`3` отказ по предусловию (GPU занята/запинена, второй `watch`, нет живого демона).

## Конфигурация

Слои, побеждает последний: `/etc/powerctl.conf`, `~/.config/powerctl/config`, затем каждый
`--config <file>`. `powerctl config show` печатает действующие значения и файл-источник.

Основные ключи: `AC_PROFILE`, `BATTERY_PROFILE`, `OUTPUT_NAME`, `AC_MODE`, `BATTERY_MODE`,
`AC_VRR`, `BATTERY_VRR`, `GPU_ECO`, `AUDIO_POWER_SAVE`, `WIFI_POWER_SAVE`,
`USB_AUTOSUSPEND`, `NOTIFY`, `COLOR`, `POLL_INTERVAL_MS`. Полное описание — `man powerctl`.

## Eco-сессия

`powerctl session set eco` пишет `~/.config/niri/power-mode.kdl` с
`debug { ignore-drm-device ... }`. После перелогина niri не держит `/dev/nvidia*`, и
`powerctl gpu off` (или авто-выгрузка при применении политики) снимает модули. Стоимость: PRIME offload и
игры на dGPU в этой сессии недоступны; CUDA и compute через `gpu run` работают.
Режим сессии не меняет CPU-профиль: он всегда следует источнику питания (`ac` → `balanced`,
`battery` → `power-saver`).

## Ограничения железа

- Runtime D3 не поддержан платформой: загруженная dGPU всегда потребляет ~11 Вт.
- Порог заряда прошивкой не градуируется: `Standard` / `Long_Life` (~60%) / `Fast`.
  По умолчанию лимит не применяется.
- `platform_profile` отсутствует (нет DYTC), поэтому PPD показывает
  `PlatformDriver: placeholder`; CPU-профилем управляет `intel_pstate`.
- Смена профиля требует работающего polkit (`allow_active`); polkitd запускается по D-Bus
  активации и не имеет OpenRC-сервиса.
