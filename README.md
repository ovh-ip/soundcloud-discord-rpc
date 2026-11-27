# SoundCloud Discord RPC (C++20)

Лёгкий и быстрый нативный Rich Presence на **C++20** для **Windows** и **Linux** без Python и сторонних расширений браузера.

Читает системную медиа-сессию ОС (**Windows SMTC** через WinRT / **Linux MPRIS2** через D-Bus) и красиво показывает текущий трек в Discord в режиме **«Слушает ...»** (`ActivityType::LISTENING`):

- **Живая полоска прогресса песни** с учётом перемотки, паузы и повтора трека
- **Обложка трека 500×500** напрямую из SoundCloud API (или с плеера через catbox.moe / iTunes / Deezer / uguu.se)
- **Кликабельные ссылки** на трек, артиста, обложку и кнопка **«Слушать в SoundCloud»**
- **Авто-переподключение каждые 15 секунд** — если Discord закрыли или перезагрузили, статус автоматически восстановится
- **Фильтр видео в браузере** — игнорирует TikTok, YouTube Shorts и видео-вкладки, показывая только музыку
- **Аккуратная пауза** — сохраняет обложку и название с пометкой `⏸ На паузе` и скрывает статус через 15 минут простоя

---

## Быстрая установка в 1 команду

### Windows (PowerShell)

```powershell
irm https://raw.githubusercontent.com/ovh-ip/soundcloud-discord-rpc/main/install.ps1 | iex
```

Скрипт скачает готовый `.exe` (или соберёт из исходников при отсутствии релиза), добавит в автозагрузку Windows (`shell:startup`) и сразу запустит в фоне.

Удаление:
```powershell
irm https://raw.githubusercontent.com/ovh-ip/soundcloud-discord-rpc/main/uninstall.ps1 | iex
```

### Linux (bash)

```bash
curl -fsSL https://raw.githubusercontent.com/ovh-ip/soundcloud-discord-rpc/main/install.sh | bash
```

Скрипт установит бинарник в `~/.local/bin/soundcloud-rpc` (скачает готовый релиз или соберёт из исходников с автоустановкой зависимостей) и настроит `systemd --user` сервис `soundcloud-rpc.service` (или `.desktop`-автозапуск).

Удаление:
```bash
curl -fsSL https://raw.githubusercontent.com/ovh-ip/soundcloud-discord-rpc/main/uninstall.sh | bash
```

---

## Аргументы запуска

```text
soundcloud-rpc [--hidden] [--client-id <id>] [--once]
```

- `--hidden` — скрыть окно консоли при запуске в фоне (Windows)
- `--client-id <id>` — свой Discord Application ID (по умолчанию `1536241216063152148`, также через `SC_RPC_CLIENT_ID`)
- `--once` — вывести текущую найденную сессию и уйти без подключения к Discord (для проверки)

## Ручная сборка из исходников

### Windows (MSVC + Windows SDK)

```powershell
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

### Linux (Ubuntu / Debian / Arch / Fedora)

Зависимости: `cmake`, `g++`, `pkg-config`, `libcurl`, `libdbus-1`.

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```
