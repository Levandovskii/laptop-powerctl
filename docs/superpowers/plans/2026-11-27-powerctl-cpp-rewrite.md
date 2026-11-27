# powerctl v2 — переезд на C++23 и новый CLI

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Перенести работающий `powerctl` с C17 на C++23, заменить самодельные тесты на Catch2 v3 и привести CLI к одной грамматике «существительное + глагол» с машинным выводом, кодами возврата и защитой от дублирующихся демонов.

**Architecture:** Те же модули и та же семантика, но с типами: `std::expected` вместо кодов `-1/0`, `std::string`/`std::filesystem` вместо буферов, RAII вместо ручных `fclose`, `std::print` вместо `fprintf`. Разбор CLI — таблица команд, а не цепочка `strcmp`. Демон получает `flock` и `watch reload` вместо `killall`.

**Tech Stack:** g++ 16, `-std=c++23`, CMake 3.25 + Ninja, Catch2 v3 (`dev-cpp/catch`, 3.16.1) + `catch_discover_tests`, CTest.

**Spec:** `docs/superpowers/specs/2026-11-18-powerctl-design.md` (замеры железа в `docs/measurements.md`)

## Global Constraints

- Компилятор только `g++` 16 (`clang++` 23 с libc++ не имеет `<print>`); `-std=c++23`.
- Флаги: `-Wall -Wextra -Wpedantic -Werror`; helper дополнительно `-fno-exceptions -fno-rtti`.
- Никаких сторонних рантайм-зависимостей: только libstdc++. Catch2 — dev-only.
- Стиль: clang-format LLVM, 4 пробела, `Type* p`, `Type& r`, скобка на той же строке, 100 колонок, без схлопывания функций/`if`/циклов, без пачки аргументов в строке.
- Имена: типы `CamelCase`, функции и переменные `camelCase`, приватные поля `m_camelCase`, константы `UPPER_CASE`, `enum class` значения — `CamelCase`.
- Комментариев в коде нет; пояснения только в `docs/`.
- Ошибки: `std::expected<T, Error>` в API, `[[nodiscard]]`; исключения ловятся только в `main`.
- Поведение, зафиксированное в v1, не меняется: политика применяется на смене источника, ручной профиль держится до смены источника, backoff 15 тиков после неудачи, `nvidia-smi` не вызывается нигде, eco требует перелогина.
- Пользователь ставит пакеты и выполняет `doas` сам.

## Зафиксированная поверхность CLI

```
powerctl status [--json]
powerctl watch [--once] [--verbose]
powerctl watch reload
powerctl policy apply [--source auto|ac|battery] [--dry-run]
powerctl policy show [--json]
powerctl display get [--json]
powerctl display set [--refresh <hz>] [--vrr on|off] [--dry-run]
powerctl gpu status [--json]
powerctl gpu on|off [--dry-run]
powerctl gpu run <command> [args...]
powerctl gpu pin on|off
powerctl session get [--json]
powerctl session set <eco|normal|auto>
powerctl config show [--json]
powerctl config path
powerctl config validate
powerctl version
powerctl completion <zsh|bash>
powerctl help [command]
```

Правила поверхности: `--json` только у read-команд; `--dry-run` у всех мутирующих; коды возврата `0` успех, `1` ошибка выполнения, `2` ошибка использования, `3` отказ по предусловию (dGPU busy/pinned, нет `NIRI_SOCKET`, второй `watch`); алиас `gpu-run` = `gpu run`; справка на каждой команде, ошибка использования печатает только строку `usage` своей команды.

## Review Focus

1. **Ручной профиль против политики** — смена профиля из GUI на батарее должна оставаться; переход AC→battery возвращает политику. Тест в Task 2.
2. **Второй `watch`** — запуск копии при живом демоне обязан завершиться кодом 3 и никого не тронуть; `watch reload` не должен создавать второй процесс. Тест в Task 2.
3. **`--json` стабильность** — имена полей и типы фиксированы, экранирование кавычек/переводов строк, пустой `--json` при ошибке не печатается (ошибка идёт в stderr). Тест в Task 1.
4. **Ошибка профиля не теряется** — `applyPolicy` обязан вернуть `expected` с ошибкой, а `watch` — включить backoff; молчаливый `void` запрещён типом. Тест в Task 2.
5. **Helper под setuid** — только фиксированные операции, без STL-контейнеров и исключений, окружение очищено (`LD_*`, `MODPROBE_OPTIONS`), `PATH` не используется для `modprobe`. Тест в Task 4.
6. **Отсутствие железа** — нет `ideapad_laptop` (нет `usb_charging`), нет `iwlwifi`, нет niri: `status` и `apply` деградируют, а не падают. Тест в Task 1 и Task 3.

