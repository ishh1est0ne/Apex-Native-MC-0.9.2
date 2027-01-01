# Apex Native MC - План правок для `0.9.5`

## 1. Zero-copy раздача в простом режиме (без копирования модов)
- [ ] **Раздавать сборку напрямую из папки инстанса**, не дублируя `mods/`, `config/` и `resourcepacks/` (~1-1.5 ГБ) в `shared_packs/<id>/`.
- [ ] Генерировать только `manifest.json` (~200 КБ) в служебную папку `shared_manifests/<id>/` с SHA-256 и размерами файлов.
- [ ] В `PackShareServer` жёстко ограничить доступ:
  - отдавать только `manifest.json` и файлы из разрешённого списка `tracked_dirs` (`mods/`, `config/`, `resourcepacks/`);
  - проверять `sync::IsProtectedPath()` для каждого запроса, чтобы `saves/`, `logs/`, `options.txt`, `shaderpacks/` и `_apex_offline_lan.jar` никогда не могли утечь по сети.
- [ ] Автоматически чистить старую папку `shared_packs/<id>/` от `0.9.4` при обновлении/запуске раздачи.
- [ ] Правило брандмауэра вешать только на `profile=private` (домашняя сеть + Tailscale/Radmin, без публичного Wi-Fi).

## 2. Поле версии сборки в простом режиме экспорта
- [ ] Добавить поле **«Версия пакета»** (например, `1.0.0` -> `1.0.1`) прямо во вкладку **«Простой (раздать другу)»** в `RenderModalExportPack` + быструю кнопку `+0.0.1`.
- [ ] Писать указанную версию в `manifest.json` и сохранять последнюю выложенную версию в `inst->packVersion`, чтобы у друзей сразу обновлялся бейдж версии после синхронизации.

## 3. Быстрый оффлайн-запуск сетевых сборок (без ожидания таймаута)
- [ ] Добавить явную кнопку **«Оффлайн» / «Offline»** для сетевых сборок, у которых уже скачаны локальные моды (рядом с кнопкой «Играть» на нижней панели), вызывающую `TriggerLaunchSelected(true)` напрямую без проверки `manifest.json`.
- [ ] Сократить таймаут и число ретраев при проверке `FetchManifest` на старте (`4s`, `2` попытки), чтобы даже обычный клик по **«Играть»** при выключенном сервере быстро предлагал оффлайн-запуск.

## 4. Полноценное логирование и диагностика крашей
- [ ] Потокобезопасный логгер `src/core/Logger.{h,cpp}` с ротацией последних 5 запусков: `%LOCALAPPDATA%\ApexNativeMC\logs\apex_launcher.log` (и `%TEMP%\apex_setup.log` для установщика).
- [ ] Автошапка при запуске: версия, реальная ОС (`RtlGetVersion` -> `Windows 11` при build >= 22000), CPU, RAM, GPU и режим (`Hardware`/`WARP`), DPI, CRT (`static /MT`), без утечки паролей/токенов.
- [ ] Подробные записи с таймстампами в `HttpClient`, `SyncManager`, `MojangInstaller`, `PackShareServer`, `GameLauncher`, `main.cpp` и `SetupMain.cpp`.
- [ ] Краш-дамп (`ApexCrashFilter` + `std::set_terminate` с `CaptureStackBackTrace`) в `apex_launcher.log` и `launcher_crash.log`.
- [ ] Кнопка **«Открыть лог лаунчера»** в **Настройки -> Основные**.

## 5. Автономность и совместимость на чистых ПК
- [ ] Статическая линковка CRT (`/MT`) для всех таргетов - 0 зависимостей от `VCRUNTIME140*` / `MSVCP140*`.
- [ ] `CoInitializeEx` перед WIC/COM, динамический `SetProcessDpiAwarenessContext` с фоллбэком на `SetProcessDPIAware()`.
- [ ] Универсальный фоллбэк DX11 `HARDWARE -> WARP` при любом `FAILED(hr)` + понятный `MessageBoxW`, если DX11 недоступен.
- [ ] Поиск шрифтов через `GetWindowsDirectoryW()` (`segoeui.ttf -> arial.ttf -> tahoma.ttf`, `CascadiaMono.ttf -> consola.ttf`).
- [ ] Фоллбэк PowerShell `Expand-Archive` при распаковке natives, если `tar.exe` не сработал.

## 6. Тесты эдж-кейсов и Windows Sandbox
- [ ] Бинарный аудит `dumpbin /DEPENDENTS` на все `.exe`.
- [ ] Тесты: кириллица/пробелы/апострофы в путях и сборках, zero-copy whitelist + `403`, битые JSON (пустой/мусор/BOM), ротация логов, быстрый таймаут `FetchManifest`, длинный classpath.
- [ ] Прогон установщика и лаунчера в изолированном профиле с кириллицей и пустым `PATH`.
- [ ] Готовый конфиг `build\test_sandbox.wsb` для проверки в Windows Sandbox после перезагрузки.
