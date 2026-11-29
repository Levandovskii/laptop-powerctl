# niri-powerctl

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
npowerctl session set auto
npowerctl status
```

`install.sh` ставит бинари в `/usr/local/bin`, делает `niri-powerctl-helper` setuid root:wheel или root:sudo (4750),
ставит `/etc/niri-powerctl.conf`, man-страницу, zsh/bash completion, добавляет в
`~/.config/niri/config.kdl` строки `include "power-mode.kdl"` и
`spawn-at-startup "npowerctl" "watch"`.

После обновления бинаря демон перезапускается командой `npowerctl watch reload` — `killall`
больше не нужен.

## Команды

```sh
npowerctl status [--json]          # capacity %, charge_type, mode, пороги цвета
npowerctl policy apply [--source ac|battery|auto] [--dry-run]
npowerctl policy show [--json]
npowerctl display get [--json]
npowerctl display set [--refresh 60|165] [--vrr on|off] [--dry-run]
npowerctl session get [--json]
npowerctl session set eco|normal|auto
npowerctl gpu status [--json]
npowerctl gpu on|off [--dry-run]
npowerctl gpu pin on|off
npowerctl gpu run <command> [args...]      # алиас: gpu-run
npowerctl watch [--once] | watch status | watch reload
npowerctl config show|path|validate [--json]
npowerctl completion bash|zsh
npowerctl version | help [command]
```

Цвет: по умолчанию `auto` — только на терминале, с учётом `NO_COLOR` и `TERM=dumb`;
`--color auto|always|never` или ключ `COLOR` в конфиге. `--json` не окрашивается никогда.
Загруженные состояния помечаются `●`, выгруженные — `○` (в `TERM=dumb` — `*` и `o`).

Коды возврата: `0` успех, `1` ошибка выполнения, `2` ошибка использования или конфигурации,
`3` отказ по предусловию (GPU занята/запинена, второй `watch`, нет живого демона).

## Конфигурация

Слои, побеждает последний: `/etc/niri-powerctl.conf`, `~/.config/npowerctl/config`, затем каждый
`--config <file>`. `npowerctl config show` печатает действующие значения и файл-источник.

Основные ключи: `AC_PROFILE`, `BATTERY_PROFILE`, `OUTPUT_NAME`, `AC_MODE`, `BATTERY_MODE`,
`AC_VRR`, `BATTERY_VRR`, `GPU_ECO`, `AUDIO_POWER_SAVE`, `WIFI_POWER_SAVE`,
`USB_AUTOSUSPEND`, `NOTIFY`, `COLOR`, `TRICKLE_CHARGE`, `POLL_INTERVAL_MS`.
Выход и режимы можно не задавать: они определяются из `niri msg outputs`
(самый быстрый режим для AC, ближайший к 60 Гц для батареи). Полное описание — `man npowerctl`.

## Eco-сессия

`npowerctl session set eco` пишет `~/.config/niri/power-mode.kdl` с
`debug { ignore-drm-device ... }`. После перелогина niri не держит `/dev/nvidia*`, и
`npowerctl gpu off` (или авто-выгрузка при применении политики) снимает модули. Стоимость: PRIME offload и
игры на dGPU в этой сессии недоступны; CUDA и compute через `gpu run` работают.
Режим сессии не меняет CPU-профиль: он всегда следует источнику питания (`ac` → `balanced`,
`battery` → `power-saver`).

## Особенности платформ

- Возможность выключить дискретную GPU на ходу зависит от прошивки: нужны ACPI-ресурсы
  питания (D3cold). Если их нет, выгружаются модули NVIDIA, и композитор должен игнорировать
  устройство — поэтому eco-сессия требует перелогина.
- AMD использует runtime PM; поддержка помечена experimental и не проверялась на железе.
- Смена профиля идёт через helper; без него `power-profiles-daemon` требует polkit
  (`allow_active`).

