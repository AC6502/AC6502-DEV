#include "GPIOKeyboardMatrixAttachment.h"
#include "GPIOJoystickAttachment.h"
#include "utilities.h"

#include <string.h>

// Rows are PA0-PA7, columns are PB0-PB7
static constexpr uint8_t LAYOUT[8][8] = {
  // PB0         PB1       PB2       PB3   PB4           PB5   PB6       PB7
  { '`',         '1',      '2',      '3',  '4',          '5',  '6',      '7'  }, // PA0
  { '8',         '9',      '0',      '-',  '=',          0x08, 0x1B,     0x09 }, // PA1: ... BS, ESC, TAB
  { 'Q',         'W',      'E',      'R',  'T',          'Y',  'U',      'I'  }, // PA2
  { 'O',         'P',      '[',      ']',  '\\',         0x1A, KEY_NONE, 'A'  }, // PA3: ... INS, CAPS, A
  { 'S',         'D',      'F',      'G',  'H',          'J',  'K',      'L'  }, // PA4
  { ';',         '\'',     0x0D,     0x7F, KEY_MODIFIER, 'Z',  'X',      'C'  }, // PA5: ... ENTER, DEL, SHIFT, ...
  { 'V',         'B',      'N',      'M',  ',',          '.',  '/',      0x1E }, // PA6: ... UP
  { KEY_MODIFIER, KEY_NONE, KEY_NONE, ' ',  KEY_NONE,     0x1C, 0x1F,     0x1D }  // PA7: CTRL, META, ALT, SPACE, FN, LEFT, DOWN, RIGHT
};

const uint8_t GPIOKeyboardMatrixAttachment::KEYS[8][8] = {
#define ROW(r) { LAYOUT[r][0], LAYOUT[r][1], LAYOUT[r][2], LAYOUT[r][3], LAYOUT[r][4], LAYOUT[r][5], LAYOUT[r][6], LAYOUT[r][7] }
  ROW(0), ROW(1), ROW(2), ROW(3), ROW(4), ROW(5), ROW(6), ROW(7)
#undef ROW
};

// Where each USB HID key is, row * 8 + column, worked out when this is compiled:
// a key is handled as a batch of bus cycles starts, so it isn't searched for.
#define NO_PLACE 0xFF
#define PLACE(row, col) ((uint8_t)((row) * 8 + (col)))
static constexpr uint8_t FN_PLACE = PLACE(7, 4);

static constexpr uint8_t findPlace(uint8_t code) {
  for (uint8_t i = 0; i < 64; i++) {
    if (LAYOUT[i / 8][i % 8] == code) return i;
  }
  return NO_PLACE;
}

struct PlaceTable { uint8_t at[256]; };

static constexpr PlaceTable makePlaces() {
  PlaceTable t = {};
  for (int k = 0; k < 256; k++) {
    t.at[k] = USB_HID_TO_ASCII[k] == 0x00 ? (uint8_t)NO_PLACE : findPlace(USB_HID_TO_ASCII[k]);
  }
  t.at[0xE0] = t.at[0xE4] = PLACE(7, 0);   // Ctrl
  t.at[0xE1] = t.at[0xE5] = PLACE(5, 4);   // Shift
  t.at[0xE2] = t.at[0xE6] = PLACE(7, 2);   // Alt
  t.at[0xE3] = t.at[0xE7] = PLACE(7, 1);   // GUI (Windows, Command): META
  t.at[0x39] = PLACE(3, 6);                // Caps Lock
  for (int k = 0; k < 9; k++) t.at[0x3A + k] = findPlace((uint8_t)('1' + k));   // F1-F9, with FN
  t.at[0x43] = findPlace('0');             // F10, with FN
  return t;
}

static constexpr PlaceTable PLACES = makePlaces();

uint8_t GPIOKeyboardMatrixAttachment::placesOf(uint8_t usbHidKeycode, uint8_t places[2]) {
  const uint8_t at = PLACES.at[usbHidKeycode];
  if (at == NO_PLACE) return 0;
  if (usbHidKeycode >= 0x3A && usbHidKeycode <= 0x43) {
    places[0] = FN_PLACE;
    places[1] = at;
    return 2;
  }
  places[0] = at;
  return 1;
}

void GPIOKeyboardMatrixAttachment::pullThrough(const uint8_t rows[8], uint8_t &a, uint8_t &b) {
  if ((a | b) == 0) return;
  uint32_t held[2];
  memcpy(held, rows, sizeof(held));
  if ((held[0] | held[1]) == 0) return;   // no key to carry anything
  bool changed = true;
  while (changed) {
    changed = false;
    for (int row = 0; row < 8; row++) {
      const uint8_t keys = rows[row];
      if (keys == 0) continue;
      const uint8_t rowBit = (uint8_t)(1 << row);
      if (a & rowBit) {
        // A low row pulls every column with a held key on it
        if (keys & ~b) {
          b |= keys;
          changed = true;
        }
      } else if (b & keys) {
        // A low column pulls every row with a held key on it
        a |= rowBit;
        b |= keys;
        changed = true;
      }
    }
  }
}

GPIOKeyboardMatrixAttachment::GPIOKeyboardMatrixAttachment(uint8_t priority)
  : GPIOAttachment(priority, false, false, false, false), stickA(nullptr), stickB(nullptr) {
  reset();
}

void GPIOKeyboardMatrixAttachment::attachSticks(const GPIOJoystickAttachment *portA, const GPIOJoystickAttachment *portB) {
  stickA = portA;
  stickB = portB;
}

void GPIOKeyboardMatrixAttachment::reset() {
  GPIOAttachment::reset();
  for (int i = 0; i < 8; i++) keyboardMatrix[i] = 0x00;
  drivenLowA = 0x00;
  drivenLowB = 0x00;
}

void GPIOKeyboardMatrixAttachment::lowLines(uint8_t &a, uint8_t &b) const {
  a = (uint8_t)(drivenLowA | (stickA ? stickA->getButtonState() : 0));
  b = (uint8_t)(drivenLowB | (stickB ? stickB->getButtonState() : 0));
  pullThrough(keyboardMatrix, a, b);
}

uint8_t GPIOKeyboardMatrixAttachment::readPortA(uint8_t /*ddrA*/, uint8_t /*orA*/) {
  uint8_t a, b;
  lowLines(a, b);
  return (uint8_t)~a;
}

uint8_t GPIOKeyboardMatrixAttachment::readPortB(uint8_t /*ddrB*/, uint8_t /*orB*/) {
  uint8_t a, b;
  lowLines(a, b);
  return (uint8_t)~b;
}

void GPIOKeyboardMatrixAttachment::writePortA(uint8_t value, uint8_t ddrA) {
  drivenLowA = (uint8_t)(ddrA & ~value);
}

void GPIOKeyboardMatrixAttachment::writePortB(uint8_t value, uint8_t ddrB) {
  drivenLowB = (uint8_t)(ddrB & ~value);
}

void GPIOKeyboardMatrixAttachment::updateKey(uint8_t usbHidKeycode, bool pressed) {
  uint8_t places[2];
  const uint8_t count = placesOf(usbHidKeycode, places);
  for (uint8_t i = 0; i < count; i++) updateMatrixPosition(places[i] >> 3, places[i] & 7, pressed);
}

void GPIOKeyboardMatrixAttachment::updateMatrixPosition(uint8_t row, uint8_t col, bool pressed) {
  if (row >= 8 || col >= 8) return;
  if (pressed) keyboardMatrix[row] |= (uint8_t)(1 << col);
  else keyboardMatrix[row] &= (uint8_t)~(1 << col);
}
