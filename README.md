# powerctl

Профили питания для Lenovo Legion 5 Pro 16ITH6H на Gentoo/OpenRC + niri.

## Что делает

- Автоматически переключает профиль `power-profiles-daemon` по источнику питания (AC ↔ батарея) и сверяет фактическое состояние с желаемым каждые `POLL_INTERVAL_MS`.
- Переключает режим экрана: 165 Гц и VRR на AC, 60 Гц и VRR off на батарее, через `niri msg`.
- Показывает уведомления через noctalia (fallback `notify-send`).
- Управляет dGPU: `gpu status`, `gpu on|off`, `gpu pin`, `gpu run <cmd>` (алиас `gpu-run`); в eco-сессии niri не открывает dGPU, поэтому модули можно выгрузить и вернуть ~11 Вт.
- Тюнит sysfs через setuid-helper: `snd_hda_intel/power_save`, `iwlwifi/power_save`, `VPC2004:00/usb_charging`, опционально USB autosuspend.

`nvidia-smi` не вызывается нигде: он сам будит dGPU.

## Установка

```sh
cmake -S . -B build -G Ninja && cmake --build build
ctest --test-dir build
doas sh install.sh
```

`install.sh` ставит бинари в `/usr/local/bin`, делает `powerctl-helper` setuid root:wheel (4750), создаёт `/etc/powerctl.conf`, добавляет в `~/.config/niri/config.kdl` строки `include "power-mode.kdl"` и `spawn-at-startup "powerctl" "watch"`, выключает PPD-действие `trickle_charge`.

## Использование

```sh
powerctl status
powerctl apply [ac|battery|auto] [--dry-run]
powerctl watch
powerctl gpu status
powerctl session eco|normal|auto      # нужен перелогин
powerctl gpu run nvidia-smi
```

## Eco-сессия

`powerctl session eco` пишет `~/.config/niri/power-mode.kdl` с `debug { ignore-drm-device ... }`. После перелогина niri не держит `/dev/nvidia*`, и `powerctl gpu off` снимает модули. Стоимость: PRIME offload и игры на dGPU в этой сессии недоступны; CUDA и compute через `gpu-run` работают.

## Ограничения железа

- Runtime D3 не поддержан платформой: загруженный dGPU всегда потребляет ~11 Вт, выключить его можно только выгрузкой модулей.
- Порог заряда прошивкой не градуируется (`Standard` / `Long_Life` / `Fast`), `Long_Life` даёт ~60%. По умолчанию лимит не применяется.
- `platform_profile` отсутствует (нет DYTC), поэтому PPD показывает `PlatformDriver: placeholder`; CPU-профилем управляет `intel_pstate`.