---

### Task 1: Каркас C++23, конфиг со слоями, sysfs/exec, `status --json`

**Files:**
- Create: `CMakeLists.txt` (переписать), `include/powerctl/{error.hpp,config.hpp,sysfs.hpp,exec.hpp,log.hpp,json.hpp,status.hpp}`, `src/{error,config,sysfs,exec,log,json,status,main}.cpp`, `tests/{test_config,test_sysfs,test_json,test_exec}.cpp`
- Delete: `src/*.c`, `include/powerctl/*.h`, `tests/*.c`, `tests/test.h`

**Interfaces:**
- `enum class Error { NotFound, Io, Truncated, Usage, Busy, Unsupported, Spawn };`
- `std::string_view describe(Error);`
- `struct Config { std::string acProfile{"balanced"}; std::string batteryProfile{"power-saver"}; std::string outputName{"eDP-1"}; std::string acMode{"2560x1600@165.019"}; std::string batteryMode{"2560x1600@60.008"}; bool acVrr{true}; bool batteryVrr{false}; bool gpuEco{true}; int chargeTarget{0}; bool audioPowerSave{true}; bool wifiPowerSave{false}; bool usbAutosuspend{false}; bool notify{true}; int pollIntervalMs{2000}; std::map<std::string, std::string> origins; };`
- `std::expected<Config, Error> loadConfig(const std::vector<std::filesystem::path>& layers);`
- `std::expected<std::string, Error> readSysfs(const std::filesystem::path& root, std::string_view rel);`
- `std::expected<void, Error> writeSysfs(const std::filesystem::path& root, std::string_view rel, std::string_view value);`
- `bool sysfsExists(const std::filesystem::path& root, std::string_view rel);`
- `int runCommand(std::span<const std::string> args, std::chrono::milliseconds timeout);`
- `int runCommandInherit(std::span<const std::string> args, std::chrono::milliseconds timeout);`
- `std::expected<std::string, Error> captureLine(std::string_view shellCommand);`
- `std::string jsonEscape(std::string_view);`
- `std::expected<void, Error> printStatus(const Config&, std::filesystem::path sysfsRoot, bool json);`
- CLI: `status`, `version`, `help`.

- [ ] **Step 1: Поставить Catch2 и переписать CMakeLists**

```bash
doas emerge -a dev-cpp/catch
```

`CMakeLists.txt`: `CXX_STANDARD 23`, `find_package(Catch2 3 REQUIRED)`, `include(Catch)`, `catch_discover_tests(...)`, два исполняемых файла (`powerctl`, `powerctl-helper`), отдельный флаг `-fno-exceptions -fno-rtti` для helper.

- [ ] **Step 2: Написать падающие тесты конфига и JSON**

```cpp
TEST_CASE("config defaults") {
    Config cfg = loadConfig({"/nonexistent"}).value();
    REQUIRE(cfg.acProfile == "balanced");
    REQUIRE(cfg.batteryMode == "2560x1600@60.008");
    REQUIRE(cfg.pollIntervalMs == 2000);
}

TEST_CASE("user layer overrides system layer") {
    Config cfg = loadConfig({"tests/fixtures/system.conf", "tests/fixtures/user.conf"}).value();
    REQUIRE(cfg.batteryProfile == "power-saver");
    REQUIRE(cfg.pollIntervalMs == 1500);
    REQUIRE(cfg.origins.at("POLL_INTERVAL_MS") == "user");
}

TEST_CASE("json escape") {
    REQUIRE(jsonEscape("a\"b\n") == "a\\\"b\\n");
    REQUIRE(jsonEscape("plain") == "plain");
}
```

- [ ] **Step 3: Запустить и увидеть падение**

Run: `cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug && cmake --build build && ctest --test-dir build --output-on-failure`
Expected: FAIL, `undefined reference`/`no member named 'loadConfig'`.

- [ ] **Step 4: Реализовать `error`, `config`, `sysfs`, `exec`, `log`, `json`**

Чтение sysfs — `std::ifstream` в `std::string`, обрезка хвостовых `\n\r `; отсутствие файла → `Error::NotFound`; путь собирается через `std::filesystem::path`. Слои конфига читаются в порядке системный → пользовательский, побеждает последний; `origins` заполняется ключом и меткой слоя. `runCommand` — `posix_spawnp` + ожидание с таймаутом, `SIGTERM` → 500 мс → `SIGKILL`.

