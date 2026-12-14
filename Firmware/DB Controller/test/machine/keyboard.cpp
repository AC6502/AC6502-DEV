// The GPIO Card's keyboard: the encoder and the matrix, on their own and behind
// the card's 65C22, then in the machine.
//
//   keyboard          the checks here: each rule of the keyboard, one at a time
//   keyboard SESSION  the same random keys, sticks and 65C22 accesses as
//                     keyboard-sessions.mjs gave AC6502-EMULATOR's models, every
//                     answer compared with the emulator's
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <initializer_list>

#include "../../lib/machine/machine.h"

static long failures = 0, checks = 0;
#define CHECK(cond, ...) do { checks++; if (!(cond)) { if (failures++ < 20) { printf("FAIL: " __VA_ARGS__); printf("\n"); } } } while (0)

// USB HID keycodes
enum : uint8_t {
  K_A = 0x04, K_B = 0x05, K_C = 0x06, K_H = 0x0B, K_K = 0x0E, K_P = 0x13, K_Q = 0x14, K_X = 0x1B, K_Z = 0x1D,
  K_1 = 0x1E, K_2 = 0x1F, K_SPACE = 0x2C, K_SEMI = 0x33, K_F1 = 0x3A, K_F10 = 0x43, K_CTRL = 0xE0, K_SHIFT = 0xE1
};
enum : uint32_t { HOLD = 20000, UNEXPLAINED = 50000, RELEASE = 100 };   // in cycles at 1 MHz

// The card and what is on it, as Machine wires them
struct Rig {
  GPIOCard via;
  GPIOKeyboardMatrixAttachment matrix{10};
  GPIOKeyboardEncoderAttachment encoder{20};
  GPIOJoystickAttachment stickA{true, 100}, stickB{false, 100};
  uint32_t hertz = 1000000;
  bool irq = false;

  Rig() {
    matrix.attachSticks(&stickA, &stickB);
    encoder.attachSticks(&stickA, &stickB);
    via.attachToPortA(&matrix);
    via.attachToPortB(&matrix);
    via.attachToPortA(&encoder);
    via.attachToPortB(&encoder);
    via.attachToPortA(&stickA);
    via.attachToPortB(&stickB);
    via.reset();
    enable();
  }
  void tick(uint32_t cycles = 1) { while (cycles--) irq = (via.tick(hertz) & 0x80) != 0; }
  void key(uint8_t hid, bool down, bool onA = false) {
    matrix.updateKey(hid, down);
    if (onA) encoder.updateKeyPortA(hid, down); else encoder.updateKeyPortB(hid, down);
    via.attachmentsChanged();
  }
  void press(uint8_t hid) { key(hid, true); key(hid, false); }
  void stick(uint8_t buttons) { stickB.updateJoystick(buttons); via.attachmentsChanged(); }
  void otherStick(uint8_t buttons) { stickA.updateJoystick(buttons); via.attachmentsChanged(); }
  void clock(uint32_t hz) { hertz = hz; via.attachmentsChanged(); }
  void enable() { via.write(VIA_PCR, 0xCC); }    // CA2 and CB2 low
  void disable() { via.write(VIA_PCR, 0xEE); }   // high, as KBDisable
  bool flag() { return (via.read(VIA_IFR) & IRQ_CB1) != 0; }
  uint8_t port() { return via.read(VIA_ORB); }   // clears the flag, as on the chip
};

static void sending() {
  Rig r;
  r.press(K_A);
  CHECK(r.encoder.queueLengthB() == 1 && !r.flag(), "a key went out before a cycle had gone by");
  r.tick();
  CHECK(r.flag() && r.encoder.queueLengthB() == 0, "a key wasn't strobed on the next cycle");
  CHECK(r.port() == 'A' && !r.flag(), "reading the port didn't give A and clear the flag");
  r.tick(10);
  CHECK(!r.flag(), "the strobe raised the flag again after it was read");
  CHECK(r.port() == 'A', "reading the port took the key off it");
  r.tick(HOLD - 11);
  CHECK(r.port() == 'A', "the key left the port before 20 ms");
  r.tick();
  CHECK(r.port() == 0xFF, "the key is still on the port after 20 ms: $%02X", r.port());

  // The interrupt, when the 65C22's is enabled
  r.via.write(VIA_IER, 0x80 | IRQ_CB1);
  r.press(K_B);
  r.tick();
  CHECK(r.irq, "no IRQ for a key");
  r.port();
  r.tick();
  CHECK(!r.irq, "IRQ still low after the key was read");
}

