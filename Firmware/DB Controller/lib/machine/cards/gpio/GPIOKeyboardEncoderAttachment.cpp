#include "GPIOKeyboardEncoderAttachment.h"
#include "GPIOJoystickAttachment.h"
#include "GPIOKeyboardMatrixAttachment.h"
#include "utilities.h"

// Where Ctrl and Shift are in the matrix
#define CTRL_ROW  7
#define CTRL_BIT  0x01
#define SHIFT_ROW 5
#define SHIFT_BIT 0x10

// Ctrl and a key: its control code, or the key's own code if it has none.
static uint8_t withCtrl(uint8_t base) {
  if (base >= 'A' && base <= 'Z') return (uint8_t)(base - 'A' + 0x01);
  switch (base) {
    case '2':  return 0x00;  // NUL
    case '[':  return 0x1B;  // ESC
    case '\\': return 0x1C;  // FS
    case ']':  return 0x1D;  // GS
    case '6':  return 0x1E;  // RS
    case '-':  return 0x1F;  // US
    default:   return base;
  }
}

// Shift and a key: digits and symbols only, as letters are capitals either way.
static uint8_t withShift(uint8_t base) {
  switch (base) {
    case '1':  return '!';
    case '2':  return '@';
    case '3':  return '#';
    case '4':  return '$';
    case '5':  return '%';
    case '6':  return '^';
    case '7':  return '&';
    case '8':  return '*';
    case '9':  return '(';
    case '0':  return ')';
    case '-':  return '_';
    case '=':  return '+';
    case '[':  return '{';
    case ']':  return '}';
    case '\\': return '|';
    case ';':  return ':';
    case '\'': return '"';
    case ',':  return '<';
    case '.':  return '>';
    case '/':  return '?';
    case '`':  return '~';
    default:   return base;
  }
}

void GPIOKeyboardEncoderAttachment::Port::reset() {
  first = 0;
  count = 0;
  code = 0x00;
  enabled = false;
  strobe = false;
  waiting = false;
  waitedNs = 0;
  holdNs = 0;
  releaseNs = 0;
}

void GPIOKeyboardEncoderAttachment::Port::push(uint8_t key) {
  if (count >= QUEUE_SIZE) return;
  queue[(first + count) % QUEUE_SIZE] = key;
  count++;
}

GPIOKeyboardEncoderAttachment::GPIOKeyboardEncoderAttachment(uint8_t priority)
  : GPIOAttachment(priority, true, true, true, true),  // Uses CA1, CA2, CB1, CB2
    stickA(nullptr), stickB(nullptr) {
  reset();
}

void GPIOKeyboardEncoderAttachment::attachSticks(const GPIOJoystickAttachment *a, const GPIOJoystickAttachment *b) {
  stickA = a;
  stickB = b;
}

void GPIOKeyboardEncoderAttachment::reset() {
  GPIOAttachment::reset();
  portA.reset();
  portB.reset();
  for (int row = 0; row < 8; row++) {
    matrixHeld[row] = 0x00;
    matrixSeen[row] = 0x00;
  }
  matrixDirty = false;
  shiftPressed = false;
  ctrlPressed = false;
}

// The lines a stick holds low on a port (1 = held)
uint8_t GPIOKeyboardEncoderAttachment::stickLowsA() const { return stickA ? stickA->getButtonState() : 0x00; }
uint8_t GPIOKeyboardEncoderAttachment::stickLowsB() const { return stickB ? stickB->getButtonState() : 0x00; }

// The lines of a port pulled low while a code is on it: its 0 bits, driven low,
// the sticks, and every pull those carry through the held keys in `rows`.
uint8_t GPIOKeyboardEncoderAttachment::pulledLow(bool onA, uint8_t code, const uint8_t rows[8], bool withSticks) const {
  uint8_t a = withSticks ? stickLowsA() : 0x00;
  uint8_t b = withSticks ? stickLowsB() : 0x00;
  (onA ? a : b) |= (uint8_t)~code;
  GPIOKeyboardMatrixAttachment::pullThrough(rows, a, b);
  return onA ? a : b;
}

// What a port reads. The stick on it is the joystick attachment's, which the
// card ANDs in, as the wires do.
uint8_t GPIOKeyboardEncoderAttachment::readPort(const Port &port, bool onA) const {
  // A code: its 0 bits driven low, its 1 bits left to the pull-ups, less any
  // that held keys pull low
  if (port.enabled && port.holdNs > 0) {
    return (uint8_t)(port.code & ~pulledLow(onA, port.code, matrixHeld, true));
  }
  // Asked to let go, and not let go yet: still the last code, not the stick
  if (port.releaseNs > 0) return port.code;
  return 0xFF;
}