- [ ] **Step 5: Реализовать `status` и `--json`**

Человеческий вывод сохраняет текущие строки (`source:`, `capacity:`, `profile:`, `drm:`, `charge_types:`, `mode:`). JSON — один объект:

```json
{"source":"battery","capacity":32,"state":"Discharging","profile":"power-saver","gpu":"unloaded","charge_types":"Fast [Standard] Long_Life","mode":"2560x1600@60.008","refresh_hz":60.008}
```

При `--json` любая ошибка идёт в stderr с кодом 1, stdout остаётся пустым.

- [ ] **Step 6: Проверить**

Run: `ctest --test-dir build --output-on-failure` → PASS.
Run: `./build/powerctl status` и `./build/powerctl status --json | jq -e .source` → значения совпадают.
Run: `./build/powerctl --json status > /dev/null; echo "rc=$?"` → `rc=2` (флаг не у команды).

- [ ] **Step 7: Коммит**

```bash
git add CMakeLists.txt include src tests
git commit -m "refactor: port core to c++23 with catch2"
```

---

### Task 2: `policy apply`, `watch` с lock и reload

**Files:**
- Create: `include/powerctl/{power.hpp,watch.hpp}`, `src/{power,watch}.cpp`, `tests/{test_power,test_watch}.cpp`
- Modify: `src/main.cpp`

**Interfaces:**
- `enum class PowerSource { Ac, Battery, Unknown };`
- `PowerSource powerSourceOf(const std::filesystem::path& sysfsRoot);`
- `std::string_view profileFor(const Config&, PowerSource);`
- `std::expected<void, Error> applyPolicy(const Config&, PowerSource, bool dryRun);`
- `std::expected<void, Error> applyProfile(const Config&, PowerSource, bool dryRun);`
- `struct WatchIo { std::function<PowerSource()> readSource; std::function<std::expected<std::string, Error>()> readProfile; std::function<std::expected<void, Error>(PowerSource)> apply; std::function<void(std::chrono::milliseconds)> sleep; };`
- `std::expected<void, Error> watchRun(const Config&, WatchIo&, int maxTicks);`
- `std::expected<void, Error> watchAcquireLock(const std::filesystem::path&);`
- `std::expected<void, Error> watchReload(const std::filesystem::path& lockPath);`

- [ ] **Step 1: Тесты перехода, ручного выбора и backoff**

```cpp
TEST_CASE("policy is applied on transition") {
    FakeIo io({Ac, Ac, Battery, Battery, Ac});
    Config cfg = defaults();
    REQUIRE(watchRun(cfg, io, 5).has_value());
    REQUIRE(io.applyCount == 3);
}

TEST_CASE("manual profile survives until the source changes") {
    FakeIo io({Ac, Ac, Ac}, "performance");
    REQUIRE(watchRun(defaults(), io, 3).has_value());
    REQUIRE(io.applyCount == 1);
    REQUIRE(io.current == "performance");
}

TEST_CASE("failed apply backs off") {
    FakeIo io(31, "power-saver");
    io.failApply = true;
    REQUIRE(watchRun(defaults(), io, 31).has_value());
    REQUIRE(io.applyCount == 3);
}

TEST_CASE("second instance is refused") {
    auto dir = std::filesystem::temp_directory_path() / "powerctl-lock-test";
    std::filesystem::create_directories(dir);
    REQUIRE(watchAcquireLock(dir / "watch.lock").has_value());
    REQUIRE(watchAcquireLock(dir / "watch.lock") == std::unexpected(Error::Busy));
}
```

- [ ] **Step 2: Прогнать, увидеть падение**

Run: `ctest --test-dir build -R "policy|manual|backs off|second instance" --output-on-failure` → FAIL.

- [ ] **Step 3: Реализовать `power.cpp` и `watch.cpp`**

`flock(LOCK_EX|LOCK_NB)` на `$XDG_RUNTIME_DIR/powerctl-watch.lock`; pid пишется в файл, `watch reload` читает pid и шлёт `SIGUSR1` (демон форсирует сверку). `watch --once` делает один тик. Демон не пишет в stdout, `--verbose` — в stderr.

- [ ] **Step 4: Подключить в `main.cpp`**

`policy apply` и `policy show` (JSON — из Task 1), `watch`, `watch reload`, `watch --once`. Ошибка `Error::Busy` → код 3.

