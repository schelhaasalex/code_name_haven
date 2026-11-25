# Reclaim — iOS implementation spec

How the native app is put together. `VISION.md` says why; this says what is
built. The box itself — the drawer, its slots, its radio — is `docs/DOCK.md`.
The schema is in `supabase/migrations/`.

The app is the box's. Putting your phone in it starts your evening; taking it
out ends it, five seconds later. Everyone whose phone is in the same box is
in the same evening. The lock screen and the wrist show the evening charging,
and Home shows your evenings as a sky. Nothing else starts an evening, and
there is nothing to set up but meeting the box once.

Deployment target **iOS 17.0**: Live Activities that a push can start need
17.2, and the Watch face needs 18; both are conditional, never a reason the
evening doesn't count.

---

## Targets

| Target | What's in it |
|---|---|
| **Reclaim** | The app. SwiftUI views, the store, the box's links, the Live Activity controller. |
| **ReclaimWidgets** | Widget extension: the Live Activity, on the lock screen, the Dynamic Island and the Watch. |
| **ReclaimKit** | Local Swift package. Models, the repository, the box's protocol and links, copy, design. Imported by both targets. Anything testable lives here. |

Entitlements: Associated Domains (the box's links open the app), Push (the
server starts and steps the Live Activity), and Sign in with Apple (only for
"Keep your evenings" in Settings). Background mode: `bluetooth-central`
only, for the standing connection to the box. The camera is asked for only
when someone taps "Scan the card".

Dependencies: **`supabase-swift` only.**

---

## Package layout

```
ReclaimKit/Sources/ReclaimKit/
  Models/        Session, Gathering, Place, Profile, PlaceSummary, EveningTotal
  Data/          Repository (protocol), SupabaseRepository, PreviewRepository
  Dock/          Box (the Portside protocol, "was it me"), BoxLink (the radio),
                 BoxPairing, Dock (links), DockSlot, DockError, QRCode
  Activity/      ReclaimActivityAttributes, EveningCharge, RemoteActivity
  Support/       AutoClosed, BoxStage, Reconciliation, EveningCalendar,
                 EveningLanding, EveningMarkLayout, Handle, Links, Splash
  Copy/          Copy.swift
  Design/        Palette, Typography

Reclaim/
  AppState.swift            @Observable, the one store
  AppState+Evening.swift    start, adopt, reconcile, end
  AppState+Box.swift        the radio: a slot filled, a slot emptied
  AppState+Boxes.swift      this phone's boxes: meeting, naming, forgetting
  AppState+Dock.swift       the box's code read; the foreground check
  Screens/                  one file per screen
  Components/               take data, never AppState
  Entry/                    URLRouter, ChargingWatch, LiveActivityController

ReclaimWidgets/
  ReclaimLiveActivity.swift, ReclaimLiveActivityOnWrist.swift,
  ActivityFace.swift, WristActivity.swift, RingMark.swift
```

---

## Data layer

`Repository` is the whole of what the app can ask for. **The client never reads
another person's rows** (CLAUDE.md rule 1): your own profile, places, sessions
and gatherings directly; anything about anyone else — who's in the box with
you, what the box has kept — through an RPC that returns an aggregate.

Accounts are made silently: `signInAnonymously()` on the first launch, and the
profile row with it. **Anonymous sign-ins must be enabled in the project's Auth
settings.** An anonymous account goes with the app, so Settings offers — never
asks — "Keep your evenings": Sign in with Apple linked to the same account
(`keep`, which needs **Allow manual linking** on in Auth settings). An Apple ID
that already keeps another account is offered as a switch, not taken.

Deleting the account is the server's (`delete_my_account`, 0020): any evening
running ends, the login goes and the profile with it, and the evenings stay in
the boxes' totals owned by nobody — the hours a house spent at its box are its
own.

| Call | For |
|---|---|
| `dockPlace(secret:handle:)` | The box's place, found or made by whoever reads its code first, and the reader one of its people (0013, 0017); a phone's code that ran out is refused, never a new box (0025) |
| `startOrJoin(place:source:)` | The phone went in: join the box's open evening, or open it |
| `endSession(_:)` | The phone came out. Returns the minutes credited, capped |
| `memberCount(of:)` | How many are in the evening — a number from `gathering_count` (0023), never who |
| `summary(of:)` | The box's whole life: evenings, hours together, its stage |
| `myEvenings()` | Your own evenings, as days |
| `saveActivityToken`, `startActivityRemotely`, `saveLiveActivity` | The Live Activity's pushes (0015, 0016) |
| `note(_:place:detail:)` | A moment setup or the box went wrong, or the box's hello (0021). Write-only, rate-limited, never waited on |

