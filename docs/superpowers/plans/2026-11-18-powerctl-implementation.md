# powerctl Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Дать ноутбуку Legion 5 Pro управляемые профили питания: автопереключение по AC/батарее (PPD + собственный слой), экран 165/60 Гц, выгрузка dGPU в eco-сессии, уведомления, опциональный порог заряда и sysfs-PM, без systemd и без TLP.

**Architecture:** Один бинарь `powerctl` (C17, libc-only, CMake+Ninja) с подкомандами и режимом `watch` (пользовательский, запускается из niri `spawn-at-startup`), плюс `powerctl-helper` (setuid root, группа `wheel`) для `modprobe`/`charge_types`/sysfs. PPD остаётся владельцем CPU-профиля и `platform_profile`; noctalia остаётся UI. Переключение профиля dGPU — по режиму сессии (eco/normal), выбираемому при логине по состоянию AC.

**Tech Stack:** C17, libc (без внешних зависимостей), CMake ≥ 3.20 + Ninja, CTest, clang-format/clang-tidy, OpenRC + elogind, niri 26.04 IPC, power-profiles-daemon 0.30 D-Bus API, noctalia IPC.

**Spec:** `docs/superpowers/specs/2026-11-18-powerctl-design.md`

## Global Constraints

- Компилятор: `gcc` 16.2.1 / `clang` 22, стандарт `-std=c17`, `-Wall -Wextra -Wpedantic -Werror`.
- Никаких сторонних библиотек: только libc и Linux UAPI.
- Стиль: clang-format LLVM база, 4 пробела, без табов, `Type* p`, `Type& ref`, открывающая скобка на той же строке, max 100 колонок, не схлопывать функции/`if`/циклы, не паковать аргументы по несколько в строку.
- Имена: типы `CamelCase`, функции и переменные `camelCase`, приватные поля структур `m_camelCase`, константы и макросы `UPPER_CASE`.
- Комментариев в коде нет. Пояснения — в `docs/`.
- Пути и значения зафиксированы замером: sysfs root `/sys`, `ADP0/online`, `BAT0/capacity`, `BAT0/status`, `BAT0/charge_types`, PCI `0000:01:00.0`, output `eDP-1`, режимы `2560x1600@165.019` и `2560x1600@60.008`, D-Bus сервис `net.hadess.PowerProfiles`, бинарь `/usr/libexec/power-profiles-daemon`.
- Тесты — только CTest, без сети и без root; привилегированные пути тестируются через `--root <tmpdir>` и `--dry-run`.
- Функции с суффиксами `WithFixture`/`WithPin`/`WithFakeClient`/`DryRunCount` — тестовые хуки, объявленные в `tests/test.h`; в продовой сборке их нет.
- Пользователь запускает `sudo`-команды сам, агент их не выполняет.
- Каждый Task 1–5 — отдельный этап с ревью пользователя перед началом следующего.

## Review Focus

1. **AC отключён во время `gpu-run`** — `watch` не должен пытаться выгрузить модули, пока жив пин или клиент на `/dev/nvidia0`; ожидаемое поведение: пропустить с явным сообщением. Тест — в Task 4.
2. **`niri msg` недоступен** (niri не запущен, нет `NIRI_SOCKET`, сессия заблокирована) — шаг дисплея пропускается, остальные шаги применяются, ложного «60 Гц на AC» не остаётся. Тест — в Task 3.
3. **`modprobe -r` вернул EBUSY** — модули остаются загруженными, статус консистентен, повторов в цикле нет. Тест — в Task 4.
4. **`charge_types` отсутствует** (нет `GBMD`/`SBMC` на этой прошивке) — `status` и `charge` деградируют до сообщения, запись не выполняется, код возврата не 1. Тест — в Task 5.
5. **Suspend/resume и рестарт PPD** — после resume состояние перечитывается и применяется заново; при недоступном PPD профиль не применяется, но остальные шаги идут. Тест — в Task 2.
6. **`powerprofilesctl set` не работает без сессии D-Bus** — попытка из `watch` не должна падать с SIGPIPE или зависать. Тест — в Task 2.

---

### Task 0: Probe & kernel module (user-run, без кода)

