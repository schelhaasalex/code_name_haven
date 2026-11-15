# The box's board — a brief for an electronics engineer

We're asking for a quote to design one circuit board, and to see it through to
five working prototypes. This document is what we'd send. It says what's
decided, what's yours to decide, and what we need back.

---

## The product, in a paragraph

A wooden box with a drawer and four slots, which sits in a kitchen. Each slot
charges a phone. When a phone goes into a slot, the box tells the phones
connected to it over Bluetooth LE, and the app on the phone that just started
charging begins its owner's phone-free evening. When it comes out, the evening
ends. Nothing about the box locks, blinks or beeps. It has no lights, no
buttons, no screen, and no NFC.

A working prototype exists on a desk: an ESP32-S3 dev board, one INA219
current sensor on one slot's charging cable, and the firmware attached
(`box.ino`, about 300 lines). The app and the firmware already work end to
end. What doesn't exist yet is something that can be made a hundred times.

## The one hard boundary

**The people assembling the box do no electrical work.** No soldering, no
crimping, no stripping, no wiring harness made by hand. They take a finished,
tested board, screw it into the enclosure, plug in four cables and the power
lead, and close the lid. Everything the design needs follows from that:

- **No mains voltage inside the box.** Power comes from an external,
  already-certified supply that plugs into the back. Inside is low voltage
  only.
- **Every connection is a keyed plug** that only fits one way. If a cable can
  go in backwards, it will, on box 63.
- **The board arrives built and tested** (see "Testing", below). A board that
  fails never reaches assembly.
- **The board is held by screws**, not glue, so a returned box can be opened
  and its board swapped.

## What the board has to do

### Charging — four slots at once

All four slots charge at the same time, with the drawer closed. We'd like
your recommendation between:

- **(a) The board is the charger.** One power input; four USB-C ports, each
  negotiating USB Power Delivery and measuring its own current.
- **(b) The board sits between a certified charger and the cables.** An
  off-the-shelf 4-port USB-C charger (certified, bought in) feeds the board,
  and the board only measures each port's current on its way through —
  passing Power Delivery through untouched.

We expect (b) to be cheaper and faster to certify, and possibly right for the
first few hundred boxes. Tell us if we're wrong. Two things we know about (b):

- The charger has to be the kind powered by the external brick (DC in), not
  one that plugs into the wall, or mains comes inside after all.
- The radio needs power of its own. A USB-C charger puts nothing on a port
  until a phone is attached, so the board can't run from the ports it
  measures.

Either way:

- Each slot's port is a **USB-C socket**, and the slot's cable is an ordinary
  cable plugged into it. That way a USB-C-to-Lightning cable serves an older
  iPhone with no other change.
- At least **12 W per slot with all four charging**. More is welcome if it
  doesn't cook the drawer — see "Heat".

*Wireless (Qi2) pads in place of cables are a possible later version. If a
certified Qi2 module with its own connector would change your design, say so,
and price it separately. Cables come first.*

### Sensing — is a phone drawing current?

This is the whole job of the box, and the part that must be right. A phone
counts as in a slot when it is drawing current from that slot's port. The
desk prototype measured:

| | Current |
|---|---|
| Empty cable | about 12 mA, with lone spikes to 300 mA |
| A charging iPhone | 800–900 mA |

The firmware averages each slot over one second, counts a phone in above
100 mA and out below 30 mA. Those thresholds live in firmware and will be
tuned on real boxes, so we need:

- **Current measured per slot**, independently, read by the ESP32 (the
  prototype uses an INA219 over I²C; anything equivalent is fine).
- **Resolution of a few milliamps at the bottom end.** A phone at 100%, or
  paused at 80%, draws very little. We haven't yet seen whether that drops
  below our "out" threshold. A board that can tell 5 mA from 30 mA lets us
  fix that in firmware; one that can't, can't.
- No separate presence sensors (IR, switches). Current alone decides.

### The radio

