# powerctl — дизайн системы профилей питания (Lenovo Legion 5 Pro 16ITH6H)

Дата: 2026-11-18. Хост: Gentoo 2.18, OpenRC + elogind, kernel 7.3.3-gentoo, niri 26.04, noctalia (Quickshell).

## Замеренное состояние

| Компонент | Факт |
|---|---|
| CPU | i7-11800H, `intel_pstate` active, 16 политик cpufreq, governor `powersave`, EPP `performance` (следствие профиля PPD `performance`), `no_turbo=0`, `min_perf_pct=17`, max 4600 МГц |
| GPU iGPU | Intel UHD, `/dev/dri/card0`, `renderD128` |
| GPU dGPU | `0000:01:00.0` RTX 3070 Ti Laptop, driver 620.70.06, `pstate P8`, 11.5 Вт, `power/control=on`, PCIe Gen1, не управляет дисплеем |
| Runtime D3 | `Not supported` (`/proc/driver/nvidia/gpus/*/power`), S0ix `Not supported`, VRAM `Active` |
| Экран | eDP-1 2560x1600@165.019 (есть 60.008), VRR поддержан и выключен, scale 1.5, `intel_backlight` |
| Батарея | BAT0 67.28/80 Вт·ч (84.1%), 209 циклов, порогов заряда в sysfs нет |
| Сон | `mem_sleep` = `[deep]`, s2idle не поддержан, swap отсутствует |
| Сервисы | `power-profiles-daemon 0.30` (OpenRC, default), `upowerd`, `elogind`; TLP/auto-cpufreq/thermald/powertop/lm_sensors отсутствуют |
| PPD | профиль `performance`, `BatteryAware=True`, actions: `trickle_charge` (enabled), `amdgpu_*` (disabled) |
| Периферия PM | `snd_hda_intel power_save=0`, `iwlwifi power_save=N`, USB autosuspend off у всех, PCIe ASPM `default`, NVMe APST on |
| Ядро | `CONFIG_IDEAPAD_LAPTOP` не собран; `ACPI_PLATFORM_PROFILE=y`, `ACPI_WMI=y`, `ACPI_BATTERY=y`, `BACKLIGHT_CLASS_DEVICE=y`, `RFKILL=y` |

## Ключевые ограничения

1. **dGPU нельзя выключить при работающем niri.** niri (smithay multigpu) держит `/dev/dri/card1`, `/dev/dri/renderD129`, `/dev/nvidia0`, `/dev/nvidiactl`, `/dev/nvidia-modeset`, EGL-контекст и GLCache. refcnt: nvidia=40, nvidia_drm=3, nvidia_modeset=3. `rmmod` невозможен, пока compositor держит fd.
2. **Runtime D3 недоступен платформе** (нет `_PR3`/power resources у `01:00.0`), перевод `power/control=auto` ничего не даст.
3. **niri 26.04 принимает** `debug { ignore-drm-device "<path>"; render-drm-device "<path>"; }` (проверено `niri validate`). Это единственный поддерживаемый способ заставить compositor не трогать dGPU. Действует при сканировании устройств (старт сессии, hotplug).
4. **Порог заряда бинарный.** `ideapad-laptop` в kernel 7.3.3 отдаёт `charge_types`: `Standard` / `Fast` / `Long_Life` (последний — conservation, стоп ~60%, возобновление ~55%). Градуировки 70–75% прошивка не имеет.
5. **PPD `trickle_charge` писать в `charge_type`** (единственное число) со значениями `Trickle`/`Standard`/`Fast`. На ideapad это либо невалидное значение, либо Rapid Charge при профиле `performance`. Действие надо выключить и управлять `charge_types` самим.
6. **PPD `BatteryAware`** лишь пробрасывает AC/battery в драйверы (EPP/EPB), профиль не переключает.
7. **udev-триггеры не годятся для дисплея:** правило исполняется от root без `XDG_RUNTIME_DIR`/`NIRI_SOCKET`, `niri msg` недоступен.
8. **Изменения sysfs требуют root** (`charge_types`, `modprobe`, `/sys/module/*/parameters`). Пользователь ставит привилегированные файлы сам.

## Принятые решения