**Files:**
- Create: `docs/measurements.md`

**Interfaces:**
- Produces: подтверждённые пути sysfs (`BAT0/charge_types` или его отсутствие), факт освобождения dGPU при `ignore-drm-device`, поведение EC при `Long_Life` выше 60%. Task 5 и Task 4 используют эти факты в конфиге по умолчанию.

- [ ] **Step 1: Собрать и загрузить `ideapad-laptop`**

```bash
cd /usr/src/linux
scripts/config --module IDEAPAD_LAPTOP
make olddefconfig && make modules_prepare
make M=drivers/platform/x86/lenovo modules
sudo insmod drivers/platform/x86/lenovo/ideapad-laptop.ko
```

- [ ] **Step 2: Зафиксировать, что появилось**

```bash
ls /sys/bus/platform/devices/VPC2004:00/ 2>/dev/null
cat /sys/class/power_supply/BAT0/charge_types 2>/dev/null
cat /sys/bus/platform/devices/VPC2004:00/conservation_mode 2>/dev/null
cat /sys/firmware/acpi/platform_profile /sys/firmware/acpi/platform_profile_choices 2>/dev/null
powerprofilesctl list
```

Ожидаемо: `charge_types` содержит `Standard` и `Long_Life`, возможно `Fast`; `platform_profile` может отсутствовать на Intel-платформе. Если `charge_types` нет — записать это и перейти к Step 4.

- [ ] **Step 3: Калибровка порога (только если `charge_types` есть)**

```bash
echo Long_Life | sudo tee /sys/class/power_supply/BAT0/charge_types
sleep 120; cat /sys/class/power_supply/BAT0/status /sys/class/power_supply/BAT0/capacity
echo Standard | sudo tee /sys/class/power_supply/BAT0/charge_types
```

Записать: останавливает ли EC заряд при заряде выше 60%, разряжает ли до 60%, игнорирует ли.

- [ ] **Step 4: Проверить освобождение dGPU в eco-режиме**

```bash
niri msg action quit --skip-confirmation   # затем перезайти с ignore-drm-device в конфиге
pgrep -a niri; ls -l /proc/$(pgrep -x niri | head -1)/fd | grep -c nvidia
sudo modprobe -r nvidia_drm nvidia_modeset nvidia_uvm nvidia; echo "rmmod=$?"
sudo modprobe nvidia_drm && sudo modprobe nvidia_uvm; nvidia-smi --query-gpu=name --format=csv,noheader
```

Ожидаемо: `grep -c nvidia` = 0, `rmmod=0`, GPU возвращается по `modprobe`.

- [ ] **Step 5: Записать результаты в `docs/measurements.md` и закоммитить**

```bash
git add docs/measurements.md
git commit -m "docs: record power hardware measurements"
```

---

### Task 1: Каркас, sysfs/config/лог, `powerctl status`

**Files:**
- Create: `CMakeLists.txt`, `.clang-format`, `.clang-tidy`, `include/powerctl/sysfs.h`, `include/powerctl/config.h`, `include/powerctl/log.h`, `src/sysfs.c`, `src/config.c`, `src/log.c`, `src/status.c`, `src/main.c`, `tests/test.h`, `tests/test_sysfs.c`, `tests/test_config.c`

**Interfaces:**
- Produces:
  - `int sysfsReadString(const char* root, const char* relPath, char* buf, size_t bufSize)` — обрезает хвостовой `\n`, возвращает `0`/`-1`.
  - `int sysfsWriteString(const char* root, const char* relPath, const char* value)` — `0`/`-1`.
  - `bool sysfsExists(const char* root, const char* relPath)`.
  - `int configLoad(const char* path, Config* out)`; `Config` с полями `acProfile`, `batteryProfile`, `outputName`, `acMode`, `batteryMode`, `acVrr`, `batteryVrr`, `gpuEco`, `chargeTarget`, `audioPowerSave`, `usbAutosuspend`, `wifiPowerSave`, `notify`, `pollIntervalMs`.
  - `int statusPrint(const char* sysfsRoot, const Config* cfg)`.
  - Глобальные флаги CLI: `--root <dir>`, `--config <path>`, `--dry-run`, `--verbose`.