- [ ] **Step 5: Проверить вживую**

Run: `./build/powerctl policy apply --source battery --dry-run` → 5-6 строк `would`.
Run: `./build/powerctl watch --once --verbose` → тик, `rc=0`.
Run: дважды `./build/powerctl watch &`, второй → `rc=3`, в stderr «another watch is running».

- [ ] **Step 6: Коммит**

```bash
git add include src tests
git commit -m "refactor: port policy and watch with single-instance lock"
```

---

### Task 3: `display`, `session`, уведомления

**Files:**
- Create: `include/powerctl/{display.hpp,notify.hpp,session.hpp}`, `src/{display,notify,session}.cpp`, `tests/{test_display,test_session}.cpp`
- Modify: `src/power.cpp`, `src/main.cpp`

**Interfaces:**
- `std::vector<std::string> modeArgs(const Config&, PowerSource);`
- `std::vector<std::string> vrrArgs(const Config&, PowerSource);`
- `std::expected<void, Error> applyDisplay(const Config&, PowerSource, bool dryRun);`
- `std::expected<void, Error> notifySend(std::string_view summary, std::string_view body);`
- `std::expected<void, Error> sessionWrite(const std::filesystem::path& include, bool eco);`
- `bool sessionIsEco(const std::filesystem::path& include);`

- [ ] **Step 1: Тесты argv и содержимого include**

```cpp
TEST_CASE("mode args for battery") {
    auto args = modeArgs(defaults(), PowerSource::Battery);
    REQUIRE(args == std::vector<std::string>{"niri", "msg", "output", "eDP-1", "mode",
                                             "2560x1600@60.008"});
}

TEST_CASE("eco include") {
    REQUIRE(sessionContent(true) ==
            "debug {\n    ignore-drm-device \"/dev/dri/card1\"\n"
            "    ignore-drm-device \"/dev/dri/renderD129\"\n}\n");
    REQUIRE(sessionContent(false).empty());
}
```

- [ ] **Step 2: Прогнать, увидеть падение**

Run: `ctest --test-dir build -R "mode args|eco include" --output-on-failure` → FAIL.

- [ ] **Step 3: Реализовать; без `NIRI_SOCKET` — `Error::Unsupported`, `policy apply` продолжает остальные шаги и печатает warn**

- [ ] **Step 4: Проверить**

Run: `./build/powerctl display get` → текущий режим.
Run: `./build/powerctl display set --refresh 60 --dry-run` → `would run: niri msg output eDP-1 mode …`.
Run: `./build/powerctl session set eco && niri validate -c ~/.config/niri/power-mode.kdl`.

- [ ] **Step 5: Коммит**

```bash
git add include src tests
git commit -m "refactor: port display, session and notifications"
```

---

### Task 4: `gpu`, helper, `pm`

**Files:**
- Create: `include/powerctl/{gpu.hpp,helper.hpp,pm.hpp}`, `src/{gpu,helper,helper_main,pm}.cpp`, `tests/{test_gpu,test_pm,test_helper}.cpp`
- Modify: `src/power.cpp`, `CMakeLists.txt`

**Interfaces:**
- `enum class GpuState { Loaded, Unloaded, Unknown };`
- `struct GpuPaths { std::filesystem::path sysfsRoot; std::filesystem::path procRoot; std::filesystem::path pinPath; std::filesystem::path helperPath; };`
- `GpuState gpuStateOf(const GpuPaths&);`
- `std::expected<std::vector<pid_t>, Error> gpuBusyPids(const GpuPaths&);`
- `std::expected<void, Error> gpuUnload(const GpuPaths&, bool dryRun);`
- `std::expected<void, Error> gpuLoad(const GpuPaths&, bool dryRun);`
- `std::expected<int, Error> gpuRun(const GpuPaths&, std::span<const std::string> command);`
- `std::vector<std::string> unloadOrder();` → `{"nvidia_drm","nvidia_uvm","nvidia_modeset","nvidia"}`
- `bool pmValueAllowed(std::string_view key, std::string_view value);`
- `std::optional<std::string> pmValueFor(std::string_view key, const Config&, PowerSource);`

- [ ] **Step 1: Тесты**