uint8_t GPIOKeyboardEncoderAttachment::readPortA(uint8_t /*ddrA*/, uint8_t /*orA*/) { return readPort(portA, true); }
uint8_t GPIOKeyboardEncoderAttachment::readPortB(uint8_t /*ddrB*/, uint8_t /*orB*/) { return readPort(portB, false); }

void GPIOKeyboardEncoderAttachment::setEnabled(Port &port, bool enable) {
  if (port.enabled && !enable) {
    // A held code goes with the port. The keys queued stay queued.
    port.holdNs = 0;
    port.releaseNs = RELEASE_NS;
  } else if (!port.enabled && enable) {
    port.releaseNs = 0;
  }
  port.enabled = enable;
}

void GPIOKeyboardEncoderAttachment::updateControlLines(bool ca1, bool ca2, bool cb1, bool cb2) {
  stateCA1 = ca1;
  stateCA2 = ca2;
  stateCB1 = cb1;
  stateCB2 = cb2;
  setEnabled(portA, !ca2);
  setEnabled(portB, !cb2);
}

static inline void countDown(uint32_t &left, uint64_t ns) { left = ns >= left ? 0 : left - (uint32_t)ns; }

void GPIOKeyboardEncoderAttachment::advance(uint32_t cycles, uint32_t nsPerCycle) {
  const uint64_t ns = (uint64_t)cycles * nsPerCycle;
  Port *const ports[] = { &portA, &portB };
  for (Port *port : ports) {
    countDown(port->holdNs, ns);
    countDown(port->releaseNs, ns);
    if (port->waiting) {
      const uint32_t left = UNEXPLAINED_NS - port->waitedNs;
      port->waitedNs = ns >= left ? UNEXPLAINED_NS : port->waitedNs + (uint32_t)ns;
    }
  }
}

uint32_t GPIOKeyboardEncoderAttachment::serve(uint32_t nsPerCycle) {
  portA.strobe = false;
  portB.strobe = false;

  // A key a stick is hiding is looked for again, as the stick may have moved
  if (matrixDirty) sweep();

  // One port holds a code at a time; the next key waits for it. PS/2 first, as
  // the firmware tries it; a PS/2 key held back doesn't hold up the matrix's.
  if (portA.holdNs == 0 && portB.holdNs == 0) {
    if (!trySend(portA, true)) trySend(portB, false);
  }

  // The next moment something changes by itself
  uint32_t next = UINT32_MAX;
  const bool holding = portA.holdNs > 0 || portB.holdNs > 0;
  const Port *const ports[] = { &portA, &portB };
  for (const Port *port : ports) {
    if (port->holdNs > 0 && port->holdNs < next) next = port->holdNs;
    if (port->releaseNs > 0 && port->releaseNs < next) next = port->releaseNs;
    // (a wait that is over goes out when the port is free, which serve() is
    // called for anyway)
    if (!holding && port->waiting && port->enabled && port->waitedNs < UNEXPLAINED_NS) {
      const uint32_t left = UNEXPLAINED_NS - port->waitedNs;
      if (left < next) next = left;
    }
  }
  if (next == UINT32_MAX) return 0;
  return (next + nsPerCycle - 1) / nsPerCycle;
}

// Strobes the first key of a port's queue, unless its read-back fails.
bool GPIOKeyboardEncoderAttachment::trySend(Port &port, bool onA) {
  if (!port.enabled || port.count == 0) return false;

  // The read-back: what the port's lines read with the code on them. A 1 bit
  // that a stick holds low, or that held keys join to a line the code drives
  // low, reads back 0, and nothing is strobed.
  const uint8_t code = port.queue[port.first];
  const uint8_t wrong = (uint8_t)(code & pulledLow(onA, code, matrixHeld, true));
  if (wrong != 0) {
    // It waits as long as a held stick, or held keys that have been seen,
    // explain the failure; otherwise for UNEXPLAINED_NS, then goes out anyway.
    const uint8_t known = (uint8_t)((onA ? stickLowsA() : stickLowsB()) | pulledLow(onA, code, matrixSeen, false));
    if ((wrong & ~known) == 0) {
      port.waiting = false;
      return false;
    }
    if (!port.waiting) {
      port.waiting = true;
      port.waitedNs = 0;
      return false;
    }
    if (port.waitedNs < UNEXPLAINED_NS) return false;
  }

  port.first = (uint8_t)((port.first + 1) % QUEUE_SIZE);
  port.count--;
  port.waiting = false;
  port.code = code;
  port.holdNs = HOLD_NS;
  port.strobe = true;
  return true;
}