- [ ] **Step 1: Написать падающий тест парсера конфига**

```c
static void testConfigDefaults(void)
{
    Config cfg;
    ASSERT_INT_EQ(configLoad("/nonexistent/powerctl.conf", &cfg), 0);
    ASSERT_STR_EQ(cfg.acProfile, "balanced");
    ASSERT_STR_EQ(cfg.batteryProfile, "power-saver");
    ASSERT_STR_EQ(cfg.acMode, "2560x1600@165.019");
    ASSERT_STR_EQ(cfg.batteryMode, "2560x1600@60.008");
    ASSERT_INT_EQ(cfg.acVrr, 1);
    ASSERT_INT_EQ(cfg.batteryVrr, 0);
    ASSERT_INT_EQ(cfg.pollIntervalMs, 2000);
}

static void testConfigOverrides(void)
{
    Config cfg;
    ASSERT_INT_EQ(configLoad("tests/fixtures/powerctl.conf", &cfg), 0);
    ASSERT_STR_EQ(cfg.batteryProfile, "power-saver");
    ASSERT_INT_EQ(cfg.gpuEco, 1);
    ASSERT_INT_EQ(cfg.chargeTarget, 0);
}
```

- [ ] **Step 2: Прогнать тест и убедиться, что он падает**

Run: `cmake -S . -B build -G Ninja && cmake --build build && ctest --test-dir build -R config -V`
Expected: FAIL, `undefined reference to configLoad`.

- [ ] **Step 3: Реализовать `config.c` (key = value, `#` комментарии) и `sysfs.c`**

`configLoad` при отсутствии файла отдаёт значения по умолчанию из списка выше и возвращает `0`. `chargeTarget` по умолчанию `0` (лимит не применяется).

- [ ] **Step 4: Добавить `tests/test_sysfs.c` на временном каталоге**

```c
static void testSysfsReadTrimsNewline(void)
{
    char buf[32];
    ASSERT_INT_EQ(sysfsReadString("tests/fixtures/sys", "ADP0/online", buf, sizeof buf), 0);
    ASSERT_STR_EQ(buf, "1");
    ASSERT_TRUE(sysfsExists("tests/fixtures/sys", "BAT0/capacity"));
    ASSERT_FALSE(sysfsExists("tests/fixtures/sys", "BAT0/missing"));
}
```

- [ ] **Step 5: Реализовать `statusPrint` и `main.c`**

`powerctl status` печатает: источник питания, `capacity`/`status`, активный профиль PPD (`powerprofilesctl get` через `popen`), состояние `nvidia_drm` (по `/sys/module/nvidia_drm/refcnt`), содержание `BAT0/charge_types`, текущий режим niri (парсинг `niri msg outputs` по строке `Current mode:`).

- [ ] **Step 6: Прогнать все тесты и проверить на живой системе**

Run: `ctest --test-dir build -V`
Expected: PASS (2 теста).
Run: `./build/powerctl status`
Expected: строки `source: ac`, `capacity: 100`, `profile: performance`, `drm: loaded`, `charge_types: absent_or_value`, `mode: 2560x1600@165.019`.

- [ ] **Step 7: Коммит**

```bash
git add CMakeLists.txt .clang-format .clang-tidy include src tests
git commit -m "feat: add powerctl scaffold with sysfs, config and status"
```

---

### Task 2: Источник питания, профиль PPD, `watch`

**Files:**
- Create: `include/powerctl/power.h`, `src/power.c`, `src/watch.c`, `tests/fixtures/sys/ADP0/online`, `tests/fixtures/sys/BAT0/capacity`, `tests/fixtures/sys/BAT0/status`, `tests/test_power.c`
- Modify: `src/main.c`, `CMakeLists.txt`

**Interfaces:**
- Consumes: `sysfsReadString`, `Config`, `logInfo`.
- Produces:
  - `typedef enum { POWER_AC, POWER_BATTERY, POWER_UNKNOWN } PowerSource;`
  - `PowerSource powerSourceOf(const char* sysfsRoot)`.
  - `const char* powerProfileFor(const Config* cfg, PowerSource src)`.
  - `int powerApplyProfile(const Config* cfg, PowerSource src, bool dryRun)` — вызывает `powerprofilesctl set <profile>` через `posix_spawnp`, таймаут 5 с, `SIGPIPE` игнорируется.
  - `int powerWatch(const Config* cfg, const char* sysfsRoot, volatile sig_atomic_t* stopFlag)` — каждый тик сверяет желаемое состояние с фактическим (профиль PPD, режим и VRR экрана, состояние dGPU для текущего режима сессии) и применяет только расхождения; `SIGUSR1` форсирует сверку.

