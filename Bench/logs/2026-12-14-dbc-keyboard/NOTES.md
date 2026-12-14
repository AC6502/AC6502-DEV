# The keyboard model, and two ways a byte was late: notes

DB Controller 1.0.0 to 1.0.1 (DEV #3). The board alone with an empty Backplane on J5; the keys and the joystick's
moves came from the Mac, through the diagnostic build `devboard_guard_keys`. Nobody typed on a USB keyboard here.
`keyboard.mjs`'s four steps were named K1 to K4 in this session; they are 1 to 4 now.

1. **The keyboard** (`keyboard-*.txt`). The old code fails K1 and K2 (`old_keyboard_code`): of keys sent at once, only
   the last arrives. The new one passes both in every run: six keys in order, 19,977 to 19,992 cycles each on the port
   (20 ms is 20,000, less what the program takes to see it), the port let go 96 cycles after it is asked for, H held
   back while LEFT is held.
2. **What it costs** (`speed-*.txt`). The first version took up to 847 clocks of a cycle's end, the old code 195.
   WizardsLab ran at the same speed on both (83.4% of 1 MHz quiet), and BankedDemo took less of the CPU (78% against
   83%), as reading the 65C22 no longer asks the keyboard for anything. It was trimmed, and after a cycle on the bus it
   now waits for one that isn't. `endBudget`, what the bus code allows for a cycle's end, passes 1,300 on the old code
   with no key sent, so the keyboard isn't what raises it.
3. **Late bytes when a key arrives at a slow clock** (`run4`, and `old_keyboard_code` for 1.0.0). K3 was extended to
   500, 200 and 100 kHz: 25 and 27 late bytes at 200 kHz, 35 and 23 at 100 kHz (old code, new code), none at the two
   faster clocks. A batch woken for a card's byte took the waiting keys first, and one takes up to 610 clocks of the 500
   in hand. Predicted from the code for the old firmware too, before it was run there. Keys now wait until nothing on
   the bus is due.
4. **Late bytes with no key** (`final1`, `final2`, `recorder2`, `margin-*.txt`). One to three were left in 20 s. The
   build was given a record of each: no key taken, the batch woken 466 to 494 clocks late. `margin-1-before.txt`: 6 with
   plain commands on the agent port and 10 with keys, in twelve windows of 20 s each. A batch woken for a byte now has
   1,000 clocks in hand, not 500. `margin-2-after.txt`: none in the same 24 windows, 5.6 million cycles on the bus.
   What holds the batch up wasn't looked for; USB's work is the likely part, as there is nothing else in the loop.
5. **Void** (`void-*.txt`): four runs of a split test measured nothing, as the program they time never started.
6. **A lost line.** In `recorder1` the agent port said nothing for 30 s: the end of a `keys` line never reached the
   board, which took the next line as more of it. Once more in `margin-1-before.txt` ("1 lines sent again"). The board
   ran on throughout. Added to DEV #4.
7. `teensy_loader_cli` never saw the board's bootloader on the session's first upload (120 s), and did when run again
   by hand. It didn't happen in the ten uploads after it.

The board was left on the 1.0.1 release (`DB Controller.hex`), selftest without a problem, the switches as they were.