bool GPIOKeyboardEncoderAttachment::hasCA1Interrupt() const { return portA.strobe; }
bool GPIOKeyboardEncoderAttachment::hasCB1Interrupt() const { return portB.strobe; }

//
// The PS/2 keyboard
//

uint8_t GPIOKeyboardEncoderAttachment::mapKeyWithModifiers(uint8_t usbHidKeycode) const {
  const uint8_t base = USB_HID_TO_ASCII[usbHidKeycode];
  if (base == 0x00) return 0x00;
  if (ctrlPressed) return withCtrl(base);
  return shiftPressed ? withShift(base) : base;
}

void GPIOKeyboardEncoderAttachment::updateKeyPortA(uint8_t usbHidKeycode, bool pressed) {
  switch (usbHidKeycode) {
    case 0xE0:  // Left Ctrl
    case 0xE4:  // Right Ctrl
      ctrlPressed = pressed;
      return;
    case 0xE1:  // Left Shift
    case 0xE5:  // Right Shift
      shiftPressed = pressed;
      return;
    default:
      break;
  }
  if (!pressed) return;

  const uint8_t code = mapKeyWithModifiers(usbHidKeycode);
  // $00 is a key with no code, but for Ctrl and 2
  if (code == 0x00 && !ctrlPressed) return;
  portA.push(code);
}

//
// The matrix keyboard
//

void GPIOKeyboardEncoderAttachment::updateKeyPortB(uint8_t usbHidKeycode, bool pressed) {
  uint8_t places[2];
  const uint8_t count = GPIOKeyboardMatrixAttachment::placesOf(usbHidKeycode, places);
  if (count == 0) return;
  for (uint8_t i = 0; i < count; i++) {
    const uint8_t bit = (uint8_t)(1 << (places[i] & 7));
    if (pressed) matrixHeld[places[i] >> 3] |= bit;
    else matrixHeld[places[i] >> 3] &= (uint8_t)~bit;
  }
  sweep();
}

// The firmware's sweep, without its timing: with no row driven, a line low is a
// stick's (or a stick's pulled through a held key), and every key in such a row
// or column is left as it was last seen. Every other key is seen as it is, and a
// key seen going down is typed.
void GPIOKeyboardEncoderAttachment::sweep() {
  uint8_t idleA = stickLowsA(), idleB = stickLowsB();
  GPIOKeyboardMatrixAttachment::pullThrough(matrixHeld, idleA, idleB);

  uint8_t down[8];
  matrixDirty = false;
  for (int row = 0; row < 8; row++) {
    const uint8_t before = matrixSeen[row];
    const uint8_t after = (idleA & (1 << row)) ? before
                                               : (uint8_t)((before & idleB) | (matrixHeld[row] & ~idleB));
    matrixSeen[row] = after;
    down[row] = (uint8_t)(after & ~before);
    if (after != matrixHeld[row]) matrixDirty = true;
  }

  // Typed once the whole sweep is in, so Shift and Ctrl are as it saw them
  for (uint8_t row = 0; row < 8; row++) {
    for (uint8_t col = 0; down[row] != 0; col++, down[row] >>= 1) {
      if (!(down[row] & 1)) continue;
      const uint8_t code = mapMatrixKey(row, col);
      if (code != KEY_NONE) portB.push(code);
    }
  }
}

// The code a matrix key types, or KEY_NONE. Ctrl wins over Shift, and Ctrl with
// a key that has no control code types nothing.
uint8_t GPIOKeyboardEncoderAttachment::mapMatrixKey(uint8_t row, uint8_t col) const {
  const uint8_t base = GPIOKeyboardMatrixAttachment::KEYS[row][col];
  if (base == KEY_NONE || base == KEY_MODIFIER) return KEY_NONE;
  if (matrixSeen[CTRL_ROW] & CTRL_BIT) {
    const uint8_t code = withCtrl(base);
    return code == base ? (uint8_t)KEY_NONE : code;
  }
  return (matrixSeen[SHIFT_ROW] & SHIFT_BIT) ? withShift(base) : base;
}
