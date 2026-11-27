#!/usr/bin/env bash
set -euo pipefail

if command -v systemctl >/dev/null 2>&1; then
    systemctl --user disable --now soundcloud-rpc.service >/dev/null 2>&1 || true
fi
pkill -x soundcloud-rpc >/dev/null 2>&1 || true

rm -f "${HOME}/.config/systemd/user/soundcloud-rpc.service"
rm -f "${HOME}/.config/autostart/soundcloud-rpc.desktop"
rm -f "${HOME}/.local/bin/soundcloud-rpc"
rm -rf "${XDG_CACHE_HOME:-${HOME}/.cache}/soundcloud-discord-rpc"

if command -v systemctl >/dev/null 2>&1; then
    systemctl --user daemon-reload >/dev/null 2>&1 || true
fi

echo "SoundCloud Discord RPC uninstalled."
