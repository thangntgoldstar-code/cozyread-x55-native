#!/bin/bash
# CozyRead Native C++ Launcher for Powkiddy X55 (ROCKNIX)
# Place CozyRead.sh and cozyread/ inside /storage/roms/ports/

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
PORT_DIR="${SCRIPT_DIR}/cozyread"
BOOKS_DIR="/storage/roms/books"

mkdir -p \
  "${PORT_DIR}/data" \
  "${PORT_DIR}/cache/thumbs" \
  "${BOOKS_DIR}"

export COZYREAD_PORT_DIR="${PORT_DIR}"
export COZYREAD_BOOKS_DIR="${BOOKS_DIR}"

# Auto-detect ROCKNIX Sway / Wayland runtime directory & active socket
if [ -z "${XDG_RUNTIME_DIR:-}" ] || [ ! -d "${XDG_RUNTIME_DIR}" ]; then
  for candidate in /run/user/0 /var/run/user/0 /run/user/1000 /tmp; do
    if ls "${candidate}"/wayland-* >/dev/null 2>&1; then
      export XDG_RUNTIME_DIR="${candidate}"
      break
    fi
  done
  export XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/run/user/0}"
fi

if [ -z "${WAYLAND_DISPLAY:-}" ]; then
  for sock in "${XDG_RUNTIME_DIR}"/wayland-*; do
    [ -S "$sock" ] || continue
    case "$sock" in
      *.lock) continue ;;
    esac
    export WAYLAND_DISPLAY="$(basename "$sock")"
    break
  done
fi

if [ -n "${WAYLAND_DISPLAY:-}" ]; then
  export SDL_VIDEODRIVER="${SDL_VIDEODRIVER:-wayland}"
else
  export SDL_VIDEODRIVER="${SDL_VIDEODRIVER:-kmsdrm}"
fi

export SDL_AUDIODRIVER="${SDL_AUDIODRIVER:-alsa}"
export SDL_GAMECONTROLLER_ALLOW_STEAM_VIRTUAL_GAMEPAD=1

if [ -d "${PORT_DIR}/libs" ]; then
  export LD_LIBRARY_PATH="${PORT_DIR}/libs:${LD_LIBRARY_PATH:-}"
fi

chmod +x "${PORT_DIR}/cozyread" 2>/dev/null || true

cd "${PORT_DIR}" || exit 1
exec "${PORT_DIR}/cozyread" >"${PORT_DIR}/data/launch.log" 2>&1