static void queueing() {
  Rig r;
  r.press(K_A); r.press(K_B); r.press(K_C);
  r.tick();
  CHECK(r.port() == 'A', "the first of three keys isn't first");
  r.tick(HOLD - 1);
  CHECK(!r.flag() && r.port() == 'A', "the second key didn't wait its turn");
  r.tick();
  CHECK(r.flag() && r.port() == 'B', "the second key didn't follow at 20 ms");
  r.tick(HOLD);
  CHECK(r.flag() && r.port() == 'C', "the third key didn't follow");

  // Sixteen wait; the next is dropped, and the oldest are kept
  Rig q;
  q.disable();
  q.tick(200);
  for (uint8_t k = K_A; k <= K_P; k++) q.press(k);
  q.press(K_Z);
  CHECK(q.encoder.queueLengthB() == 16, "%d keys queued, not 16", q.encoder.queueLengthB());
  q.enable();
  for (int i = 0; i < 16; i++) {
    q.tick(i ? HOLD : 1);
    const uint8_t got = q.port();
    CHECK(got == 'A' + i, "key %d of 16 is $%02X", i, got);
  }
  q.tick(HOLD);
  CHECK(!q.flag(), "a key typed at a full queue was kept");
}

static void lettingGo() {
  Rig r;
  r.press(K_A); r.press(K_B);
  r.tick();
  r.tick(50);
  r.stick(JOY_UP);
  r.disable();
  CHECK(r.port() == ('A' & ~JOY_UP), "the port was let go at once");
  r.tick(RELEASE - 1);
  CHECK(r.port() == ('A' & ~JOY_UP), "the port was let go before 100 us");
  r.tick();
  CHECK(r.port() == (uint8_t)~JOY_UP, "the stick isn't alone on the port after 100 us: $%02X", r.port());
  r.stick(0);
  r.enable();
  CHECK(r.port() == 0xFF, "the key the read ended came back");
  r.tick();
  CHECK(r.flag() && r.port() == 'B', "the key behind it didn't go out when the port came back");
}

static void heldStick() {
  Rig r;
  r.stick(JOY_LEFT);            // bit 6, which every letter has, and column 6
  r.press(K_H);
  r.tick(5 * HOLD);
  CHECK(!r.flag() && r.encoder.queueLengthB() == 1, "H went out with bit 6 held low");
  CHECK(r.port() == (uint8_t)~JOY_LEFT, "the stick isn't alone on the port");
  r.press(K_1);                 // no bit 6, but behind the H
  r.tick(100);
  CHECK(r.encoder.queueLengthB() == 2, "a key overtook the one waiting");
  r.stick(0);
  r.tick();
  CHECK(r.flag() && r.port() == 'H', "H didn't go out when the stick was released");
  r.tick(HOLD);
  CHECK(r.port() == '1', "1 didn't follow H");
  r.tick(HOLD);

  r.stick(JOY_RIGHT);           // bit 7: no key has it
  r.press(K_H);
  r.tick();
  CHECK(r.flag() && r.port() == ('H' & 0x7F), "a stick that changes nothing held H back");
  r.tick(HOLD);

  // A key in the stick's own column isn't seen until the stick lets go
  r.stick(JOY_LEFT);
  r.key(K_K, true);
  r.tick(1000);
  CHECK(r.encoder.queueLengthB() == 0, "K was seen in a held column");
  r.stick(0);
  r.tick();
  CHECK(r.flag() && r.port() == 'K', "K, still down, wasn't typed when the stick let go");
  r.key(K_K, false);
  r.tick(HOLD);
  r.stick(JOY_LEFT);
  r.press(K_K);
  r.tick(1000);
  r.stick(0);
  r.tick(1000);
  CHECK(!r.flag(), "K was typed though it was released first");
}

