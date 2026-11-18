# Замеры (Task 0)

Дата: 2026-11-18. Ядро 7.3.3-gentoo, модуль `ideapad-laptop` собран как `m` и загружен через `insmod`.

## Что появилось после загрузки модуля

```
dmesg:
  ACPI: battery: new hook: Ideapad Battery Extension
  input: Ideapad extra buttons as /devices/.../VPC2004:00/input/input21
  ideapad_acpi VPC2004:00: DYTC interface is not available
```

`/sys/bus/platform/devices/VPC2004:00/`: `camera_power`, `conservation_mode`, `fan_mode`, `fn_lock`, `leds`, `rfkill`, `usb_charging`, `wakeup`, `input`.

| Проверка | Результат |
|---|---|
| `BAT0/charge_types` | `Fast [Standard] Long_Life` — доступны все три типа, текущий `Standard` |
| `VPC2004:00/conservation_mode` | `0` (атрибут есть, устаревший, но пишется) |
| `/sys/firmware/acpi/platform_profile` | отсутствует |
| `ideapad_acpi` DYTC | `DYTC interface is not available` |
| `powerprofilesctl list` | `performance`/`balanced`/`power-saver`, у всех `PlatformDriver: placeholder` |
| `CONFIG_IDEAPAD_LAPTOP` | `m` |

## Выводы для плана

1. Порог заряда доступен: `charge_types` даёт `Standard`, `Fast` (Rapid Charge), `Long_Life` (~60% с гистерезисом ~55%).
2. Гранулярных 70–75% прошивка не отдаёт. Софт-порог 72% реализуем только переключением `Standard`/`Long_Life` по уровню заряда и требует калибровки (Step 3 Task 0 не выполнялся). По умолчанию `CHARGE_TARGET = 0`, лимит не применяется.
3. `platform_profile` недоступен (нет DYTC) — PPD-драйвер платформы остаётся `placeholder`, профиль меняет только `intel_pstate`. Ожидаемо для Intel-ревизии Legion.
4. Дополнительно доступны `fan_mode`, `fn_lock`, `usb_charging`, `camera_power` — кандидаты на профильные ручки в Task 5 (требуют проверки допустимых значений).
5. `trickle_charge` в PPD выключен до загрузки модуля, конфликт `Fast` при профиле `performance` снят.

## Ожидает проверки

- Реальная реакция EC на `Long_Life` при заряде выше 60% (стоп / разряд до 60 / игнор).
- Освобождение dGPU в eco-сессии и успешность `modprobe -r` (Task 4).
- Допустимые значения `fan_mode`.