- [ ] **Step 1: Тест определения источника и выбора профиля**

```c
static void testPowerSourceAc(void) { ASSERT_INT_EQ(powerSourceOf("tests/fixtures/sys"), POWER_AC); }
static void testPowerSourceBattery(void) { ASSERT_INT_EQ(powerSourceOf("tests/fixtures/sys_bat"), POWER_BATTERY); }
static void testPowerSourceMissingIsUnknown(void) { ASSERT_INT_EQ(powerSourceOf("tests/fixtures/empty"), POWER_UNKNOWN); }
static void testProfileChoice(void)
{
    Config cfg = {0};
    cfg.acProfile = "balanced"; cfg.batteryProfile = "power-saver";
    ASSERT_STR_EQ(powerProfileFor(&cfg, POWER_AC), "balanced");
    ASSERT_STR_EQ(powerProfileFor(&cfg, POWER_BATTERY), "power-saver");
    ASSERT_STR_EQ(powerProfileFor(&cfg, POWER_UNKNOWN), "balanced");
}
```

- [ ] **Step 2: Прогнать, убедиться в падении**

Run: `ctest --test-dir build -R power -V`
Expected: FAIL, `undefined reference to powerSourceOf`.

- [ ] **Step 3: Реализовать `power.c` и `powerctl apply ac|battery|auto`**

`apply` в `--dry-run` печатает строки `would set profile=...`; без флага исполняет. Недоступный `powerprofilesctl` — `logWarn` и код возврата `0`, остальные шаги продолжаются.

- [ ] **Step 4: Тесты сверки желаемого и фактического состояния**

```c
static void testWatchAppliesOnTransition(void)
{
    ASSERT_INT_EQ(testWatchCountTransitions("tests/fixtures/sys_toggle", 3, 10), 1);
}

static void testReconcileFixesExternalChange(void)
{
    ASSERT_INT_EQ(testReconcileCountFixes("tests/fixtures/state_external_change"), 1);
}
```

Оба теста опираются на хуки (`testWatchCountTransitions`, `testReconcileCountFixes`), объявленные в `tests/test.h`; хуки подменяют реальные `powerApplyProfile` и `displayApply`.

- [ ] **Step 5: Реализовать `powerctl watch`: сверка каждый тик, обработка `SIGTERM`/`SIGINT`/`SIGUSR1`**

Сверка обязательна: она же восстанавливает состояние после resume (элогинд не дергает хуки) и после рестарта PPD.

- [ ] **Step 6: Тесты и живая проверка**

Run: `ctest --test-dir build -R power -V` → PASS.
Run: `./build/powerctl apply auto --dry-run` → `would set profile=balanced` (на AC).

- [ ] **Step 7: Коммит**

```bash
git add include/powerctl/power.h src/power.c src/watch.c src/main.c tests
git commit -m "feat: add ac/battery detection, ppd profile apply and watch mode"
```

---

### Task 3: Дисплей и уведомления

**Files:**
- Create: `include/powerctl/display.h`, `include/powerctl/notify.h`, `src/display.c`, `src/notify.c`, `tests/test_display.c`
- Modify: `src/power.c`, `src/main.c`, `CMakeLists.txt`

**Interfaces:**
- Consumes: `Config`, `logWarn`.
- Produces:
  - `int displayBuildModeArgv(const char* output, const char* mode, char* const argv[], size_t argvSize)` — заполняет `{"niri","msg","output",<output>,"mode",<mode>,NULL}`.
  - `int displayBuildVrrArgv(const char* output, bool enabled, char* const argv[], size_t argvSize)` — `{"niri","msg","output",<output>,"vrr","on"|"off",NULL}`.
  - `int displayApply(const Config* cfg, PowerSource src, bool dryRun)` — при отсутствии `NIRI_SOCKET` пишет `logWarn` и возвращает `0`.
  - `int notifySend(const char* summary, const char* body)` — `noctalia msg notification-show <summary> <body>`, при отсутствии `noctalia` в `PATH` — `notify-send`.