static void heldKeys() {
  Rig r;
  r.key(K_K, true); r.key(K_K, true); r.key(K_K, true);
  CHECK(r.encoder.queueLengthB() == 1, "a held key typed more than once");
  r.key(K_K, false);
  r.tick(HOLD + 1);
  r.port();

  // Shift and ; bridge row 5, so : waits for one of them
  r.key(K_SHIFT, true); r.key(K_SEMI, true);
  r.tick(UNEXPLAINED + 1000);
  CHECK(!r.flag(), ": went out with Shift and ; held");
  r.key(K_SEMI, false);
  r.tick();
  CHECK(r.flag() && r.port() == ':', ": didn't go out when ; was released");
  r.tick(HOLD);

  // X is hidden by the stick, and bridges: after 50 ms : goes out, bit 4 lost
  r.press(K_SEMI);
  r.stick(JOY_LEFT);
  r.key(K_X, true);
  r.tick(UNEXPLAINED);
  CHECK(!r.flag(), "an unexplained read-back didn't wait 50 ms");
  r.tick(2);
  CHECK(r.flag() && r.port() == (':' & ~0x10 & ~JOY_LEFT), "it didn't go out after 50 ms");

  Rig c;
  c.key(K_CTRL, true);
  c.press(K_C);
  c.tick();
  CHECK(c.port() == 0x03, "Ctrl and C isn't $03");
  c.press(K_1);
  CHECK(c.encoder.queueLengthB() == 0, "Ctrl and 1 typed something");
  c.tick(HOLD);
  c.press(K_2);
  c.tick();
  CHECK(c.flag() && c.port() == 0x00, "Ctrl and 2 isn't $00");
  c.key(K_CTRL, false);
  c.tick(HOLD);
  c.press(K_F1);
  c.tick();
  CHECK(c.port() == '1', "F1 isn't FN and 1");
}

// The timers count time, not cycles
static void clocks() {
  static const uint32_t hertz[] = { 1000000, 500000, 200000, 100000, 50000, 10000, 1000, 100 };
  for (uint32_t hz : hertz) {
    Rig r;
    r.clock(hz);
    r.press(K_A);
    r.tick();
    const uint32_t cycles = (uint32_t)(20000ull * hz / 1000000);   // 20 ms
    if (cycles > 1) {
      r.tick(cycles - 1);
      CHECK(r.port() == 'A', "at %u Hz the key left before 20 ms", hz);
    }
    r.tick();
    CHECK(r.port() == 0xFF, "at %u Hz the key stayed past 20 ms", hz);
  }
  // A clock changed half way through a key
  Rig r;
  r.press(K_A);
  r.tick();
  r.tick(HOLD / 2);
  r.clock(100000);
  r.tick(HOLD / 20 - 1);
  CHECK(r.port() == 'A', "the key left early after a change of clock");
  r.tick();
  CHECK(r.port() == 0xFF, "the key stayed late after a change of clock");
}

// A program scanning the matrix itself, with the encoder off
static void scanning() {
  for (int way = 0; way < 2; way++) {
    Rig r;
    r.disable();
    r.tick(200);
    r.key(K_A, true);                      // row 3, column 7
    r.key(K_SPACE, true);                  // row 7, column 3
    const uint8_t drive = way ? VIA_DDRA : VIA_DDRB;
    r.via.write(way ? VIA_ORA : VIA_ORB, 0x00);
    const uint8_t read = way ? VIA_ORB : VIA_ORA;
    CHECK(r.via.read(read) == 0xFF, "a line was pulled with every line an input");
    r.via.write(drive, 0x80);              // the direction last, as a scan may
    CHECK(r.via.read(read) == (uint8_t)~0x08, "line 7 driven low doesn't show the key on it: $%02X", r.via.read(read));
    r.via.write(drive, 0x08);
    CHECK(r.via.read(read) == (uint8_t)~0x80, "line 3 driven low doesn't show the key on it: $%02X", r.via.read(read));
    r.via.write(drive, 0x01);
    CHECK(r.via.read(read) == 0xFF, "a line with no key on it shows one");
  }
  // A stick pulls through a held key, as the wires do
  Rig r;
  r.disable();
  r.tick(200);
  r.key(K_A, true);
  r.stick(JOY_RIGHT);                      // PB7
  CHECK(r.via.read(VIA_ORA) == (uint8_t)~0x08, "a stick on PB7 doesn't pull PA3 through A");
}

