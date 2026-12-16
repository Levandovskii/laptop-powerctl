# laptop-powerctl

[![CI](https://github.com/Levandovskii/laptop-powerctl/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/Levandovskii/laptop-powerctl/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/license-MIT-blue.svg)](LICENSE)
[![Latest release](https://img.shields.io/github/v/release/Levandovskii/laptop-powerctl)](https://github.com/Levandovskii/laptop-powerctl/releases)
[![C++23](https://img.shields.io/badge/C%2B%2B-23-blue.svg)](https://en.cppreference.com/w/cpp/23)
[![Platform: Linux](https://img.shields.io/badge/platform-Linux-lightgrey.svg)]

[English](README.md) | **Русский**

Политика питания и управление дискретной видеокартой для ноутбуков.

`laptop-powerctl` следит за адаптером питания и применяет одну политику на
источник питания: профиль power-profiles-daemon, параметры питания ядра,
подсветку, уход за батареей, состояние дискретной видеокарты и хуки из
`hooks.d`. Пользовательский процесс `watch` реагирует на смену источника;
короткоживущий setuid-helper выполняет привилегированные записи. Демона от
root нет.

Тот же бинарник устанавливается как короткий симлинк `lpctl`.

## Возможности

- Политика AC/батарея с ручным выбором профиля, который сохраняется до смены
  источника, пока работает `watch`.
- Профиль power-profiles-daemon на источник (`AC_PROFILE`, `BATTERY_PROFILE`).
- Параметры питания ядра: экономия энергии HDA-аудио, iwlwifi, зарядка USB и
  USB autosuspend.
- Политика подсветки на источник (`AC_BRIGHTNESS`, `BATTERY_BRIGHTNESS`,
  `BACKLIGHT`); запись идёт через helper.
- Глобальный уход за батареей: процентный порог заряда (`CHARGE_LIMIT`) и
  Lenovo `conservation_mode` (`CONSERVATION_MODE`) независимо друг от друга.
- Питание дискретной видеокарты на источник (`AC_GPU`, `BATTERY_GPU`) через
  runtime PM, старый путь ACPI `_OFF`/`_ON` или без действий
  (`GPU_OFF_METHOD`).
- `gpu status`, `gpu on`, `gpu off`, `gpu load`, `gpu unload`, `gpu pin` и
  `gpu run`; runtime PM для NVIDIA и AMD, путь AMD экспериментальный.
- `charge`, `charge set` и шаг политики для ухода за батареей.
- Исполняемые хуки в `hooks.d` с разрешёнными событием, профилем и действием
  GPU в окружении.
- Слои конфигурации, `config show`/`path`/`validate`, man-страница и
  дополнения оболочки для bash, zsh и fish.
- Корректные no-op на машинах без дискретной видеокарты.

## Как это работает

`policy apply` выполняет весь набор для одного источника в таком порядке:

1. профиль PPD;
2. подсветка;
3. параметры питания ядра;
4. уход за батареей;
5. действие с дискретной видеокартой;
6. действие `trickle_charge` PPD;
7. хуки.

Шаги, устанавливающие параметр ядра, пропускают атрибут, отсутствующий на
машине (сообщается на уровне info, видно с `--verbose`), поэтому остальная
политика всё равно применяется. Ошибка настроенной подсветки, GPU, хука или
профиля PPD помечает применение как неуспешное; проблемы с зарядкой батареи и
conservation — только предупреждения.

`watch` работает от имени пользователя, применяет политику один раз при
старте, опрашивает адаптер питания и применяет политику снова при смене
источника. Пока он работает, ручное изменение профиля PPD считается осознанным
выбором и сохраняется до смены источника. Boot oneshot — отдельный процесс от
root, который один раз применяет политику и завершается; он читает системную
конфигурацию и собственную конфигурацию пользователя root
(`${XDG_CONFIG_HOME:-$HOME/.config}/laptop-powerctl/config`, обычно
`$HOME/.config` для root). Пользовательская конфигурация применяется при
запуске `watch` в сессии.

Привилегированные записи идут через `laptop-powerctl-helper` — setuid-бинарник,
который выполняет одну фиксированную операцию за запуск и завершается. Это не
демон, он не остаётся работать. Смена профиля PPD по возможности идёт через
helper, а при неудаче — через `powerprofilesctl set`, который polkit может
разрешить без helper. Временное состояние helper находится в
`/run/laptop-powerctl`: последнее значение USB autosuspend для udev-правила и,
на пути ACPI, запись, нужная `gpu on` после `_OFF`. Параллельные операции
сериализуются блокировкой.

## Требования

Для сборки:

- компилятор и стандартная библиотека C++23: GCC 14+ или Clang 20+ (оба
  проверяются в CI);
- CMake 3.25+ и Ninja;
- Catch2 3 для сборки тестов (`BUILD_TESTING` по умолчанию включён).

Во время работы:

- ноутбук с Linux и обычными sysfs `power_supply`, `backlight` и PCI;
- `power-profiles-daemon` и `powerprofilesctl`; демон должен быть запущен и
  должен быть единственным менеджером частот/питания CPU. Инструменты,
  выставляющие `scaling_governor` или конфликтующие за EPP `intel_pstate`,
  могут приводить к ошибке `EBUSY` при смене профиля.

Опционально:

| Зависимость | Для чего нужна |
| --- | --- |
| `acpi_call` | `GPU_OFF_METHOD = acpi`; helper загружает модуль через `modprobe` при необходимости |
| `nvidia-smi` | потребление NVIDIA GPU в `status` и `gpu status` |
| `notify-send` | уведомление на рабочем столе после политики |
| `udev` | ожидание udev при загрузке и обработка USB hotplug |
| `niri`, `jq` | только для примера хука в `contrib/` |

`brightnessctl` не является зависимостью: для ручной регулировки яркости
используйте любой инструмент; `laptop-powerctl` пишет sysfs напрямую через
helper.

## Сборка и тесты

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DLAPTOP_POWERCTL_WERROR=ON
cmake --build build
ctest --test-dir build
```

`-DLAPTOP_POWERCTL_WERROR=ON` опционален; в release-сборках он по умолчанию
выключен. Поскольку `BUILD_TESTING` по умолчанию включён, для `ctest` нужен
Catch2 3. Для сборки, из которой нужно только установить бинарники,
используйте `-DBUILD_TESTING=OFF`.

Собранный бинарник можно запускать из каталога сборки для команд чтения и
dry-run:

```sh
./build/laptop-powerctl status
./build/laptop-powerctl config show
./build/laptop-powerctl policy apply --source auto --dry-run
```

Привилегированным записям и шагам применения политики в `watch` нужен
установленный setuid `laptop-powerctl-helper`, который появляется только после
установки.

## Установка

Соберите от обычного пользователя, затем установите от root командой
`sudo ./install.sh` (или `doas ./install.sh`) из своей учётной записи:

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
cmake --build build
sudo ./install.sh
```

Запускайте установщик из обычной учётной записи, а не из root-оболочки: он
использует `SUDO_USER`/`DOAS_USER`, чтобы найти пользователя, и ставит helper с
группой `wheel` или `sudo`. Пользователь должен состоять в одной из этих
групп. Если установщик запущен без пользователя (например, из root-оболочки) и
группы `wheel` нет, helper становится `root:root`, и вызывать его может только
root.

Не запускайте сам `laptop-powerctl` через `sudo`: он прочитает конфигурацию
root и пропустит хуки; setuid-helper вызывается самой утилитой.

`install.sh` принимает `--prefix`, `--destdir`, `--build-dir`, `--uninstall`,
`--purge` (вместе с `--uninstall`), `--dry-run` и `--help`. Он устанавливает:

- `laptop-powerctl`, setuid-helper `laptop-powerctl-helper` и симлинк `lpctl`;
- man-страницу, дополнения для bash/zsh/fish и пример хука;
- systemd-юнит и OpenRC-oneshot;
- udev-правило для USB autosuspend;
- `/etc/laptop-powerctl.conf`, если его ещё нет.

Существующая конфигурация сохраняется. Если она старше установленного образца,
`install.sh` перечисляет отсутствующие в ней ключи; эти ключи сохраняют
значения по умолчанию, пока вы их не добавите. Скрипт не редактирует
пользовательскую конфигурацию; он печатает команду для boot-сервиса вашей
init-системы и напоминание о запуске `watch`.

Helper устанавливается как `root:wheel` или `root:sudo`, режим `4750`, и
установщик отказывается делать реальную установку на `nosuid`-разделе.
Пользователи вне выбранной группы вызвать его не могут. При `--destdir`
staged-установка не выставляет владельца и режим сама; скрипт печатает нужный
шаг `root:<wheel|sudo>` и `4750` для упаковщика.

После реальной установки или удаления скрипт перезагружает udev-правила, если
доступен `udevadm` (пропускается с `--destdir` или `--dry-run`). Правило
устанавливается в `<prefix>/lib/udev/rules.d/`; udev читает этот каталог для
`/usr` и `/usr/local`. При другом prefix скопируйте правило в
`/etc/udev/rules.d/`.

Systemd-юнит устанавливается в `<prefix>/lib/systemd/system/`; `/usr` и
`/usr/local` — стандартные пути поиска systemd, а при другом prefix
скопируйте его в `/etc/systemd/system/` перед включением. Пример хука
устанавливается в `<prefix>/share/laptop-powerctl/examples/display-niri.sh`
(по умолчанию `/usr/local`).

## Быстрый старт

Запускайте от обычного пользователя рабочего стола, без `sudo`:

```sh
laptop-powerctl status
laptop-powerctl policy show
laptop-powerctl policy apply --source auto --dry-run
laptop-powerctl policy apply --source auto
laptop-powerctl watch
```

`policy apply` применяет политику один раз; `--dry-run` печатает, что будет
сделано, ничего не меняя. Для автоматического переключения при подключении и
отключении адаптера питания запускайте `laptop-powerctl watch` вместе с сессией
(см. «Watch и запуск в сессии» ниже).

## Что меняется и как вернуть обратно

С настройками по умолчанию из `etc/laptop-powerctl.conf` политика меняет
только:

- профиль PPD: `balanced` на AC и `power-saver` на батарее;
- экономию энергии аудио (`AUDIO_POWER_SAVE = 1`):
  `snd_hda_intel/power_save` выставляется в 1 на батарее и 0 на AC;
- зарядку USB: 1 на AC и 0 на батарее, если платформа предоставляет атрибут
  `usb_charging`.

`USB_AUTOSUSPEND`, `WIFI_POWER_SAVE`, подсветка (`AC_BRIGHTNESS`,
`BATTERY_BRIGHTNESS`), GPU (`AC_GPU`, `BATTERY_GPU`) и уход за батареей
(`CHARGE_LIMIT = keep`, `CONSERVATION_MODE = auto`) по умолчанию выключены или
не трогаются.

Порог заряда и conservation — настройки прошивки/EC: они сохраняются после
перезагрузки и после удаления утилиты. Установка `CHARGE_LIMIT = keep` или
`CONSERVATION_MODE = auto` лишь перестаёт менять их; прежнее значение не
восстанавливается. Используйте `charge set` или настройки прошивки, чтобы
вернуть их. `AC_GPU = off`/`BATTERY_GPU = off` с `GPU_OFF_METHOD = acpi`
инвазивен (см. «Дискретная видеокарта»), а `gpu pin on` не истекает.
`install.sh --uninstall` удаляет только установленные файлы; он не откатывает
настройки времени выполнения, не останавливает `watch` и не отключает
boot-сервис.

## Boot-сервис

`install.sh` устанавливает рядом systemd-юнит и OpenRC-скрипт и печатает
команду для текущей init-системы, но сам сервис никогда не включает. Сервис —
oneshot, который один раз применяет политику при загрузке до менеджера
дисплея. Если для источника при загрузке настроено `AC_GPU = off` или
`BATTERY_GPU = off` (оба по умолчанию `keep`), путь ACPI оставляет дискретную
видеокарту выключенной и вне шины до запуска композитора, поэтому её DRM-узлы
не появляются. При runtime PM драйвер остаётся привязанным, а DRM-узлы
существуют, хотя устройство приостановлено; при `keep` oneshot не трогает GPU.

Включите сервис для init-системы, которую использует машина, через `sudo`:

```sh
# systemd
sudo systemctl enable --now laptop-powerctl-boot.service
```

```sh
# OpenRC
sudo rc-update add laptop-powerctl-boot default
sudo rc-service laptop-powerctl-boot start
```

Сервис ждёт до 30 секунд, пока udev завершит обработку, прежде чем применить
политику. Systemd-юнит выполняет `udevadm settle --timeout=30 || true`, поэтому
отсутствие `udevadm` не блокирует загрузку; OpenRC-скрипт ждёт только при
наличии `udevadm`. В других init-системах запускайте
`laptop-powerctl policy apply --source auto` из загрузочного скрипта или
запускайте `watch` в пользовательской сессии.

## Watch и запуск в сессии

`watch` работает в переднем плане. Он не устанавливается как системный
сервис; запускайте его вместе с сессией рабочего стола от обычного
пользователя. При старте (и после `watch reload`) он сразу применяет политику,
а затем снова при каждой смене источника питания:

```sh
laptop-powerctl watch            # следить до прерывания
laptop-powerctl watch --once     # применить один раз и выйти
laptop-powerctl watch status     # запущен? PID?
laptop-powerctl watch reload     # перечитать конфигурацию и применить заново
```

Долгоживущий экземпляр `watch` может быть только один; он держит
`$XDG_RUNTIME_DIR/laptop-powerctl-watch.lock`, с запасным путём
`~/.cache/laptop-powerctl/watch.lock` (или приватный каталог в `/tmp`, если не
задан и `HOME`). `watch --once` применяет политику один раз и выходит без
захвата блокировки. `watch reload` посылает запущенному процессу `SIGUSR1` и
заново применяет конфигурацию; он не заменяет бинарник, поэтому после
обновления перезапустите `watch`. `POLL_INTERVAL_MS` задаёт интервал опроса
(минимум 200 мс). `watch` работает от пользователя рабочего стола, поэтому
хуки выполняются, в отличие от root boot oneshot. Остановите его через Ctrl-C
в терминале или завершите процесс по PID из `watch status`.

Для niri добавьте эту строку в `~/.config/niri/config.kdl`, если её нет:

```kdl
spawn-at-startup "laptop-powerctl" "watch"
```

затем перезапустите niri, чтобы он прочитал конфигурацию. Другие окружения
рабочего стола могут запускать `watch` через запись XDG autostart, например
`${XDG_CONFIG_HOME:-$HOME/.config}/autostart/laptop-powerctl-watch.desktop`:

```ini
[Desktop Entry]
Type=Application
Name=laptop-powerctl watch
Exec=laptop-powerctl watch
```

Запись должна запускаться в графической пользовательской сессии; не
запускайте `watch` через `sudo` или из root-сервиса.

## Команды

| Команда | Назначение |
| --- | --- |
| `status [--json]` | источник, заряд, профиль PPD, потребление, состояние GPU |
| `policy apply [--source ac\|battery\|auto] [--dry-run] [--json]` | применить политику |
| `policy show [--source ac\|battery\|auto] [--json]` | разрешённая политика для источника (по умолчанию текущий) |
| `gpu status [--json]` | производитель, метод, потребление, состояние runtime, pin, занятость |
| `gpu on\|off [--dry-run] [--json]` | выключить или включить питание дискретной GPU сейчас |
| `gpu load\|unload [--dry-run] [--json]` | загрузить или выгрузить модули NVIDIA |
| `gpu pin on\|off` | запретить или разрешить выключение; не включает питание |
| `gpu run <command> [args...]` | включить, выполнить, выключить (синоним: `gpu-run`) |
| `charge [show] [--json]` | порог заряда, стартовый порог, режим conservation |
| `charge set <percent\|on\|off> [--dry-run] [--json]` | задать порог или conservation через helper |
| `hook list` | показать все записи в `hooks.d` и их состояние |
| `hook run ac\|battery` | запустить хуки сейчас для события |
| `watch [--once]` | следить за AC/батареей в переднем плане |
| `watch status [--json]` | сообщить, запущен ли `watch` |
| `watch reload` | попросить запущенный `watch` перечитать конфигурацию |
| `config show [--json]` | итоговая конфигурация с источниками значений |
| `config path` | пути системной и пользовательской конфигурации |
| `config validate` | завершиться ошибкой при неизвестных ключах или неверных значениях |
| `completion bash\|zsh\|fish` | напечатать скрипт дополнения |
| `version` | напечатать версию |
| `help [command]` | напечатать справку |

Глобальные опции:

| Опция | Значение |
| --- | --- |
| `--root <dir>` | альтернативный корень sysfs; для тестов |
| `--config <file>` | дополнительный слой конфигурации, применяется последним |
| `--color auto\|always\|never` | режим цвета для человекочитаемого вывода |
| `-v`, `--verbose` | выводить информационные сообщения в stderr |
| `-q`, `--quiet` | подавлять предупреждения и подтверждения, но не ошибки и не JSON |
| `-h`, `--help` | напечатать справку и выйти; распознаётся перед командой |
| `--version` | напечатать версию; распознаётся перед командой |

Команды с `--json` печатают один объект за вызов; имена полей стабильны:
`status`, `policy apply`, `policy show`, `gpu status`, `gpu on|off`,
`gpu load|unload`, `charge` (и `charge show`), `charge set`, `watch status` и
`config show`. `policy apply --json` содержит `source`, `ok` и разрешённое
состояние `gpu`.

## Конфигурация

Конфигурация читается слоями, более поздние побеждают:

1. `/etc/laptop-powerctl.conf`
2. `${XDG_CONFIG_HOME:-$HOME/.config}/laptop-powerctl/config`
3. каждый `--config <file>` из командной строки

Образец в `etc/laptop-powerctl.conf` описывает каждый ключ. Большинству
ноутбуков нужны лишь несколько ключей, например `AC_PROFILE`,
`BATTERY_PROFILE`, `AC_GPU`/`BATTERY_GPU`, `CHARGE_LIMIT` и ключи подсветки.
Используйте:

```sh
laptop-powerctl config show
laptop-powerctl config path
laptop-powerctl config validate
```

Чтобы создать или отредактировать пользовательскую конфигурацию:

```sh
mkdir -p "${XDG_CONFIG_HOME:-$HOME/.config}/laptop-powerctl"
"${EDITOR:-vi}" "${XDG_CONFIG_HOME:-$HOME/.config}/laptop-powerctl/config"
laptop-powerctl config validate
```

`config show` печатает каждое значение и его источник. `config validate`
завершается с кодом 2 при неизвестном ключе или неверном значении. Неизвестные
ключи сообщаются, а не принимаются молча.

### Все ключи

| Ключ | По умолчанию | Значение |
| --- | --- | --- |
| `AC_PROFILE` | `balanced` | профиль PPD на AC: `performance`, `balanced`, `power-saver` |
| `BATTERY_PROFILE` | `power-saver` | профиль PPD на батарее |
| `AUDIO_POWER_SAVE` | `1` | при 1 задаёт `/sys/module/snd_hda_intel/parameters/power_save` в 1 на батарее и 0 на AC; 0 не трогает |
| `WIFI_POWER_SAVE` | `0` | при 1 задаёт `/sys/module/iwlwifi/parameters/power_save` в Y на батарее и N на AC; 0 не трогает |
| `USB_AUTOSUSPEND` | `0` | при 1 задаёт USB `power/control` в `auto` на батарее и `on` на AC; 0 не трогает устройства и очищает сохранённое значение |
| `TRICKLE_CHARGE` | `auto` | действие PPD `trickle_charge`: `auto`, `on`, `off` |
| `BACKLIGHT` | пусто | устройство подсветки из `/sys/class/backlight`; пусто — автовыбор |
| `AC_BRIGHTNESS` | `keep` | `keep` или процент от 1 до 100 на AC |
| `BATTERY_BRIGHTNESS` | `keep` | `keep` или процент от 1 до 100 на батарее |
| `CHARGE_LIMIT` | `keep` | `keep` или процент от 1 до 100 в `charge_control_end_threshold` |
| `CONSERVATION_MODE` | `auto` | Lenovo `conservation_mode`: `auto`, `on`, `off` |
| `AC_GPU` | `keep` | действие с dGPU на AC: `on`, `off`, `keep` |
| `BATTERY_GPU` | `keep` | действие с dGPU на батарее |
| `GPU_OFF_METHOD` | `auto` | `auto`, `runtime-pm`, `acpi`, `none` |
| `NOTIFY` | `1` | показать уведомление рабочего стола после успешной политики |
| `POLL_INTERVAL_MS` | `2000` | интервал опроса `watch`, не меньше 200 |
| `HOOK_TIMEOUT` | `10` | секунд на хук, ограничивается 1..600 |
| `COLOR` | `auto` | `auto`, `always`, `never` |

Зарядка USB не является ключом: если платформа предоставляет атрибут
`usb_charging`, политика выставляет его в 1 на AC и 0 на батарее.

Логические ключи принимают `1`/`true`/`on` и `0`/`false`/`off`.

## Подробности политики

`policy apply --source auto` определяет текущий источник по устройствам
`power_supply`. Значение по умолчанию — `auto`. С `--dry-run` команда печатает
разрешённые действия и не вызывает ни helper, ни хуки; настройки sysfs, PPD и
зарядки не применяются.

`watch` применяет политику при старте и при каждой смене источника. Профиль,
изменённый вручную через `powerprofilesctl set`, пока `watch` уже работает,
сохраняется до смены источника питания; `policy apply` возвращает настроенный
профиль, не трогая кабель.

Ошибка профиля PPD, настроенной подсветки, шага GPU или хука помечает
применение как неуспешное. Ошибки параметров ядра, ухода за батареей и
conservation не проваливают политику: они best-effort, так как атрибуты
различаются между ноутбуками.

## Политика подсветки

Подсветка экрана — часть политики, а не отдельная команда:

| Ключ | По умолчанию | Значение |
| --- | --- | --- |
| `BACKLIGHT` | пусто | имя устройства подсветки; пусто — автовыбор |
| `AC_BRIGHTNESS` | `keep` | `keep` или процент от 1 до 100 |
| `BATTERY_BRIGHTNESS` | `keep` | `keep` или процент от 1 до 100 |

Без `BACKLIGHT` выбирается подсветка, чей симлинк `device` ведёт к PCI-устройству
с `boot_vga` = 1, а если такой нет — первая по имени подсветка с
положительным `max_brightness`. Задайте `BACKLIGHT = intel_backlight` (или
другую запись из `/sys/class/backlight`), если автовыбор ошибочен.

Запись идёт через setuid-helper, потому что атрибут `brightness` обычно доступен
только root. Для ручной регулировки яркости используйте любой инструмент,
например `brightnessctl`; `laptop-powerctl` от него не зависит и пишет sysfs
напрямую через helper.

## Уход за батареей

Уход за батареей не зависит от источника питания, поэтому оба ключа
глобальные:

| Ключ | По умолчанию | Значение |
| --- | --- | --- |
| `CHARGE_LIMIT` | `keep` | `keep` или процент от 1 до 100 |
| `CONSERVATION_MODE` | `auto` | `auto`, `on` или `off` |

`keep` не трогает порог прошивки. Процент записывается в
`charge_control_end_threshold`. `CONSERVATION_MODE` — атрибут платформы
Lenovo/ideapad `conservation_mode`: встроенный контроллер применяет
фиксированный лимит, а не процент, а `auto` его не трогает. Оба записываются
`policy apply` через setuid-helper; не каждый ноутбук предоставляет тот или
иной атрибут. Отсутствие настроенного механизма даёт предупреждение и не
останавливает остальную политику. Механизмы независимы, поэтому машина с одним
из них полностью работоспособна.

`charge` показывает, что предоставляет прошивка:

```text
device: BAT0
limit: 80%
start: 75%
conservation: off
```

`limit: not supported` означает, что у батареи нет
`charge_control_end_threshold`; если устройство батареи не найдено вообще,
`charge` завершается с ошибкой. Строка `conservation` опускается, если
платформа не имеет `conservation_mode`. С `--json` объект всегда содержит
`device`, `limit`, `start`, `conservation` и `conservation_device`, с `null`
для отсутствующих значений.

```sh
laptop-powerctl charge            # текущие значения
laptop-powerctl charge --json     # стабильный JSON-объект
laptop-powerctl charge set 80     # процентный порог через helper
laptop-powerctl charge set on     # включить Lenovo conservation mode
laptop-powerctl charge set off    # выключить Lenovo conservation mode
```

`charge set <percent>` требует батарею с `charge_control_end_threshold`;
`charge set on|off` требует платформенное устройство с `conservation_mode`.
Стартовый порог только для чтения.

`policy apply` применяет `CHARGE_LIMIT` и `CONSERVATION_MODE`, когда они не
`keep`/`auto`; при `keep` или `auto` текущее значение прошивки не трогается,
поэтому разовый `charge set` сохраняется, пока его не изменит другой
инструмент.

## Параметры питания ядра

Политика применяет эти атрибуты, когда они существуют:

- `AUDIO_POWER_SAVE`: при 1 задаёт
  `/sys/module/snd_hda_intel/parameters/power_save` в 1 на батарее и 0 на AC;
  0 не трогает.
- `WIFI_POWER_SAVE`: при 1 задаёт
  `/sys/module/iwlwifi/parameters/power_save` в Y на батарее и N на AC; 0 не
  трогает.
- Зарядка USB: атрибут платформы `usb_charging` в 1 на AC и 0 на батарее, если
  платформа его предоставляет.
- `USB_AUTOSUSPEND`: при 1 задаёт `power/control` каждого USB-устройства в
  `auto` на батарее и `on` на AC. По умолчанию выключено, потому что некоторые
  устройства ввода долго просыпаются.

`USB_AUTOSUSPEND` применяется также к устройствам, подключённым после запуска
политики. `policy apply` сохраняет разрешённое значение в
`/run/laptop-powerctl/usb-autosuspend`, а установленное udev-правило вызывает
`laptop-powerctl-helper usb-autosuspend-device` для каждого нового USB-устройства.
Когда `USB_AUTOSUSPEND = 0`, сохранённое значение очищается, и правило ничего
не делает.

`TRICKLE_CHARGE` включает, выключает или не трогает действие `trickle_charge`
power-profiles-daemon.

## Хуки

Хуки — исполняемые файлы в
`${XDG_CONFIG_HOME:-$HOME/.config}/laptop-powerctl/hooks.d/`; они запускаются
после встроенных настроек для разрешённого источника. Используются только
обычные файлы с именем, не начинающимся с `.`, и с битом выполнения; подкаталоги
и прочие файлы пропускаются. Симлинки на исполняемые файлы следуются. Хуки
выполняются в порядке байтов имён.

Каждый хук запускается напрямую, без оболочки, со стандартным вводом
`/dev/null`, рабочим каталогом `$HOME` (или `/`, если `HOME` не задан), и
текущим окружением плюс:

| Переменная | Значение |
| --- | --- |
| `LAPTOP_POWERCTL_EVENT` | `ac` или `battery` |
| `LAPTOP_POWERCTL_PROFILE` | настроенный профиль для этого источника |
| `LAPTOP_POWERCTL_GPU` | `on`, `off` или `keep` для этого источника |

Стандартный вывод и ошибки перехватываются и печатаются в stderr по строкам с
префиксом `hook <filename>: `, до 4096 байт на хук; более длинный вывод
заканчивается на `... (truncated)`. `HOOK_TIMEOUT` секунд (по умолчанию 10,
ограничение 1..600) ограничивают каждый хук; при таймауте убивается вся группа
процессов. Ненулевой код выхода или таймаут помечает применение политики как
неуспешное, но встроенные настройки остаются применёнными, а остальные хуки
всё равно выполняются. Хуки работают только от пользователя рабочего стола:
если процесс выполняется от root (эффективный UID 0), включая boot oneshot или
`sudo laptop-powerctl`, хуки пропускаются.

`hook list` показывает каждую запись и состояние: `ok`, `not executable` или
`skipped`. `hook run ac|battery` запускает хуки сейчас с настроенным профилем
и действием GPU для этого источника. Запуск `hook run` от root печатает, что
хуки пропущены, и выходит с кодом 0.

В репозитории есть пример для niri. Копируйте его, только если нужно такое
поведение, затем проверьте и запустите хуки вручную:

```sh
config_dir="${XDG_CONFIG_HOME:-$HOME/.config}/laptop-powerctl"
mkdir -p "$config_dir/hooks.d"
cp /usr/local/share/laptop-powerctl/examples/display-niri.sh \
    "$config_dir/hooks.d/10-display-niri.sh"
chmod +x "$config_dir/hooks.d/10-display-niri.sh"
laptop-powerctl hook list
laptop-powerctl hook run battery
```

Если проект установлен с другим prefix, поправьте путь `/usr/local`.
Пример читает `LAPTOP_POWERCTL_EVENT` и задаёт частоту обновления и VRR первого
выхода niri, сохраняя текущее разрешение: 165 Гц с VRR для AC, 60 Гц без VRR для
батареи. Нужны `niri`, `jq` и живой `NIRI_SOCKET`. Поправьте частоты в
скопированном скрипте под панель; проверьте без изменения дисплея:

```sh
LAPTOP_POWERCTL_EVENT=ac \
    "${XDG_CONFIG_HOME:-$HOME/.config}/laptop-powerctl/hooks.d/10-display-niri.sh" \
    --dry-run
```

У `laptop-powerctl hook run` нет `--dry-run`, он запускает хуки по-настоящему.

Частота обновления намеренно не встроена: управление дисплеем зависит от
композитора, и хук — точка расширения.

## Дискретная видеокарта

Дискретная видеокарта — это контроллер дисплея, не являющийся загрузочным VGA
устройством. Распознаются производители NVIDIA и AMD. Дискретная видеокарта
Intel пока не распознаётся: `gpu status` сообщает `vendor: none`, команды
питания завершаются ошибкой unsupported, `gpu load|unload` печатают, что
управляют только модулями NVIDIA, а `gpu pin` — no-op. На машине, где
единственный контроллер дисплея — загрузочное VGA-устройство, дискретной
видеокарты нет, и команды GPU — no-op.

Две независимые оси управления GPU:

- `gpu on` и `gpu off` включают или выключают питание; `AC_GPU` и
  `BATTERY_GPU` задают то же действие на источник через `on`, `off` или `keep`
  (по умолчанию `keep`).
- `gpu load` и `gpu unload` только загружают или выгружают модули NVIDIA,
  например чтобы починить частичный стек или подготовить PRIME. Они не зависят
  от настроек питания и являются no-op на AMD.

`GPU_OFF_METHOD` выбирает способ отключения питания:

- `auto` (по умолчанию) использует runtime PM, если устройство сообщает
  поддержку runtime D3, или если это AMD; иначе разрешается в `none`, и команды
  питания завершаются ошибкой unsupported. ACPI он никогда не угадывает.
- `runtime-pm` принудительно включает runtime PM и падает, если устройство его
  не поддерживает.
- `acpi` принудительно использует старый путь ACPI `_OFF`/`_ON` (только NVIDIA;
  для AMD отклоняется) и падает, если нет пути в прошивке или `acpi_call`.
- `none` никогда не трогает питание GPU; `gpu on`/`gpu off` завершаются ошибкой
  unsupported, а сочетание с `AC_GPU` или `BATTERY_GPU` в `on` или `off`
  приводит к ошибке реального `policy apply` с кодом 1 (при `--dry-run`
  печатается предупреждение и код 0).

`auto` не откатывается на ACPI, потому что метод прошивки инвазивен: он
отвязывает драйвер, и устройство исчезает с шины до выполнения `_ON`. Явное
указание `GPU_OFF_METHOD = acpi` оставляет этот выбор осознанным.

`gpu status` сообщает состояние драйвера, производителя, разрешённый метод,
PCI-состояние питания, потребление, pin, занятые процессы и устаревшие узлы
NVIDIA; с `--json` он также содержит `reason` (пустая строка, когда
`safe_to_off` истинно). В человекочитаемом выводе `reason` нет. Состояние
драйвера — `loaded`, `partial`, `unloaded` или `unknown` для NVIDIA; для AMD
вместо него выводится состояние runtime (`active`, `suspended` или `unknown`).
На NVIDIA потребление читается через `nvidia-smi` только если модуль уже
загружен (утилита никогда не загружает драйвер ради запроса потребления); на
AMD — из узла hwmon `amdgpu`, если платформа его предоставляет. Частичный стек
NVIDIA при `keep` не трогается; запустите `gpu load`, чтобы завершить его.

На AMD runtime PM поддерживается, а команды модулей не применяются; путь AMD
экспериментальный и не проверялся на реальном железе в этом репозитории. При
runtime PM привязанный драйвер нормален и сам по себе не делает устройство
небезопасным для выключения; мешают процессы, держащие DRM- или NVIDIA-узлы.

`gpu pin on` — защёлка для задачи, которую вы запускаете сами; она не включает
питание и не истекает. Используйте `gpu pin off`, когда задача завершена.
`gpu run` создаёт pin, включает GPU, выполняет команду, выключает GPU и снимает
pin; он возвращает код выхода команды без изменений. Если метод не разрешается,
он откатывается к загрузке и выгрузке модулей. Ошибка очистки печатается как
предупреждение и не меняет код выхода команды.

Выключение питания отказывается работать, если GPU закреплён или процесс
держит его устройства, с кодом выхода 3. На пути runtime PM `gpu off` выставляет
`power/control` в `auto` и ждёт `D3cold`; модули он не выгружает. На пути ACPI,
если драйвер загружен, а GPU приостановлена в `D3cold`, `gpu off` сначала
будит её до `D0`, затем выгружает; ошибка пробуждения сохраняет ошибку
`reboot required`. Путь ACPI выгружает модули NVIDIA, отвязывает каждую функцию
слота, вызывает `_OFF` и ждёт `D3cold` или исчезновения устройства с шины. Он
никогда не выгружает общий модуль `snd_hda_intel`.

На машине без дискретной видеокарты `gpu status` сообщает `none`, `gpu
on|off|load|unload|pin` — успешные no-op, а `gpu run` выполняет команду
напрямую.

### `gpu run` и композиторы

При запущенном композиторе он держит DRM-узел открытым, поэтому финальное
выключение питания может не удаться. `gpu run` печатает предупреждение,
сохраняет код выхода выполненной команды и снимает pin; отдельные `gpu off` и
`gpu unload` отказываются работать с кодом 3, пока GPU закреплён или занят.
`gpu run` также предупреждает, если устройство уже занято другими процессами.
Используйте его при загрузке, до старта композитора или в сессии без него.

## Состояние

`status` печатает источник питания, заряд батареи и её состояние, активный
профиль PPD, потребление батареи, мощность пакета CPU, если платформа
предоставляет RAPL, и состояние дискретной GPU, состояние питания, потребление
и метод. Заряд окрашивается по уровню (красный ниже 15 %, жёлтый ниже 30 %).

Потребление батареи — мгновенное значение `power_now` (или
`current_now * voltage_now`), то есть оно уже учитывает всю систему; `cpu_w` —
отдельная диагностика RAPL, и прибавлять её не нужно.

`status --json` содержит `source`, `capacity`, `state`, `profile`, `power_w`,
`charging`, `cpu_w`, `gpu` (`state`, `power`, `draw_w`, `method`),
`charge_types` и `charge_type`. Отсутствующие числовые значения равны `null`.

`gpu status --json` содержит `state`, `vendor`, `method`, `runtime`, `pinned`,
`busy` (объекты с `pid` и `name`), `stale_nodes`, `power_state`, `draw_w`,
`acpi_path`, `functions`, `safe_to_off`, `reason` и `stuck_module`.

## Привилегии и безопасность

Сам бинарник работает от пользователя. Привилегированные операции выполняет
`laptop-powerctl-helper`, установленный setuid root с режимом `4750`.
Установщик выбирает группу `wheel` или `sudo` по вызывающему пользователю и
отказывается, если пользователь не состоит ни в одной из них; без вызывающего
пользователя и без группы `wheel` он откатывается к `root:root`, и вызывать
helper может только root. Он принимает вызывающих, которые являются root или
состоят в его группе, очищает окружение и предоставляет только фиксированные
операции:

- питание GPU, загрузка/выгрузка модулей и вызовы ACPI;
- запись runtime PM;
- запись параметров ядра, USB autosuspend и зарядки USB;
- смена профиля и действия PPD;
- запись подсветки и ухода за батареей;
- запрос мощности CPU только для чтения.

Каждый вызов — отдельный процесс с таймаутом, задаваемым вызывающей стороной;
изменяющие операции helper сериализуются блокировкой в
`/run/laptop-powerctl`, а запрос мощности CPU только для чтения блокировку не
берёт. Долгоживущего процесса root нет. Helper никогда не принимает
произвольную команду или путь. `gpu run` выполняет пользовательскую команду
от пользователя, а не через helper; через helper идут только шаги питания GPU и
модулей.

## Файлы и пути

| Путь | Назначение |
| --- | --- |
| `/etc/laptop-powerctl.conf` | системная конфигурация |
| `${XDG_CONFIG_HOME:-$HOME/.config}/laptop-powerctl/config` | пользовательская конфигурация |
| `${XDG_CONFIG_HOME:-$HOME/.config}/laptop-powerctl/hooks.d/` | пользовательские хуки |
| `$XDG_RUNTIME_DIR/laptop-powerctl-gpu.pin` | ручной pin или pin от `gpu run` |
| `$XDG_RUNTIME_DIR/laptop-powerctl-watch.lock` | PID и блокировка запущенного `watch` |
| `/run/laptop-powerctl/usb-autosuspend` | последнее применённое значение USB autosuspend |
| `/run/laptop-powerctl/gpu-off` | запись ACPI-выключения для `gpu on` |
| `/run/laptop-powerctl/laptop-powerctl-helper.lock` | сериализация helper |
| `<prefix>/lib/udev/rules.d/90-laptop-powerctl-usb.rules` | udev-правило для USB hotplug |
| `<prefix>/lib/systemd/system/laptop-powerctl-boot.service` | systemd boot oneshot |
| `/etc/init.d/laptop-powerctl-boot` | OpenRC boot oneshot |
| `<prefix>/share/laptop-powerctl/examples/display-niri.sh` | пример хука для niri |

Пути pin и lock-файла `watch` откатываются к `~/.cache/laptop-powerctl/`, когда
`XDG_RUNTIME_DIR` не задан: pin называется `laptop-powerctl-gpu.pin`, а lock —
`watch.lock`. Если не задан и `HOME`, они откатываются к приватному каталогу в
`/tmp` с именем `laptop-powerctl-<uid>`.

## Диагностика проблем

- **Профиль PPD падает с `EBUSY` или не применяется:** убедитесь, что
  `power-profiles-daemon` установлен, включён и запущен, и что никакой другой
  инструмент (например, менеджер governor или `intel_pstate`) не меняет
  настройки частоты CPU.
- **Хуки не выполняются:** `laptop-powerctl` запущен от root, например через
  `sudo` или boot oneshot. Запускайте команды политики от пользователя рабочего
  стола.
- **`gpu off` или `gpu unload` завершаются с кодом 3:** GPU закреплён или занят.
  `laptop-powerctl gpu status` показывает pin и процессы, держащие устройства.
  Снимите pin через `gpu pin off` или дождитесь завершения этих процессов.
- **`GPU_OFF_METHOD = acpi` не работает:** отсутствует модуль `acpi_call` или
  путь ACPI в прошивке. Установите `acpi_call` и проверьте `gpu status --json`
  (`reason` равен `no-acpi-path` или `acpi-unsupported`); используйте runtime PM,
  если устройство его поддерживает.
- **Привилегированные шаги падают с ошибкой прав:** helper должен быть setuid, а
  ваш пользователь — состоять в его группе; проверьте владельца, группу и режим
  `4750` (см. «Установка»).
- **Ошибки конфигурации (код 2):** выполните `laptop-powerctl config validate` и
  `laptop-powerctl config show`, чтобы увидеть неизвестные ключи, неверные
  значения и слой, из которого пришло каждое значение.
- **Команды GPU сообщают `none` или unsupported:** на машине нет дискретной
  видеокарты, или это дискретная видеокарта Intel, которая не распознаётся; в
  первом случае команды — no-op, во втором — ошибка.

## Коды выхода

| Код | Значение |
| --- | --- |
| `0` | успех |
| `1` | ошибка времени выполнения или железа: шаг политики не удался, unsupported, `watch reload` без запущенного `watch` |
| `2` | ошибка использования, неизвестная команда или неверная конфигурация |
| `3` | отказ по предусловию: GPU закреплён или занят в команде `gpu`, другой экземпляр `watch` |

`gpu run` возвращает код выхода выполненной команды (от `0` до `255`), как
только команда запущена. `policy apply` сообщает о закреплённой или занятой GPU
как о неудачном шаге политики (код 1); `gpu off` и `gpu unload` возвращают 3
напрямую.

## Дополнения оболочки

```sh
source <(laptop-powerctl completion bash)   # bash
mkdir -p ~/.zsh/completions
laptop-powerctl completion zsh > ~/.zsh/completions/_laptop-powerctl  # zsh, каталог в fpath
laptop-powerctl completion fish | source    # fish
```

`install.sh` устанавливает файлы дополнений для bash, zsh и fish в prefix
установки. Эти же скрипты дополняют и `laptop-powerctl`, и симлинк `lpctl`.

## Удаление

Сначала остановите `watch` и отключите boot-сервис:

```sh
# systemd
sudo systemctl disable --now laptop-powerctl-boot.service
# OpenRC
sudo rc-update del laptop-powerctl-boot default
```

Затем удалите установленные файлы:

```sh
sudo ./install.sh --uninstall
sudo ./install.sh --uninstall --purge   # также удалить /etc/laptop-powerctl.conf
```

Для удаления читается манифест из того же каталога сборки (`build` по
умолчанию или `--build-dir`), поэтому сохраняйте каталог сборки до удаления.
Манифест удаляет установленные файлы; `--purge` дополнительно удаляет системную
конфигурацию. Пользовательская конфигурация и хуки не трогаются. Удаление не
откатывает настройки времени выполнения (профиль PPD, подсветку, питание GPU,
порог заряда или conservation); см. «Что меняется и как вернуть обратно».

## Лицензия

MIT. См. [LICENSE](LICENSE).
