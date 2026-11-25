# The station — parked 2026-11-25

A page in Chrome or Edge that flashes a box over USB and prints its card,
with every box's key kept in Supabase instead of a `boxes.csv` per Mac.
`docs/DOCK.md`, "At the factory", describes it as built.

## Where it stands

Built and tested, not live:

- `supabase/migrations/0026_station.sql` and its tests (block 33) pass
  locally. **Not applied to the hosted project.**
- `supabase/functions/station/` — **not deployed**; no `STATION_PASSCODE` set.
- The page works against a stand-in server: it unlocks, lists boxes, and
  draws the card; its QR scans back to the box's link.
- **Never tried:** the flashing itself, from Chrome, on a real board.
- No Vercel project yet.

## Picking it up

1. **Decide on sign-in.** The passcode is one shared secret. The plan was
   to replace it with Supabase email sign-in (a one-time code by email),
   allowed for a short list of addresses, with "made by" taken from the
   account. The Edge Function would check the signed-in email instead of
   the passcode, and the page's unlock form becomes an email box.
2. **Test the flash on a real board**, locally: `station/build.sh` with
   `SUPABASE_URL` set, serve `station/public/` on localhost (Web Serial
   works there), and stand in for the function. "Update its firmware
   only" first.
3. **Rebuild the firmware** if `firmware/box` has moved on:
   `scripts/station-firmware.sh` (shape.sh says so).
4. **Go live**, each with Alex's say-so: apply 0026; deploy the function;
   add the boxes carded before the station with no code, so the station
   won't give them a second key —
   `insert into ops.cards (box, code) values ('0ACEC38D', null), ('0ACE2CE1', null);`
   (the home box, and the board that died); create the Vercel project
   `reclaim-station`, root `station/`, env `SUPABASE_URL`.