**Notes and the pilot.** `Note` is a fixed list: pairing heard or not heard,
a card that didn't go through, the camera or Bluetooth refused, the lock
screen ring off, and the box's `hello` (restarts, uptime, reset reason,
firmware) passed up by a phone. `NoteLog` sends a state once a day, a hello
hourly unless the box restarted, and anything that happened every time.
Settings' "What we can see" says so. Nobody's client can read them back; the
`ops` schema adds the pilot up per box — `ops.box_health`, `ops.box_weeks`,
`ops.retention`, `ops.start_hours`, `ops.problems` — from the SQL Editor.

---

## State

One `AppState` on the environment. It holds the evening (`session`,
`gathering`, `memberCount`, `startedAt`), the boxes (`boxPlaces` in the order they
were met, `lastBox`, `boxSummaries`; `boxPlace` is the one Home leads with), your
evenings (`evenings`, `eveningTotal`), and the two things that surface over
Home: `justEnded` (screen 8) and `closedForYou` (screen 13).

`load()` runs at launch and on every return to the foreground. It makes the
account if there isn't one, reconciles what the phone thinks is running with
what the database says (`Reconciliation`), and runs the foreground check
(below). A failed read keeps what was known: offline is not "nothing is
running".

Anything a person asked for that didn't go through — a rename, keeping their
days, deleting the account, a card that couldn't be read from a link — sets
`banner`, which `RootView` shows as a line at the top for four seconds.

---

## Screens

| # | Screen | View | |
|---|---|---|---|
| 0 | Splash | `SplashView` | over everything, on its own clock |
| 2 | Home — the box, your sky, your week | `HomeView` | root |
| 2a | Meet your box | `HomeView`, no box yet | root |
| 2b | Scan the card — the camera, then pairing | `ScanView` | full screen, from 2a |
| 6 | In the box — with others, or alone | `SessionView` | root while live |
| 8 | The receipt | `SessionEndView` | root, once, after an evening |
| 8a | What would you like the time for? — then the note, offered | `ReasonSheet` | sheet over Home, once, after a receipt that counted |
| 13 | We closed this one for you | `AutoClosedView` | sheet over Home |
| 16 | Settings — anything to fix first, your boxes, keeping your evenings, how it works, privacy, deleting the account | `SettingsView` | push |
| 16a | One box — what it has become, its radio, its name, another phone, Forget | `BoxView` | push from 16 |
| 16b | The box's code, for another phone to scan | `BoxCodeSheet` | sheet from 16a, "Show its code" |
| 16b | Privacy — what we can see | `PrivacyView` | push from 16 |
| 16c | What it's for — the reason, what it has had, the note, change or clear | `ReasonView` | push from 16, or from Home's headline |
| — | No network on the first launch | `UnreachableView` | root |
| 7 | Lock screen, Dynamic Island, Watch | Live Activity | `ReclaimWidgets` |

There is no button that starts an evening, no tab bar, and no End: the box is
the only switch. `scripts/shape.sh` fails any call that starts one from
anywhere but the box's radio.

**Words.** The code says *evening*; a person never reads it. What's counted is
a day with fifteen minutes in the box, at any hour, so the copy says *days*
and *today* — "38 days, since July.", "Today counts." — and never *evening*
or *tonight*. (`time.evening` is the part of the day, beside morning and
afternoon, and stays.)

**Home** centres on the evening mark, a sky: a star for every evening you've
had, your first at the centre and each after it further out, in places your
account decides and nothing moves (`EveningMarkLayout`). Today's is the
newest — an outline until today has counted, then filled. While it waits, a
ring breathes out from it, and the line below names the box: *Put your phone
in The Harbor.* Once today counts, the ring stops and the line says *Today
counts.* — nothing on Home asks for anything after that. Tapping today's star
opens a short sheet saying what it is (`StarSheet`); it explains and starts
nothing, because there is no button that starts an evening. The sky is the
largest thing on the screen. The week is in it rather than beside it: this
week's stars, the newest before today's, are drawn in ink, and the line under
the sky says them first — *Four this week, 36 since September.* — so Home only
ever draws days that counted, never a row with gaps in it. Above the sky, quietly,
the box this phone was last at; under it, the part of the day.

**What a box becomes.** Every box has a stage, from the days it has kept —
any phone, fifteen minutes, so one person on their own moves it exactly as a
family does: *on its way*, then **broken in** at 7 days, **settled in** at 30,
**seasoned** at 100 and **part of the house** at 365 (`app.place_stage`,
0022). It only goes forward. The box's page (16a) leads with it, on a track
through all four with no count to the next; `BoxStage.days` draws the track
and `scripts/shape.sh` checks it against the migration.

What each box has kept is on its page in Settings (16a), not Home: the long
view isn't the reason to set the phone down tonight. The ring is the lock
screen's; the mark is Home's, and the receipt is where tonight's star joins
it. Nothing claims a
number before the database has said one.