- [ ] **Step 1: Тест сборки argv**

```c
static void testModeArgv(void)
{
    char* argv[8] = {0};
    ASSERT_INT_EQ(displayBuildModeArgv("eDP-1", "2560x1600@60.008", argv, 8), 0);
    ASSERT_STR_EQ(argv[0], "niri"); ASSERT_STR_EQ(argv[1], "msg");
    ASSERT_STR_EQ(argv[2], "output"); ASSERT_STR_EQ(argv[3], "eDP-1");
    ASSERT_STR_EQ(argv[4], "mode"); ASSERT_STR_EQ(argv[5], "2560x1600@60.008");
    ASSERT_TRUE(argv[6] == NULL);
}

static void testVrrArgv(void)
{
    char* argv[8] = {0};
    ASSERT_INT_EQ(displayBuildVrrArgv("eDP-1", false, argv, 8), 0);
    ASSERT_STR_EQ(argv[5], "off");
}
```

- [ ] **Step 2: Прогнать, убедиться в падении**

Run: `ctest --test-dir build -R display -V`
Expected: FAIL.

- [ ] **Step 3: Реализовать `display.c` и `notify.c`, подключить в `powerApply`**

Порядок в `apply`: профиль → дисплей → уведомление. Ошибка дисплея не прерывает `apply`.

- [ ] **Step 4: Тест на отсутствие `NIRI_SOCKET`**

```c
static void testDisplayWithoutSocketIsNoop(void)
{
    unsetenv("NIRI_SOCKET");
    Config cfg = {0};
    cfg.outputName = "eDP-1"; cfg.batteryMode = "2560x1600@60.008";
    ASSERT_INT_EQ(displayApply(&cfg, POWER_BATTERY, true), 0);
}
```

- [ ] **Step 5: Живая проверка**

Run: `./build/powerctl apply battery` → уведомление, `niri msg outputs` показывает `2560x1600@60.008`.
Run: `./build/powerctl apply ac` → возврат на `165.019`.

- [ ] **Step 6: Коммит**

```bash
git add include/powerctl/display.h include/powerctl/notify.h src/display.c src/notify.c src/power.c tests
git commit -m "feat: add niri display mode and notification steps"
```

---

### Task 4: dGPU, helper, eco-режим niri

**Files:**
- Create: `include/powerctl/gpu.h`, `include/powerctl/helper.h`, `src/gpu.c`, `src/helper.c`, `src/helper_main.c`, `tests/test_gpu.c`, `etc/niri-eco.kdl`, `etc/niri-normal.kdl`
- Modify: `CMakeLists.txt`, `src/main.c`, `src/power.c`, `~/.config/niri/config.kdl` (строка `include`)

**Interfaces:**
- Consumes: `sysfsReadString`, `Config`.
- Produces:
  - `typedef enum { GPU_LOADED, GPU_UNLOADED, GPU_UNKNOWN } GpuState;`
  - `GpuState gpuStateOf(void)` — по наличию `/sys/module/nvidia_drm` и `refcnt`.
  - `int gpuBusyDescribe(char* buf, size_t size)` — PID и имена процессов с открытыми `/dev/nvidia0`, `/dev/nvidiactl`, `/dev/nvidia-modeset` (скан `/proc/*/fd`).
  - `int gpuUnload(bool dryRun)`, `int gpuLoad(bool dryRun)` — через `powerctl-helper`.
  - `int gpuRun(int argc, char* argv[])` — пин → `gpuLoad` → `posix_spawnp` → `waitpid` → снятие пина → `gpuUnload`.
  - `int gpuSessionModeWrite(bool eco, const char* homeDir)` — пишет `~/.config/niri/power-mode.kdl` с `debug { ignore-drm-device ... }` или пустой файл.
  - `int helperMain(int argc, char* argv[])` — только `gpu-off`, `gpu-on`, `charge-set <value>`, `pm-set <key> <value>`; проверка `getuid()` в группе `wheel` (`gid 10`).

