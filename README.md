# niri-powerctl

Профили питания, режим экрана и управление дискретной GPU для Lenovo Legion 5 Pro
16ITH6H на Gentoo/OpenRC + niri. Текущая версия — 0.3.0, история изменений — `CHANGELOG.md`.

## Что делает

- Применяет политику при смене источника питания: профиль `power-profiles-daemon`, режим
  экрана и VRR, sysfs-ручки питания, выгрузка dGPU в eco-сессии.
- Уважает ручной выбор профиля (GUI, `powerprofilesctl`) до следующей смены источника.
- Никогда не вызывает `nvidia-smi`: любой NVML-запрос будит карту.

## Сборка и тесты

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DNIRI_POWERCTL_WERROR=ON
cmake --build build
ctest --test-dir build
```

Нужен `g++` с `-std=c++23` и `dev-cpp/catch` (Catch2 v3) для тестов. Без тестов
конфигурируйте с `-DBUILD_TESTING=OFF`, тогда Catch2 не нужен.

## Установка

Сборка — от пользователя, установка — от root:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build build
doas ./install.sh
```

`install.sh` принимает `--prefix`, `--destdir`, `--build-dir`, `--uninstall`, `--purge`,
`--dry-run` и `--help`. Он ставит бинари в `$PREFIX/bin`, делает
`niri-powerctl-helper` setuid `root:wheel` или `root:sudo` (4750), ставит
`/etc/niri-powerctl.conf`, man-страницу и completion-файлы под `$PREFIX/share`.
Пользовательский `~/.config` он **не трогает**: в конце печатает, что добавить в
`~/.config/niri/config.kdl` (`include "power-mode.kdl"` и
`spawn-at-startup "niri-powerctl" "watch"`). Старый `npowerctl` из `$PREFIX/bin`
удаляется.

## Автодополнение

```sh
source <(niri-powerctl completion bash)      # только текущий bash
niri-powerctl completion bash > ~/.local/share/bash-completion/completions/niri-powerctl
```

Bash-файл работает, если в шелле подключён `bash-completion` (`app-shells/bash-completion`);
CMake ставит его в `$PREFIX/share/bash-completion/completions/`. Для zsh — файл
`_niri-powerctl` в `$PREFIX/share/zsh/site-functions` (этот каталог уже в `fpath`).
Для fish — файл в `$PREFIX/share/fish/vendor_completions.d/`, который fish читает сам.
Скрипт дополняет и `niri-powerctl`, и симлинк `npctl`, и знает подкоманды, опции и
значения (`eco|normal|auto`, `ac|battery|auto`, `bash|zsh|fish`, `gpu run` — команды из `PATH`).

`watch reload` перечитывает конфигурацию, но не заменяет запущенный бинарь. После
обновления бинаря демон нужно перезапустить (выйти и войти в niri или завершить процесс
и снова выполнить `niri msg action spawn -- niri-powerctl watch`).

## Команды

```sh
niri-powerctl status [--json]          # capacity %, charge_type, mode, пороги цвета
niri-powerctl policy apply [--source ac|battery|auto] [--dry-run]
niri-powerctl policy show [--json]
niri-powerctl display get [--json]
niri-powerctl display set [--refresh 60|165] [--vrr on|off] [--dry-run]
niri-powerctl session get [--json]
niri-powerctl session set eco|normal|auto
niri-powerctl gpu status [--json]
niri-powerctl gpu on|off [--dry-run]
niri-powerctl gpu pin on|off
niri-powerctl gpu run <command> [args...]      # алиас: gpu-run
niri-powerctl watch [--once] | watch status | watch reload
niri-powerctl config show|path|validate [--json]
niri-powerctl completion bash|zsh|fish
niri-powerctl version | help [command]
```

Цвет: по умолчанию `auto` — только на терминале, с учётом `NO_COLOR` и `TERM=dumb`;
`--color auto|always|never` или ключ `COLOR` в конфиге. `--json` не окрашивается никогда.
Загруженные состояния помечаются `●`, выгруженные — `○` (в `TERM=dumb` — `*` и `o`).

Коды возврата: `0` успех, `1` ошибка выполнения, `2` ошибка использования или конфигурации,
`3` отказ по предусловию (GPU занята/запинена, второй `watch`, нет живого демона).

## Конфигурация

Пример со всеми ключами и комментариями — `etc/niri-powerctl.conf`; после установки он лежит
в `/etc/niri-powerctl.conf`.

Слои, побеждает последний: `/etc/niri-powerctl.conf`, `~/.config/niri-powerctl/config`, затем каждый
`--config <file>`. `niri-powerctl config show` печатает действующие значения и файл-источник.

Основные ключи: `AC_PROFILE`, `BATTERY_PROFILE`, `OUTPUT_NAME`, `AC_MODE`, `BATTERY_MODE`,
`AC_VRR`, `BATTERY_VRR`, `GPU_ECO`, `AUDIO_POWER_SAVE`, `WIFI_POWER_SAVE`,
`USB_AUTOSUSPEND`, `NOTIFY`, `COLOR`, `TRICKLE_CHARGE`, `POLL_INTERVAL_MS`.
Выход и режимы можно не задавать: они определяются из `niri msg outputs`
(самый быстрый режим для AC, ближайший к 60 Гц для батареи). Полное описание — `man niri-powerctl`.

## Eco-сессия и GPU

`gpu on`/`gpu off` — немедленное действие. `gpu pin on` только запрещает выгрузку (сам GPU
не включает) — удобно для долгой задачи, которую вы запускаете вручную. Пин не истекает:
снимайте его через `gpu pin off`. `gpu run <cmd>`
загружает GPU, держит пин на время команды, затем снимает пин и выгружает обратно.
`gpu status` показывает `loaded`, `partial` (загружена только часть модулей) или `unloaded`.

`niri-powerctl session set eco` пишет `~/.config/niri/power-mode.kdl` с
`debug { ignore-drm-device ... }`. Узлы определяются по PCI vendor; если их нет, GPU один раз
загружается, чтобы прочитать имена. После перелогина niri не держит `/dev/nvidia*`, и
`niri-powerctl gpu off` (или авто-выгрузка при применении политики) снимает модули. Стоимость: PRIME offload и
игры на dGPU в этой сессии недоступны; CUDA и compute через `gpu run` работают.
Режим сессии не меняет CPU-профиль: он всегда следует источнику питания (`ac` → `balanced`,
`battery` → `power-saver`).

## Особенности платформ

- Возможность выключить дискретную GPU на ходу зависит от прошивки: нужны ACPI-ресурсы
  питания (D3cold). Если их нет, выгружаются модули NVIDIA, и композитор должен игнорировать
  устройство — поэтому eco-сессия требует перелогина.
- AMD использует runtime PM; поддержка помечена experimental и не проверялась на железе.
- `power-profiles-daemon` должен быть единственным менеджером cpufreq. `laptop-mode-tools`
  (udev-правило `99-laptop-mode.rules`) и TLP на AC выставляют `scaling_governor=performance`,
  а ядро `intel_pstate` в этом состоянии отказывается менять EPP (`EBUSY`); профиль PPD не
  переключается. Отключите управление частотой у второго менеджера, например
  `CONTROL_CPU_FREQUENCY="0"` в `/etc/laptop-mode/conf.d/cpufreq.conf`.
- Смена профиля идёт через helper; без него `power-profiles-daemon` требует polkit
  (`allow_active`).