An unnamed box goes by The Harbor, The Cove or The Mooring, in the order the
house met them. The first phone to read it writes that name down, so every
phone calls it the same thing; renaming is Settings.

**The receipt** says when, how long, with how many and where, then your sky
with today's star landing in it — never the box's own count beside yours,
which read as two numbers that disagreed. Out again within a minute, there is
no receipt (`EveningLanding.earnsAReceipt`): the time is kept, but "No
minutes, all yours." isn't a moment. **The evening screen** is rarely seen — a phone in
a hand that isn't charging has left the box — so it says where the evening
has got to, who's there and since when, and that the evening ends when the
phone comes out. A box the app can't name is left unnamed: the receipt drops
its *At …* line and the lock screen says only since when, rather than a name
for a box that doesn't exist.

---

## What it's for

One question, asked once (screen 8a): *What would you like the time for?*
The kids, each other, a book, being outside, better sleep, making something,
some quiet, or their own words. It comes after the receipt of a day that
counted — the first ever, or for someone who had days already, their next —
never at pairing, which stays the only setup. "Not now" is an answer: nothing
changes and it isn't asked again; Settings keeps a "What it's for" row
(screen 16c) where it can be chosen, changed or cleared at any time.

`Reason` (ReclaimKit) is what they **said**, never what happened, so every
line says *for*, never *with*: Home's headline *Some time for the kids.*
(without a reason, *Some time back.*), with *It starts when your phone goes
in.* under it; *Today counts, for the kids.*; the receipt's *An hour and
twenty minutes back, for the kids.*, or together, the count as before and
*The kids, you said.* under it; and on its page, *23 days for the kids, since
October, and 41 hours back in all* — from your own sessions since it was
chosen. Their own words are kept as typed, but for where a capital stands:
*The garden* reads *for the garden* mid-sentence, and *the garden* opens a
line as *The garden*; a name keeps its capital. It lives in this phone's
defaults and nowhere else: never sent, never shown to anyone at the box, and
never on a lock screen — not the Live Activity's, which the room can see, nor
the note's, which anyone near the phone can (`scripts/shape.sh`). A new phone
doesn't carry it.

**The note.** Offered once a reason is kept, with a sample of what it would
say, and asked of iOS only on *Yes, once a day* (alerts: no sound, no badge).
`NudgeSchedule` sets its time from the box — fifteen minutes before the
median time your phone went in over the last fourteen days that counted,
kept between seven and a quarter to ten — and plans a week ahead each time
the evenings are read. Never on a day that already counts; today's is taken
back the moment a phone goes in (`adopt`). Someone who stops opening the app
gets a week of them and then nothing. It has no title, so iOS shows the
app's name, and it says "the box" and nothing more — *Take some time back,
whenever you like. There's room in the box.* — the same two lines, day about,
for everyone (`nudge.lines`). Only `Reclaim/Entry/Nudges.swift`
touches notifications. In code it's a *nudge*: `Note` is the diagnostics log.

## The box

`docs/DOCK.md` has the hardware and the protocol. In the app:

**Meeting it.** The box's code (`/p/<secret>`, printed on the card that comes
with it) is read by the app's own scanner (screen 2b, "Scan the card" on
Home), or by the Camera app, which opens the app through Associated Domains.
With the app not installed the
same link is a page saying to get it and scan the card from inside (`links/`). Either,
read first, finds or makes the box's place and makes this phone one of its
people; the app then listens for the box the card names (`?b=`, the box's
radio name, printed at the factory) and keeps it the moment it's heard — or,
for a card that names none, listens three seconds and keeps the closest
(`Box.closest`) — on every read, so a box whose board was swapped under the
same card is found again. The scanner shows those seconds:
*Listening for your box.*, *There it is.* — or *Not hearing it yet*
and a retry. The code starts nothing. The slots had NFC tags until
2026-11-10 that started an evening; no box has them, and their links
(`/p/<secret>/<slot>`, `/d/…`) open nothing.

**Another phone, without the card.** Anyone in a box can show its code on
their screen (16a, "Show its code"), and a second phone scans it there
exactly as it would the card: the same link, its secret made fresh by the
server each time the sheet opens (`box_code`, migration 0025) and good for an
hour. It names the box (`?b=`) when this launch read a card that did; without
that, the other phone, standing beside it, pairs with the closest. A code that
has run out pairs no one — the scanner says *That code has run out.* — and,
the point of 0025, never makes a new box: `dock_place` makes one from any
secret it doesn't know, which is how a card works on its first scan, so every
code's hash is kept after it expires. The card stays the box's standing key.

**In.** The box notifies every connected phone that a slot filled. Each asks
itself whether that was it (`Box.isThisPhone`: it has just started charging,
and the box is close), and the one that was starts the evening at the box's
place. iOS won't let a background app start a Live Activity, so the phone
asks the server to start it by push.