- [ ] **Step 1: Тест состояния и порядка выгрузки**

```c
static void testGpuStateFromFixture(void)
{
    ASSERT_INT_EQ(gpuStateOfFixture("tests/fixtures/mod_loaded"), GPU_LOADED);
    ASSERT_INT_EQ(gpuStateOfFixture("tests/fixtures/mod_empty"), GPU_UNLOADED);
}

static void testUnloadOrder(void)
{
    char* argv[8] = {0};
    ASSERT_INT_EQ(gpuBuildUnloadArgv(argv, 8), 0);
    ASSERT_STR_EQ(argv[0], "powerctl-helper"); ASSERT_STR_EQ(argv[1], "gpu-off");
}

static void testRefuseWhenPinned(void)
{
    ASSERT_INT_EQ(gpuUnloadWithPin("/tmp/powerctl-test-pin", true), -1);
}
```

- [ ] **Step 2: Прогнать, убедиться в падении**

Run: `ctest --test-dir build -R gpu -V`
Expected: FAIL.

- [ ] **Step 3: Реализовать `gpu.c` (scan `/proc/*/fd` на `/dev/nvidia*`) и `helper_main.c`**

Порядок в helper: `modprobe -r nvidia_drm`, `nvidia_uvm`, `nvidia_modeset`, `nvidia` — именно так, потому что `nvidia_drm` зависит от `nvidia_modeset`, а `nvidia_uvm` и `nvidia_modeset` зависят от `nvidia`; обратный порядок даёт `FATAL: Module nvidia_modeset is in use`. Загрузка: `modprobe nvidia_drm`, затем `modprobe nvidia_uvm`. При `EBUSY` helper печатает список занятых PID и возвращает `1`.

- [ ] **Step 4: Тест отказа при занятом устройстве**

```c
static void testUnloadRefusedWithClient(void)
{
    ASSERT_INT_EQ(gpuUnloadWithFakeClient(true), -1);
}
```

- [ ] **Step 5: Реализовать режим сессии и `powerctl session eco|normal`**

`etc/niri-eco.kdl` содержит `debug { ignore-drm-device "/dev/dri/card1"` и `"/dev/dri/renderD129" }`; `etc/niri-normal.kdl` — пустой. `session eco` пишет eco-файл в `~/.config/niri/power-mode.kdl` и предупреждает, что нужен перелогин.

- [ ] **Step 6: Живая проверка в eco-сессии**

Run: `./build/powerctl session eco && echo exit=$?` → `exit=0`, перелогин.
Run: `./build/powerctl gpu status` → `unloaded`.
Run: `./build/powerctl gpu-run nvidia-smi --query-gpu=name --format=csv,noheader` → имя GPU, после выхода `gpu status` снова `unloaded`.
Run: `./build/powerctl gpu off` при запущенном CUDA-процессе → отказ с PID.

- [ ] **Step 7: Коммит**

```bash
git add include/powerctl/gpu.h include/powerctl/helper.h src/gpu.c src/helper.c src/helper_main.c tests etc
git commit -m "feat: add dgpu manager, setuid helper and eco session mode"
```

---

### Task 5: sysfs-PM, установка

Актуальный объём после решений пользователя: управление зарядом исключено (лимит не применяется, `Long_Life` не используется), `etc/powerctl.cron` не создаётся. Осталось: `pm.c`, операции `pm-set`/`usb-autosuspend` в helper, `install.sh`, `README.md`.

**Files:**
- Create: `include/powerctl/charge.h`, `include/powerctl/pm.h`, `src/charge.c`, `src/pm.c`, `tests/test_charge.c`, `etc/powerctl.conf`, `etc/powerctl.cron`, `install.sh`, `README.md`
- Modify: `src/main.c`, `CMakeLists.txt`

