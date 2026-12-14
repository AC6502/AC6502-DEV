#ifndef _GPIO_KEYBOARD_ENCODER_ATTACHMENT_H
#define _GPIO_KEYBOARD_ENCODER_ATTACHMENT_H

#include "GPIOAttachment.h"

class GPIOJoystickAttachment;

/**
 * @brief Keyboard Encoder Attachment for GPIO Card
 *
 * The keyboard controller of the machines that have a keyboard: the chip that
 * hands the VIA one ASCII byte for each key. Port A is a PS/2 keyboard's, Port B
 * the matrix keyboard's; the DEV's USB keyboard is typed as the matrix
 * keyboard. The same model as AC6502-EMULATOR's KeyboardEncoderAttachment,
 * which follows the controllers' firmware as it runs on the boards.
 *
 * The VIA's control lines:
 * - CA2 low enables Port A, CB2 low enables Port B; high asks for the port back
 * - CA1 and CB1 are the strobes that raise the VIA's flag for a new byte
 *
 * What it does:
 *
 * - Keys queue. Each port has a queue of 16 keys. A key typed while its queue is
 *   full is dropped; the keys already queued are kept.
 * - One key at a time, for 20 ms. A strobed code stays on its port for 20 ms,
 *   read or not, unless the 6502 asks for the port first, and only then can the
 *   next key on either port go out. The VIA doesn't latch, so a program that
 *   polls the flag has that long to read the key.
 * - A held stick holds a key back. The joysticks share the ports' lines, and a
 *   code is read back before its strobe. A code with a 1 where a stick holds the
 *   line low waits until the stick lets go, and the keys behind it wait too. It
 *   arrives late, never wrong.
 * - The matrix keyboard is scanned. A key is seen to go down only in a row and a
 *   column no stick holds. A key pressed in a held stick's row or column is
 *   typed if it is still down when the stick lets go, and lost if it isn't.
 *   Shift and Ctrl count only while they are seen. A held key types once.
 * - Held keys can fail a read-back too. The matrix has no diodes, so a code's 0
 *   bit pulls through any held key on that line: Shift and ; held together join
 *   column 4 to column 0, so : waits until one of them is released. A failure
 *   that no stick or seen key explains waits 50 ms, then goes out anyway.
 * - Letting go. CA2 or CB2 going high ends a held code, which isn't sent again.
 *   The port goes on reading the last code for 100 us before it reads idle, the
 *   longest the firmware takes.
 *
 * Letters are capitals with or without Shift. Ctrl and a letter is $01-$1A;
 * Ctrl and 2, 6, -, [, \ or ] is NUL, RS, US, ESC, FS or GS.
 *
 * WHEN IT RUNS
 *
 * The GPIO Card calls it as a bus cycle ends, where there is little time
 * (BUS_END_MAX, lib/bus/timing.h), so it isn't called every cycle. The card
 * calls advance() and serve() on the next cycle after a key, a joystick move or
 * a change of CA2 or CB2, and then when serve() asked to be called. Nothing it
 * shows changes in between.
 */
class GPIOKeyboardEncoderAttachment : public GPIOAttachment {
  public:
    static constexpr uint8_t  QUEUE_SIZE = 16;
    static constexpr uint32_t HOLD_NS = 20000000;         // a code on its port
    static constexpr uint32_t UNEXPLAINED_NS = 50000000;  // a read-back nothing explains
    static constexpr uint32_t RELEASE_NS = 100000;        // letting go of a port

    GPIOKeyboardEncoderAttachment(uint8_t priority = 20);

    /**
     * @brief The joysticks that share the ports' lines (null for none)
     */
    void attachSticks(const GPIOJoystickAttachment *portA, const GPIOJoystickAttachment *portB);

    void reset() override;
    uint8_t readPortA(uint8_t ddrA, uint8_t orA) override;
    uint8_t readPortB(uint8_t ddrB, uint8_t orB) override;
    void updateControlLines(bool ca1, bool ca2, bool cb1, bool cb2) override;
    void advance(uint32_t cycles, uint32_t nsPerCycle) override;
    uint32_t serve(uint32_t nsPerCycle) override;
    bool hasCA1Interrupt() const override;
    bool hasCB1Interrupt() const override;

    /**
     * @brief A key of the PS/2 keyboard on Port A
     *
     * One code for each press. A second press of a held key types it again, as
     * the keyboard's repeat does.
     *
     * @param usbHidKeycode USB HID keycode
     * @param pressed True if key is pressed, false if released
     */
    void updateKeyPortA(uint8_t usbHidKeycode, bool pressed);

    /**
     * @brief A key of the matrix keyboard on Port B
     *
     * @param usbHidKeycode USB HID keycode
     * @param pressed True if key is pressed, false if released
     */
    void updateKeyPortB(uint8_t usbHidKeycode, bool pressed);

    /**
     * @brief Keys waiting, not counting one on the port
     */
    uint8_t queueLengthA() const { return portA.count; }
    uint8_t queueLengthB() const { return portB.count; }

    /**
     * @brief True while a strobed code is on the port
     */
    bool isHoldingA() const { return portA.enabled && portA.holdNs > 0; }
    bool isHoldingB() const { return portB.enabled && portB.holdNs > 0; }

  private:
    struct Port {
      uint8_t queue[QUEUE_SIZE];  // the keys waiting, the oldest at first
      uint8_t first, count;
      uint8_t code;               // the last code strobed
      bool enabled;
      bool strobe;                // a code went out in the last serve()
      bool waiting;               // the first key's read-back fails, unexplained
      uint32_t waitedNs;          // ... for this long
      uint32_t holdNs;            // what is left of a code's time on the port
      uint32_t releaseNs;         // what is left of letting the port go

      void reset();
      void push(uint8_t key);
    };
    Port portA, portB;
    const GPIOJoystickAttachment *stickA;
    const GPIOJoystickAttachment *stickB;

    // The matrix keyboard: per row, the columns whose switch is closed, and
    // those the sweep sees as down. They differ only while a stick hides a key.
    uint8_t matrixHeld[8];
    uint8_t matrixSeen[8];
    bool matrixDirty;

    // The PS/2 keyboard's modifiers
    bool shiftPressed;
    bool ctrlPressed;

    uint8_t stickLowsA() const;
    uint8_t stickLowsB() const;
    uint8_t pulledLow(bool onA, uint8_t code, const uint8_t rows[8], bool withSticks) const;
    uint8_t readPort(const Port &port, bool onA) const;
    void setEnabled(Port &port, bool enable);
    bool trySend(Port &port, bool onA);
    void sweep();
    uint8_t mapKeyWithModifiers(uint8_t usbHidKeycode) const;
    uint8_t mapMatrixKey(uint8_t row, uint8_t col) const;
};

#endif // _GPIO_KEYBOARD_ENCODER_ATTACHMENT_H
