#!/usr/bin/env bash
# Builds and runs the machine's tests on this computer. No Teensy, no PlatformIO.
#
#   ./run.sh        the machine's own tests
#   ./run.sh full   and the keyboard against AC6502-EMULATOR's, in random
#                   sessions (EMULATOR, by default beside this repository)
set -euo pipefail

cd "$(dirname "${BASH_SOURCE[0]}")"
mkdir -p build

LIB=../../lib
SOURCES=(
  "$LIB/machine/machine.cpp" "$LIB/machine/cart/Cart.cpp"
  "$LIB/machine/cards/GPIOCard.cpp" "$LIB/machine/cards/RAMCard.cpp" "$LIB/machine/cards/RTCCard.cpp"
  "$LIB/machine/cards/SerialCard.cpp" "$LIB/machine/cards/StorageCard.cpp"
  "$LIB/machine/cards/gpio/GPIOJoystickAttachment.cpp" "$LIB/machine/cards/gpio/GPIOKeyboardEncoderAttachment.cpp"
  "$LIB/machine/cards/gpio/GPIOKeyboardMatrixAttachment.cpp"
)

cc -std=c99 -O2 -Wall -Wextra -Wpedantic -Werror -c "$LIB/w65c02/w65c02.c" -o build/w65c02.o
cc -std=c99 -O2 -Wall -Wextra -Wpedantic -Werror -c "$LIB/hal/mac/hal_mac.c" -o build/hal_mac.o
CXX=(c++ -std=c++17 -O2 -Wall -Wextra -Wpedantic -Werror -I "$LIB/machine/cards" -I "$LIB/machine/cards/gpio")
for test in routes rtc keyboard; do
  "${CXX[@]}" "$test.cpp" "${SOURCES[@]}" build/w65c02.o build/hal_mac.o -o "build/$test"
  "./build/$test"
done

if [[ "${1:-}" == "full" ]]; then
  export EMULATOR="${EMULATOR:-$(cd ../../../../.. && pwd)/AC6502-EMULATOR}"
  if [[ ! -x "$EMULATOR/node_modules/.bin/esbuild" ]]; then
    echo "AC6502-EMULATOR, with its node_modules, is not in $EMULATOR, so the keyboard was NOT compared with the emulator's. Set EMULATOR."
    exit 1
  fi
  node keyboard-sessions.mjs build/sessions.txt
  ./build/keyboard build/sessions.txt
fi