**Interfaces:**
- Consumes: `sysfsReadString`, `sysfsWriteString`, `Config`, `helperMain`.
- Produces:
  - `int chargeProbeTypes(char* buf, size_t size)` — читает `BAT0/charge_types`, вырезает `[...]`.
  - `int chargeSet(const char* value, bool dryRun)` — только `Standard`/`Long_Life`/`Fast`, только при наличии типа в `charge_types`.
  - `int chargeStatus(const char* sysfsRoot)`.
  - `int chargeFullFor(unsigned seconds)` и `int chargeTick(const char* stateDir)` — таймер через файл `/var/lib/powerctl/charge.expiry`.
  - `int pmApply(const Config* cfg, PowerSource src, bool dryRun)` — `snd_hda_intel/power_save`, `usbcore/autosuspend`, `iwlwifi/power_save`, `pcie_aspm/policy`.

- [ ] **Step 1: Тесты парсинга и отказа**

```c
static void testChargeProbeBrackets(void)
{
    char buf[64];
    ASSERT_INT_EQ(chargeProbeTypesFrom("tests/fixtures/charge_types.txt", buf, sizeof buf), 0);
    ASSERT_STR_EQ(buf, "Standard");
}

static void testChargeRejectsUnsupported(void)
{
    ASSERT_INT_EQ(chargeSetWithFixture("Trickle", true), -1);
    ASSERT_INT_EQ(chargeSetWithFixture("Long_Life", true), 0);
}

static void testChargeAbsentIsNotError(void)
{
    ASSERT_INT_EQ(chargeStatusWithFixture("tests/fixtures/no_charge"), 0);
}
```

- [ ] **Step 2: Прогнать, убедиться в падении**

Run: `ctest --test-dir build -R charge -V`
Expected: FAIL.

- [ ] **Step 3: Реализовать `charge.c`; по умолчанию (`chargeTarget = 0`) ничего не пишем**

`charge limit 72` выполняет софт-порог только при подтверждённой калибровке из Task 0; иначе `logWarn` и код `2`.

- [ ] **Step 4: Реализовать `pm.c` и `pm-set` в helper**

- [ ] **Step 5: Тест идемпотентности `pmApply`**

```c
static void testPmApplyDryRunListsWrites(void)
{
    Config cfg = {0};
    cfg.audioPowerSave = 1; cfg.usbAutosuspend = 2; cfg.wifiPowerSave = 1;
    ASSERT_INT_EQ(pmApplyDryRunCount(&cfg), 4);
}
```

- [ ] **Step 6: Написать `install.sh`, `etc/powerctl.conf`, `etc/powerctl.cron`, `README.md`**

`install.sh` (запускает пользователь через `doas`, `sudo` на хосте отсутствует): install бинарей в `/usr/local/bin`, `chown root:wheel /usr/local/bin/powerctl-helper`, `chmod 4750`, `/etc/powerctl.conf`, `crontab` строка `*/10 * * * * /usr/local/bin/powerctl charge tick`, `include "power-mode.kdl"` в niri конфиг, `spawn-at-startup "powerctl" "watch"`, и одноразово `powerprofilesctl configure-action --disable trickle_charge` (иначе PPD пишет `Fast`/`Trickle` в `charge_type` и включает Rapid Charge на профиле `performance`).

- [ ] **Step 7: Финальная проверка**

Run: `ctest --test-dir build -V` → все тесты PASS.
Run: `./build/powerctl status` → полный срез без ошибок.
Run: `./build/powerctl apply battery && sleep 3 && ./build/powerctl status` → `power-saver`, `60.008`, dGPU по режиму сессии.

- [ ] **Step 8: Коммит**

```bash
git add include/powerctl/charge.h include/powerctl/pm.h src/charge.c src/pm.c tests etc install.sh README.md
git commit -m "feat: add charge and pm control, install assets"
```

---

## Self-Review

- Покрытие спеки: PPD-профили (Task 2), экран 165/60 и VRR (Task 3), dGPU и eco-режим (Task 4), заряд и PM (Task 5), замеры и kernel-модуль (Task 0), `status` (Task 1).
- Типы согласованы: `PowerSource` объявлен в Task 2 и используется в Task 3 и Task 5; `GpuState` — в Task 4; `Config` — в Task 1.
- Порог заряда по умолчанию `0` (не трогаем), как решил пользователь; 72% — только явной командой после калибровки.
- Каждый Task 1–5 заканчивается сборкой, тестами и проверкой на живой системе, то есть может быть принят или отклонён отдельно.