- **An ESP32-C3 module that already carries its own FCC modular approval**
  (an ESP32-C3-MINI or similar), not a bare chip. This is the single biggest
  saving in certification, and we'd rather pay a little more per board for it.
  If you think an S3 is worth it, tell us why — note it doesn't lift the
  five-phone connection limit, which is the radio's, not the chip's.
- **The antenna has to work through a wooden enclosure**, a metre or two from
  the phones. The desk prototype's range without its antenna was a few
  centimetres. Keep the antenna clear of the power section and any metal, and
  tell the industrial designer where it is.
- Keep slot inputs off the C3's boot strapping pins (GPIO 2, 8, 9).

### Flashing and the factory station

Each finished box is flashed and identified at a station on a Mac, by a script
(`dock-tags.sh`), over USB. It builds with `arduino-cli`, uploads, then asks
the box over serial at 115200 who it is. So the board needs:

- **A USB-C port that reaches the ESP32's native USB**, accessible during
  assembly (it can be inside the box, or underneath). It doesn't have to be
  the power input.
- **Uploading with no buttons pressed.** The C3's built-in USB does this; please
  keep it that way.
- No secrets live on the board. A box's identity is its radio's address; its
  key is printed on a card, not stored in the box.

### Firmware

The firmware is ours and stays ours, but its top section — which pin and which
sensor reads which slot — has to match your board. As part of the job, update
that section (`SLOT_PINS`, `SLOT_INA219`, `I2C_SDA`/`I2C_SCL`, and the
current-reading function if you use a different sensor). **Don't change the
Bluetooth section**: its ids and messages are what the app listens for, and a
box on different ones is never heard, with no error.

### Heat

Four phones charging in a closed wooden drawer is the condition this has to
survive every evening. Phones slow their charging when hot, and a board that
runs warm makes that worse. We'd like a short note on how hot the board and
the slots will run with four phones charging for two hours, and what you'd do
about it.

## Testing

Boards will be built by a board house (JLCPCB, PCBWay or Seeed Fusion, at your
recommendation). We need every board tested there before it ships:

- **Test firmware and a pass/fail procedure** a board house can run: each
  slot's current reading responds to a load, the radio advertises, the USB
  port uploads. A short written procedure is enough at first; a simple test
  fixture is welcome as a later option, priced separately.
- A label or marking on each board that passed.

## Certification

The goal is that the finished box needs as little testing of its own as
possible: a certified external supply, a pre-approved radio module, and so
only the unintentional-emissions test (FCC Part 15B, by declaration of
conformity) for the box as a whole. Please confirm that's realistic for your
design, and flag anything that would push us into more. US first; Europe and
the UK later.

## What's decided, and what's yours

| Decided | Yours to recommend |
|---|---|
| Four slots, all charging at once | Charging option (a) or (b) |
| USB-C sockets for the slots; ordinary cables | The current-sensing part |
| Current alone decides "in" | Power input: USB-C PD or barrel jack, and its rating |
| An ESP32-C3 module with modular approval | Which module, and the antenna |
| No mains inside; keyed plugs; screws | Connector types |
| No lights, buttons, screen or NFC | The board's size and shape, with the industrial designer |
| The Bluetooth protocol, unchanged | Which board house |

## What we need back

1. **A quote, in phases:**
   1. Review and recommendation: charging option, parts, rough cost per board.
   2. Schematic and layout.
   3. Five assembled prototype boards, brought up with our firmware.
   4. One round of fixes after we've tried them in real boxes.
2. **At the end:** schematic, layout files, Gerbers, bill of materials,
   pick-and-place file, a 3D model of the board (STEP) for the enclosure
   designer, the test firmware and procedure, and the updated wiring section
   of `box.ino`.
3. **Cost per board** at 100, 1,000 and 5,000, and the external supply you'd
   pair it with.
4. **A timeline**, and anything in this brief you think is wrong.

## Not in scope

The enclosure and drawer (an industrial designer does those, and needs your
board outline and connector positions), the app, the firmware's Bluetooth
behaviour, the card, and anything with mains voltage.