- PPD остаётся владельцем CPU-профиля (`powerprofilesctl set`) и `platform_profile`; noctalia-виджет остаётся источником истины и UI.
- `powerctl` — один бинарь на C17, libc-only, CMake + Ninja. Два режима: CLI и `watch` (пользовательский, запускается из `spawn-at-startup`). `nvidia-smi` не используется нигде: он сам будит dGPU.
- `powerctl-helper` — setuid-root бинарь (группа `wheel`), только фиксированные операции: `modprobe -r` стека nvidia, `modprobe nvidia_drm`, запись `charge_types`.
- Автопереключение: `powerctl watch` опрашивает `ADP0/online` (2 с), вызывает `apply`.
- Экран: 165 Гц и VRR on на AC, 60 Гц и VRR off на батарее, через `niri msg output`.
- dGPU: режим сессии `eco` (niri игнорирует dGPU, модули выгружаются) или `normal` (полный доступ, 11.5 Вт). Выбор — при логине по состоянию AC, переключение перелогином. В `eco` доступен `powerctl gpu-run` для CUDA/compute.
- Заряд: лимит не применяется (`CHARGE_TARGET = 0`) — заряд всегда до 100% ради автономности; `trickle_charge` в PPD выключен, чтобы Rapid Charge не включался сам при профиле `performance`. Порог 72% возможен только софт-переключением `Standard`/`Long_Life` и отклонён пользователем.
- Привилегированные файлы (helper, конфиг, cron, sudo/группа, kernel-модуль) ставит пользователь по чеклисту.

## Что проверено на живой машине

Результаты и подробности — в `docs/measurements.md`.

1. Модуль `ideapad-laptop` загружен, `charge_types` = `Fast [Standard] Long_Life`, `conservation_mode` доступен.
2. `platform_profile` отсутствует: `ideapad_acpi VPC2004:00: DYTC interface is not available`.
3. `trickle_charge` в PPD выключен, Rapid Charge не включается сам.
4. `ignore-drm-device` в niri 26.04 работает: после перелогина niri не держит ни одного fd на `/dev/nvidia*` (`grep -c` = 0, `nvidia_drm/refcnt` = 0). Выгрузка стека возможна при правильном порядке: `nvidia_drm`, `nvidia_uvm`, `nvidia_modeset`, `nvidia`.
5. На хосте нет `sudo`, повышение прав — `doas`. `powerctl-helper` (setuid) избавляет от обоих.
6. Мониторинг через NVML (`виджет ресурсов` в bar noctalia, `nvidia-smi`, часть конфигов `btop`) будит dGPU: при открытом мониторе карта уходит из P8 в активное состояние. Поэтому `powerctl` и `powerctl-helper` не вызывают `nvidia-smi` никогда — только `/sys/module/*` и `/proc/*/fd`.

## Что остаётся проверить (нельзя проверить без root)

1. Реальная реакция EC на `Long_Life` при заряде выше 60% (стоп, разряд до 60 или игнор).
2. Допустимые значения `fan_mode` и `usb_charging`.
3. Освобождает ли niri dGPU при `ignore-drm-device` (проверка `/proc/<niri>/fd`).
4. Успешность `modprobe -r nvidia_drm` в eco-сессии и повторная загрузка через helper.

## Ревизия 2 (2026-11-27): C++23 и CLI v2

Решения, принятые после эксплуатации v1:

- Язык — C++23 (g++ 16). Причина не в моде, а в типах: `std::expected` не даёт молча потерять ошибку (именно так возник дефект «`powerApply` глотает провал профиля»), `std::string`/`std::filesystem` убирают буферы и `pathJoin`, RAII убирает ручные `fclose`, `std::print` — форматные строки.
- Отброшено: модули, корутины, ranges-цепочки, исключения в setuid-helper.
- Тесты — Catch2 v3 (`dev-cpp/catch` 3.16.1) с `catch_discover_tests`; самодельный `test.h` удаляется.
- CLI приведён к одной грамматике «существительное + глагол»: `policy`, `display`, `gpu`, `session`, `config` плюс одиночные `status`, `watch`, `version`, `help`, `completion`.
- Отдельной команды смены только CPU-профиля нет: профиль меняется через GUI, `powerprofilesctl` или `policy apply`; `watch` уважает ручной выбор до смены источника.
- `--json` только у read-команд, схема полей фиксирована и покрыта тестами.
- Коды возврата `0/1/2/3`, где `3` — отказ по предусловию (busy, pinned, нет `NIRI_SOCKET`, второй экземпляр `watch`).
- `watch` получает `flock` на `$XDG_RUNTIME_DIR/powerctl-watch.lock`, `watch reload` через `SIGUSR1` и `watch --once`; обновление бинаря больше не требует `killall`.
- Конфиг: `/etc/powerctl.conf` как база, `~/.config/powerctl/config` как оверрайд; `config show` печатает источник каждого значения.