// In the machine: the events, and a reset
static void machine() {
  Machine *m = new Machine();
  m->configure(MachineConfig());
  memset(m->ram, 0xEA, sizeof(m->ram));
  m->rom[0x7FFC] = 0x00; m->rom[0x7FFD] = 0x02;
  m->ram[0x200] = 0x4C; m->ram[0x201] = 0x00; m->ram[0x202] = 0x02;   // JMP $0200
  m->powerOn(0);
  m->run(20);
  m->gpio.write(VIA_PCR, 0xCC);
  for (uint8_t k : { K_A, K_B }) { m->events.push({INPUT_KEY_DOWN, k}); m->events.push({INPUT_KEY_UP, k}); }
  m->run(10);
  CHECK(m->gpio.read(VIA_ORB) == 'A', "a key event didn't reach the port");
  m->setFrequency(500000);
  m->run(HOLD / 2);
  CHECK(m->gpio.read(VIA_ORB) == 'B', "the second key didn't follow in half the cycles at half the clock");
  m->events.push({INPUT_JOYSTICK, JOY_UP});
  m->run(HOLD);
  CHECK(m->gpio.read(VIA_ORB) == (uint8_t)~JOY_UP, "a joystick event didn't reach the port");
  m->events.push({INPUT_KEY_DOWN, K_H}); m->events.push({INPUT_KEY_UP, K_H});
  m->run(10);
  m->reset(2);
  m->run(10);
  m->gpio.write(VIA_PCR, 0xCC);
  m->run(HOLD);
  CHECK(m->gpio.read(VIA_ORB) == 0xFF, "a key waiting survived a reset");

  // After a cycle on the bus the keyboard waits for one that isn't, but never
  // for long: with RAM and ROM both on the bus, every cycle is
  MachineConfig c;
  c.ram = c.rom = false;
  m->configure(c);
  m->setFrequency(1000000);
  m->run(20);
  m->events.push({INPUT_KEY_DOWN, K_A}); m->events.push({INPUT_KEY_UP, K_A});
  m->run(7);
  CHECK(m->gpio.read(VIA_ORB) == 0xFF, "a key went out at the end of a cycle on the bus");
  m->run(1);
  CHECK(m->gpio.read(VIA_ORB) == 'A', "with every cycle on the bus, a key never went out");
  delete m;
}

//
// The emulator's sessions
//

static int replay(const char *path) {
  FILE *f = fopen(path, "r");
  if (!f) { perror(path); return 1; }
  char line[128];
  long number = 0, sessions = 0;
  Rig *r = nullptr;
  while (fgets(line, sizeof(line), f)) {
    number++;
    char op[16];
    unsigned a = 0, b = 0;
    if (sscanf(line, "%15s %u %u", op, &a, &b) < 1) continue;
    if (!strcmp(op, "session")) { delete r; r = new Rig(); r->via.reset(); sessions++; continue; }
    if (!r) { printf("FAIL: %s doesn't start with a session\n", path); return 1; }
    if (!strcmp(op, "tick")) r->tick(a);
    else if (!strcmp(op, "clock")) r->clock(a);
    else if (!strcmp(op, "keyA")) r->key((uint8_t)a, b != 0, true);
    else if (!strcmp(op, "keyB")) r->key((uint8_t)a, b != 0);
    else if (!strcmp(op, "stickA")) r->otherStick((uint8_t)a);
    else if (!strcmp(op, "stickB")) r->stick((uint8_t)a);
    else if (!strcmp(op, "write")) r->via.write((uint16_t)a, (uint8_t)b);
    else if (!strcmp(op, "reset")) r->via.reset();
    else if (!strcmp(op, "read")) {
      const uint8_t got = r->via.read((uint16_t)a);
      CHECK(got == b, "line %ld, session %ld: register %u reads $%02X, the emulator's $%02X", number, sessions, a, got, b);
    } else if (!strcmp(op, "state")) {
      const unsigned got = r->encoder.queueLengthA() | (unsigned)r->encoder.queueLengthB() << 8 |
                           (r->encoder.isHoldingA() ? 0x10000u : 0) | (r->encoder.isHoldingB() ? 0x20000u : 0) |
                           (r->irq ? 0x40000u : 0);
      CHECK(got == a, "line %ld, session %ld: the encoder is at $%05X, the emulator's at $%05X", number, sessions, got, a);
    } else { printf("FAIL: line %ld: %s", number, line); return 1; }
  }
  fclose(f);
  delete r;
  CHECK(sessions > 0, "no session in %s", path);
  printf("keyboard: %ld random sessions, %ld answers compared with the emulator's, %ld differ\n", sessions, checks, failures);
  return failures ? 1 : 0;
}

int main(int argc, char **argv) {
  if (argc > 1) return replay(argv[1]);
  sending();
  queueing();
  lettingGo();
  heldStick();
  heldKeys();
  clocks();
  scanning();
  machine();
  printf("keyboard: %ld checks, %ld failures\n", checks, failures);
  return failures ? 1 : 0;
}