```cpp
TEST_CASE("unload order respects dependencies") {
    REQUIRE(unloadOrder() == std::vector<std::string>{"nvidia_drm", "nvidia_uvm",
                                                      "nvidia_modeset", "nvidia"});
}

TEST_CASE("unload refused while pinned") { /* pin-файл с живым pid → Error::Busy */ }

TEST_CASE("gpu-run restores eco state") { /* фейковый helper-скрипт создаёт/удаляет
    $SYSDIR/module/nvidia_drm; после запуска state == Unloaded и пин снят */ }

TEST_CASE("pm values") {
    REQUIRE(pmValueFor("audio_power_save", defaults(), PowerSource::Battery) == "1");
    REQUIRE_FALSE(pmValueAllowed("wifi_power_save", "y"));
}
```

- [ ] **Step 2: Прогнать, увидеть падение** → FAIL.

- [ ] **Step 3: Реализовать gpu/pm/helper**

Helper: `-fno-exceptions -fno-rtti`, `getgroups` против `wheel`, очистка `LD_*` и `MODPROBE_OPTIONS`, абсолютный `/sbin/modprobe`, операции `gpu-off`, `gpu-on`, `pm-set`, `usb-autosuspend`. `pmApply` пропускает отсутствующие в sysfs ключи.

- [ ] **Step 4: Проверить**

Run: `./build/powerctl gpu status` → `state/pinned/busy`.
Run: `./build/powerctl gpu run nvidia-smi --query-gpu=name --format=csv,noheader` в eco → имя GPU, затем `gpu status` снова `unloaded`.
Run: `./build/powerctl gpu off` в normal-сессии → код 3 и список pid.

- [ ] **Step 5: Коммит**

```bash
git add include src tests CMakeLists.txt
git commit -m "refactor: port gpu, helper and pm"
```

---

### Task 5: `config`, `version`, `completion`, man v2, install

**Files:**
- Create: `src/version.cpp`, `src/completion.cpp`, `man/powerctl.1` (переписать), `tests/test_cli.cpp`
- Modify: `install.sh`, `README.md`, `etc/powerctl.conf`

**Interfaces:**
- `void printVersion(std::FILE*);`
- `std::string completionZsh();` `std::string completionBash();`
- `std::expected<void, Error> printConfig(const Config&, bool json);`
- `std::filesystem::path configPath();`

- [ ] **Step 1: Тесты CLI-поверхности**

```cpp
TEST_CASE("unknown command exits 2") { REQUIRE(runCli({"powerctl", "stauts"}) == 2); }
TEST_CASE("help exits 0") { REQUIRE(runCli({"powerctl", "help", "gpu"}) == 0); }
TEST_CASE("version prints semver") { /* "powerctl 2.0.0" */ }
TEST_CASE("completion zsh mentions every command") { /* все имена из help присутствуют */ }
```

- [ ] **Step 2: Прогнать → FAIL.**

- [ ] **Step 3: Реализовать `help <cmd>`, `config show|path|validate`, `version`, `completion`**

`config show` печатает `KEY = VALUE  [origin]` и в `--json` — объект `{"key":{"value":...,"origin":"user"}}`. `config validate` возвращает 2 при неизвестном ключе.

- [ ] **Step 4: Обновить man, README, install.sh**

В man: грамматика v2, коды `0/1/2/3`, JSON-схемы read-команд, `watch reload`, `config` с источниками значений. `install.sh` ставит `powerctl`, `powerctl-helper`, man, `/etc/powerctl.conf`; добавляет `include` и `spawn-at-startup`; после установки печатает `powerctl watch reload` вместо `killall`.

- [ ] **Step 5: Проверить целиком**

Run: `ctest --test-dir build` → все тесты.
Run: `./build/powerctl help gpu` → справка только по gpu.
Run: `./build/powerctl config show --json | jq -e '.POLL_INTERVAL_MS.origin'`.
Run: `./build/powerctl status | cat`, `./build/powerctl status > /dev/null` → ничего лишнего в stdout.

- [ ] **Step 6: Коммит**

```bash
git add -A
git commit -m "feat: c++23 cli surface, man page and install"
```

---

## Self-Review

- Решения зафиксированы: C++23, Catch2 v3, `--json` на read-командах, поэтапный переезд, `expected` + граница, helper на C++ без исключений, коды `0/1/2/3`, lock + reload, `/etc` + XDG-оверрайд, `gpu` с алиасом, английские строки.
- Профиль отдельной командой не делаем (решение пользователя) — меняется через GUI, `powerprofilesctl` или `policy apply`.
- Все шесть пунктов Review Focus имеют тест в конкретной задаче.
- Каждая задача оставляет собираемый бинарь и зелёные тесты; старый C-код удаляется в Task 1, чтобы не поддерживать две реализации.
