#!/usr/bin/env bash
# Flash Bot's firmware: build it, put it on the robot, or watch what it says.
#   scripts/bot.sh build     build the firmware
#   scripts/bot.sh flash     build it and put it on the robot (plugged in over USB-C)
#   scripts/bot.sh monitor   what the robot prints, over USB
set -euo pipefail
cd "$(dirname "$0")/../firmware"
if ! command -v pio >/dev/null; then
  echo "Flash Bot builds with PlatformIO: pip install platformio" >&2
  exit 1
fi
case "${1:-flash}" in
  build) pio run ;;
  flash) pio run -t upload ;;
  monitor) pio device monitor ;;
  *) echo "usage: scripts/bot.sh build | flash | monitor" >&2; exit 2 ;;
esac
