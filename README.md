# Apex Native MC

just a lightweight native minecraft launcher built in C++20 and Dear ImGui. no electron, no webview bloat, just fast startup and clean management for heavy modpacks.

## what this actually is

mostly a personal tool made for myself and my friend to stop dealing with clunky launchers and annoying modpack syncing. it handles local and networked packs (currently running a ~300-mod NeoForge 1.21.1 setup without choking), tracks basic stats, and gives quick access to your instance, mods, versions, logs, and crashlogs.

also has a custom theme system (Obsidian / Industrial bases + some Showcase themes with 4K backgrounds, frosted buttons, and smooth transitions) because standard gray ImGui windows get boring fast.

## features (that i actually use)

- native C++20 / Dear ImGui UI (Win32 + DirectX 11), statically linked CRT (`/MT`) so it runs on clean Windows 10/11 without needing VC++ Redist installed
- DX11 hardware to WARP software fallback, COM/WIC init, dynamic DPI, and safe `%SystemRoot%\Fonts` lookup
- built-in rotating launcher logs (`logs/apex_launcher.log`, last 5 runs) + crash stacktrace dumps and an "open launcher log" button in settings so debugging is just sending one file
- full **RU / EN localization** persisted across the installer, onboarding, launcher, settings, and uninstaller
- **zero-copy easy share mode** (built-in HTTP server): share a modpack directly from the instance folder (only writes `manifest.json`, no copying gigabytes of mods), auto-detects Tailscale / Radmin / ZeroTier / LAN, private-profile firewall rule helper, strict folder whitelist so saves and personal files stay private, plus pack version + `+0.0.1` bump right in the easy tab
- full Advanced export mode kept intact if you want manual folder/server exports (`start.sh`)
- **quick offline launch button** for networked packs plus shorter manifest timeouts so you dont wait forever when the host pc is off
- keep-alive HTTP/2 asset downloader with retries and second-pass recovery for large packs, plus NeoForge install completeness checks
- optional **Offline-LAN mode** (auto-installs LAN Server Properties on NeoForge 1.21.1 so friends dont hit `Invalid session` on Open to LAN)
- optional **custom player UUID** (and one-click UUID import from TLauncher / Prism profiles) + warnings before importing heavy `ZGC + AlwaysPreTouch` JVM flags
- quick access to instance folder, `mods/`, `versions/`, `latest.log`, and crashlogs
- RAM preset buttons + automatic Java runtime setup (detects Mojang/Adoptium/system JDKs, skips stripped JREs, auto-downloads Eclipse Temurin JRE 8/17/21 if missing)
- JVM code-heap guard + crash analyzer with clickable toast notifications
- import support from TLauncher / Prism Launcher (modpacks, nicknames, UUIDs, JVM args, optional personal settings)
- strict sync protection so personal files (`options.txt`, `servers.dat`, `shaderpacks/`, `journeymap/`, `xaero/`, etc.) never overwrite your friends settings or end up in network manifests
- native single-file Windows installer + built-in uninstaller (`ApexNativeMC_Setup_0.9.5.exe`)
- optional Discord Rich Presence (local private config, obfuscated in release builds)

## download / install

grab the latest `ApexNativeMC_Setup_0.9.5.exe` from the [Releases](../../releases) page. no extra runtimes needed. your instances and caches live in their own folder, completely separate from `%APPDATA%\.minecraft`.

note on `0.9.4`: no prebuilt exe for it, turned out to be an unstable mvp with possible memory leaks so i skipped releasing it. source is still in the repo if you want to compile it.

## building

requires windows + Visual Studio 2022+ (MSVC C++20) with CMake and Ninja.

```bat
build.bat Release
```

outputs go into `build/`:
- `ApexNativeMC.exe` (portable launcher)
- `ApexPublisher.exe` (tiny Win32 helper for generating `update_manifest.json`)
- `ApexNativeMC_Setup_0.9.5.exe` (single-file Windows installer with uninstaller)
- `launcher_tests.exe` (core and edge-case unit tests)

discord rpc config is intentionally kept out of git (`src/DiscordConfig.h` is ignored). if you want your own rpc, copy `src/DiscordConfig.example.h` to `src/DiscordConfig.h` and drop in your app id before building.

## my role & how this was made

tbh this isnt some grand open-source project im super proud of or trying to reinvent the wheel with. its mostly a practical tool built to solve my own annoyance.

- **my role:** architecture, feature design, UI/UX direction, testing, bug hunting, and fixing whatever broke or felt annoying to use.
- **code:** ai coded, but not vibecode, no worries. built alongside AI coding assistants to speed things up, i designed how the modules and features should work, directed the fixes, and tweaked the behavior until it actually felt good to use.

if youre looking for a fully hand-crafted enterprise codebase, this aint it. if you just want a fast native launcher that works for heavy packs, feel free to check it out.

## status

early pre-release (`0.9.5`). things might still break or look rough around the edges depending on your setup, so expect occasional updates and fixes. if something breaks, grab `logs/apex_launcher.log` from Settings and send it over.
