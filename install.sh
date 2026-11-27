#!/usr/bin/env bash
set -euo pipefail

REPO="ovh-ip/soundcloud-discord-rpc"
BIN_DIR="${HOME}/.local/bin"
BIN_PATH="${BIN_DIR}/soundcloud-rpc"
RELEASE_URL="https://github.com/${REPO}/releases/latest/download/soundcloud-rpc-linux-x64"
SERVICE_DIR="${HOME}/.config/systemd/user"
SERVICE_FILE="${SERVICE_DIR}/soundcloud-rpc.service"

echo "==> Installing SoundCloud Discord RPC (C++20)..."
mkdir -p "${BIN_DIR}"

# Stop old instance if running
if command -v systemctl >/dev/null 2>&1; then
    systemctl --user stop soundcloud-rpc.service >/dev/null 2>&1 || true
fi
pkill -x soundcloud-rpc >/dev/null 2>&1 || true

installed=0
arch="$(uname -m)"

if [ "${arch}" = "x86_64" ]; then
    echo "==> Trying prebuilt Linux x64 binary from GitHub Releases..."
    tmp_bin="$(mktemp)"
    if curl -fsSL "${RELEASE_URL}" -o "${tmp_bin}" 2>/dev/null; then
        chmod +x "${tmp_bin}"
        if "${tmp_bin}" --help >/dev/null 2>&1; then
            mv "${tmp_bin}" "${BIN_PATH}"
            installed=1
        else
            rm -f "${tmp_bin}"
            echo "Prebuilt binary missing runtime libs on this distro; building from source..."
        fi
    else
        rm -f "${tmp_bin}"
        echo "Prebuilt release not found yet; building from source..."
    fi
fi

if [ "${installed}" -eq 0 ]; then
    echo "==> Building from source..."
    install_deps() {
        if command -v apt-get >/dev/null 2>&1; then
            sudo apt-get update
            sudo apt-get install -y git cmake g++ pkg-config libcurl4-openssl-dev libdbus-1-dev
        elif command -v pacman >/dev/null 2>&1; then
            sudo pacman -Sy --needed --noconfirm git cmake gcc pkgconf curl dbus
        elif command -v dnf >/dev/null 2>&1; then
            sudo dnf install -y git cmake gcc-c++ pkgconf-pkg-config libcurl-devel dbus-devel
        elif command -v zypper >/dev/null 2>&1; then
            sudo zypper install -y git cmake gcc-c++ pkg-config libcurl-devel dbus-1-devel
        fi
    }

    need_deps=0
    for cmd in git cmake g++ pkg-config; do
        command -v "$cmd" >/dev/null 2>&1 || need_deps=1
    done
    pkg-config --exists dbus-1 libcurl 2>/dev/null || need_deps=1
    if [ "${need_deps}" -eq 1 ]; then
        echo "==> Installing build dependencies (cmake, g++, libcurl, libdbus)..."
        install_deps
    fi

    tmp_dir="$(mktemp -d)"
    trap 'rm -rf "${tmp_dir}"' EXIT
    git clone --depth 1 "https://github.com/${REPO}.git" "${tmp_dir}/src"
    cmake -S "${tmp_dir}/src" -B "${tmp_dir}/build" -DCMAKE_BUILD_TYPE=Release
    cmake --build "${tmp_dir}/build" -j"$(nproc 2>/dev/null || echo 2)"
    cp "${tmp_dir}/build/soundcloud-rpc" "${BIN_PATH}"
    chmod +x "${BIN_PATH}"
fi

if command -v systemctl >/dev/null 2>&1 && systemctl --user status >/dev/null 2>&1; then
    mkdir -p "${SERVICE_DIR}"
    cat > "${SERVICE_FILE}" <<EOF
[Unit]
Description=SoundCloud Discord Rich Presence (C++20)
After=graphical-session.target dbus.service

[Service]
ExecStart=${BIN_PATH}
Restart=always
RestartSec=5

[Install]
WantedBy=default.target
EOF
    systemctl --user daemon-reload
    systemctl --user enable --now soundcloud-rpc.service
    echo "==> systemd user service enabled and started: soundcloud-rpc.service"
else
    mkdir -p "${HOME}/.config/autostart"
    cat > "${HOME}/.config/autostart/soundcloud-rpc.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=SoundCloud Discord RPC
Exec=${BIN_PATH}
X-GNOME-Autostart-enabled=true
NoDisplay=true
EOF
    nohup "${BIN_PATH}" >/dev/null 2>&1 &
    echo "==> Started in background and added XDG autostart entry"
fi

echo ""
echo "Installed successfully!"
echo "  Binary:    ${BIN_PATH}"
echo "  Uninstall: curl -fsSL https://raw.githubusercontent.com/${REPO}/main/uninstall.sh | bash"