**Out.** A slot empties, and stays empty for three seconds — the box rides
out a charger cutting its ports as another phone plugs in, and a full phone
trickling. Every phone in the box hears it, and the ones still charging
weren't it: they carry on without a flicker. The one that isn't waits
`Box.outGrace` — five seconds, room to put a slipped phone back — counting
down on its lock screen and in the app (`AppState.leaving`, "Ending in
0:04"), and ends its evening at zero unless it's back in a slot.
The same countdown starts on a return to the foreground, for a phone whose
wake was missed: in a hand and not charging is out. An evening nobody ended — a phone left in overnight — is closed by the
server at three hours, and screen 13 says so once.

---

## The Live Activity

Started by the app when it's awake, or by push when the box started the
evening in the background (`start-live-activity`, migration 0015). Ended by the
app when the phone comes out, and by the server for an evening it closed.
Its stale date is the server's cap (`AutoClosed.cap`), so if that closing push
never arrives the face still goes quiet at three hours and says *"Closed at
three hours. It still counts."* rather than charging an evening that's over.

```swift
struct ContentState: Codable, Hashable {
    var startedAt: Date
    var memberCount: Int
    var placeName: String?   // nil: the box isn't named at all
    var stage: Int           // 0–4, the ring's segments
}
```

Lock screen: the ring-and-dot mark, its step's line (*"Settling in."*,
*"Today counts."*…) alone or together, and under it *"The Kitchen Table · since
7:27"* alone or *"Three of you · since 7:27"* together — the same shape as the
evening screen and the wrist.
**No ticking digits and nothing to press.**

**The evening charges.** The ring is four segments, full at fifteen minutes,
half an hour, an hour and an hour and a half, and then it holds. A light joins
it for each person in the box, and the mark warms from the hour. It only
fills. Nothing creeps — the ring changes four times in an evening, each step
pushed by the server (`charge-live-activities`, once a minute, migration
0016), because the phone is asleep in the box when it happens.

Watch (iOS 18, watchOS 11): the same activity in the Smart Stack — the ring,
a headline for its step (*"Settling in."*, *"Today counts."*, *"Unwinding."*,
*"Present."*, *"Recharged."*) and *"Three of you · since 7:27"*.

---

## Copy

Every user-facing string lives in `copy/strings.json`, keyed `screen.element`,
bundled with the app. **Never hardcode a user-facing string in a view.**

```swift
Text(t("home.counted"))   // "Today counts."
```

---

## Testing

`ReclaimKit/Tests` covers what's decided in Swift: the protocol's bytes and
events, "was it me", pairing by the closest dock, the links, the ring's steps,
the receipt's landing, reconciliation, formatting and copy. The database owns
the invariants — one live session per person, one open gathering per place,
crediting at the cap — and `supabase/tests/` executes them. Don't re-implement
those client-side; let the call fail.

The simulator has no camera and no Bluetooth. The **Reclaim (Sample data)**
scheme stands in for the box (`reclaim://box/in`, `reclaim://box/out`);
scanning a card, the radio and the Live Activity's pushes need a real iPhone.

---

## Shipping

**A TestFlight build.** `scripts/generate.sh`, then archive the **Reclaim**
scheme for Any iOS Device — Product → Archive, or

```sh
xcodebuild archive -scheme Reclaim -destination 'generic/platform=iOS' \
  -archivePath Reclaim.xcarchive -allowProvisioningUpdates
```

— and in the Organizer, Distribute App → App Store Connect. The build number
is the number of commits behind `HEAD`, so a second upload needs a new commit;
nobody bumps it by hand (`scripts/generate.sh`, CLAUDE.md). Signing is
automatic in both targets (`project.yml` says why no identity is set). The
upload needs nothing else: an opaque 1024 icon (a placeholder until there's a
designed one, `scripts/placeholder-icon.swift`), a privacy manifest in the app
and the widget, `ITSAppUsesNonExemptEncryption: false`, iPhone only, portrait.

**The link site.** `links/` is the website a box's code opens: the
`apple-app-site-association` that lets `/p/*` and `/i/*` open the app, and a
page for a phone without it. It is the Vercel project **haven-links**, with
`links` as its Root Directory so nothing else in the repository is served. A
push builds a preview; the testing address, **haven-links-lime.vercel.app**, is
production, so a change to `links/` is live only once its deployment is
promoted. (`haven-links.vercel.app` is someone else's.) Phones cache the
association for days, apart from the app, which is why the site claims every
path up front. To see what Apple sees:

```sh
curl -sS https://app-site-association.cdn-apple.com/a/v1/haven-links-lime.vercel.app
```

Printed cards carry the domain for good: a card printed now opens the testing
address for as long as it exists.
