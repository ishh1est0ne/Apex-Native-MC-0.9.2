# Apex Native MC

just a lightweight native minecraft launcher built in C++20 and Dear ImGui. no electron, no webview bloat, just fast startup and clean management for heavy modpacks.

## what this actually is

mostly a personal tool made for myself and my friend to stop dealing with clunky launchers and annoying modpack syncing. it handles local and networked packs (currently running a ~300-mod NeoForge 1.21.1 setup without choking), tracks basic stats, and gives quick access to your instance, mods, versions, logs, and crashlogs.

also has a custom theme system (Obsidian / Industrial bases + some Showcase themes with 4K backgrounds, frosted buttons, and smooth transitions) because standard gray ImGui windows get boring fast.

## features (that i actually use)

- native C++20 / Dear ImGui UI (Win32 + DirectX 11) — fast and low overhead
- full **RU / EN localization** — persisted across the installer, onboarding, launcher, settings, and uninstaller
- local & networked modpack instances + SHA-256 delta syncing (`manifest.json`)
- **easy share mode (built-in HTTP server)** — share your modpack to friends with one click (auto-detects Tailscale / Radmin / ZeroTier / LAN, opens firewall port on demand, serves files without Python or Node.js) + keeps the full Advanced export mode
- smarter network URL handling (paste just a friend's IP or `ip:port` and the launcher handles the rest), plus an offline launch fallback if the host PC is unreachable
- keep-alive HTTP/2 asset downloader with exponential backoff and second-pass retry for large modpacks, plus automatic NeoForge install completeness checks
- optional **Offline-LAN mode** (auto-installs LAN Server Properties on NeoForge 1.21.1 so friends don't hit `Invalid session` on Open to LAN)
- optional **custom player UUID** (and one-click UUID import from TLauncher / Prism profiles) + warnings before importing heavy `ZGC + AlwaysPreTouch` JVM flags
- built-in step-by-step guide inside the app for sharing & joining network packs (works great over Tailscale or LAN)
- quick access to instance folder, `mods/`, `versions/`, `latest.log`, and crashlogs
- RAM preset buttons + **automatic Java runtime setup** (detects Mojang/Adoptium/system JDKs, avoids stripped JREs, and auto-downloads official Eclipse Temurin JRE 8/17/21 if missing)
- JVM code-heap conflict auto-guard + crash cause analyzer with clickable toast notifications (OOM, wrong Java/JVM flags, duplicate mods, Mixin conflicts, GPU crashes)
- launch tracking, session history chart, and rotating world stats / fun facts
- import support from TLauncher / Prism Launcher (modpacks, nicknames, UUIDs, JVM args, and optional personal settings like `options.txt`, servers, shaders, waypoints)
- strict sync protection so personal settings (`options.txt`, `servers.dat`, `shaderpacks/`, `journeymap/`, `xaero/`, `config/sodium-options.json`, `config/iris.properties`, etc.) never overwrite your friends' settings or get included in network manifests
- custom themes (Base & Showcase tiers with frosted button backing on busy backgrounds)
- native single-file Windows installer + built-in uninstaller (`ApexNativeMC_Setup_0.9.4.exe`)
- optional Discord Rich Presence (local private config, obfuscated in release builds)

## download / install

grab the latest `ApexNativeMC_Setup_0.9.4.exe` from the [Releases](../../releases) page. it's a single native Windows installer that sets up shortcuts, optional uninstall entry, and bundles everything needed to run.

your instances and caches live in their own folder, completely separate from `%APPDATA%\.minecraft`.

## building

requires windows + Visual Studio 2022+ (MSVC C++20) with CMake and Ninja.

```bat
build.bat Release
```

outputs go into `build/`:
- `ApexNativeMC.exe` — portable launcher
- `ApexPublisher.exe` — tiny Win32 helper for generating `update_manifest.json`
- `ApexNativeMC_Setup_0.9.4.exe` — single-file Windows installer (with uninstaller)
- `launcher_tests.exe` — core unit tests

discord rpc config is intentionally kept out of git (`src/DiscordConfig.h` is ignored). if you want your own rpc, copy `src/DiscordConfig.example.h` to `src/DiscordConfig.h` and drop in your app id before building.

## my role & how this was made

tbh this isnt some grand open-source project im super proud of or trying to reinvent the wheel with. its mostly a practical tool built to solve my own annoyance.

- **my role:** architecture, feature design, UI/UX direction, testing, bug hunting, and fixing whatever broke or felt annoying to use.
- **code:** ai coded, but not vibecode, no worries. built alongside AI coding assistants to speed things up — i designed how the modules and features should work, directed the fixes, and tweaked the behavior until it actually felt good to use.

if youre looking for a fully hand-crafted enterprise codebase, this aint it. if you just want a fast native launcher that works for heavy packs, feel free to check it out.

## status

early pre-release (`0.9.4`). things might still break or look rough around the edges depending on your setup, so expect occasional updates and fixes.
