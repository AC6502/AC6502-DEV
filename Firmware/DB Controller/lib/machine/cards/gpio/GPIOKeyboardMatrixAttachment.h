#ifndef _GPIO_KEYBOARD_MATRIX_ATTACHMENT_H
#define _GPIO_KEYBOARD_MATRIX_ATTACHMENT_H

#include "GPIOAttachment.h"

class GPIOJoystickAttachment;

// A key in KEYS that types nothing, and one that only changes the others.
#define KEY_NONE     0xFF   // CAPS, META, ALT, FN
#define KEY_MODIFIER 0xFE   // SHIFT, CTRL

/**
 * @brief Keyboard Matrix Attachment for GPIO Card
 *
 * The keyboard matrix as wiring: 64 switches between the eight Port A lines
 * (rows) and the eight Port B lines (columns), with no diodes, as on the
 * machines that have one. The same model as AC6502-EMULATOR's
 * KeyboardMatrixAttachment.
 *
 * A held key joins its row line to its column line, so a line pulled low on one
 * side pulls the line across every held key on it low too, whichever side is
 * pulled, and on through further keys. What pulls a line low is the VIA driving
 * it (its DDR bit set and its OR bit 0) or a joystick holding it. That covers
 * both ways a program can scan the keyboard by hand: drive a row low on Port A
 * and read the columns on Port B, or drive a column on Port B and read the rows
 * on Port A. It also gives the phantom keys a matrix has: a stick holding a row
 * low shows every held key on that row in its column, and three held keys in a
 * rectangle show a fourth.
 *
 * The keyboard encoder's own scanning is not here: it hands the 6502 ASCII
 * instead (GPIOKeyboardEncoderAttachment).
 */
class GPIOKeyboardMatrixAttachment : public GPIOAttachment {
  private:
    uint8_t keyboardMatrix[8];   // per row, the columns with a held key
    uint8_t drivenLowA;          // the lines the VIA drives low (1 = low)
    uint8_t drivenLowB;
    const GPIOJoystickAttachment *stickA;
    const GPIOJoystickAttachment *stickB;

    void lowLines(uint8_t &a, uint8_t &b) const;

  public:
    /**
     * @brief The code of the key at each row (PA) and column (PB), unshifted,
     * as the keyboard controllers' firmware has it.
     */
    static const uint8_t KEYS[8][8];

    /**
     * @brief The switches a USB HID key closes
     *
     * @param usbHidKeycode USB HID keycode
     * @param places Filled with row * 8 + column for each
     * @return uint8_t How many: none for a key the matrix doesn't have, two for
     *                 F1-F10 (FN and a digit), one for every other
     */
    static uint8_t placesOf(uint8_t usbHidKeycode, uint8_t places[2]);

    /**
     * @brief Every line pulled low, once held keys have carried each pull across
     *
     * A low row pulls the column of every held key on it, and a low column the
     * row of every held key in it, until nothing more changes.
     *
     * @param rows Per row, the columns with a held key
     * @param a The Port A lines pulled low to begin with (1 = low), and after
     * @param b The same for Port B
     */
    static void pullThrough(const uint8_t rows[8], uint8_t &a, uint8_t &b);

    GPIOKeyboardMatrixAttachment(uint8_t priority = 10);

    /**
     * @brief The joysticks that share the ports' lines (null for none)
     */
    void attachSticks(const GPIOJoystickAttachment *portA, const GPIOJoystickAttachment *portB);

    void reset() override;
    uint8_t readPortA(uint8_t ddrA, uint8_t orA) override;
    uint8_t readPortB(uint8_t ddrB, uint8_t orB) override;
    void writePortA(uint8_t value, uint8_t ddrA) override;
    void writePortB(uint8_t value, uint8_t ddrB) override;

    /**
     * @brief A key pressed or released
     *
     * @param usbHidKeycode USB HID keycode (raw keycode from USB keyboard)
     * @param pressed True if key is pressed, false if released
     */
    void updateKey(uint8_t usbHidKeycode, bool pressed);

    /**
     * @brief The switch at a row and a column (0-7) closed or opened
     */
    void updateMatrixPosition(uint8_t row, uint8_t col, bool pressed);
};

#endif // _GPIO_KEYBOARD_MATRIX_ATTACHMENT_H
