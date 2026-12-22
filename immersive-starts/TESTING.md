# Testing Immersive Starts 1.0.0

## 1.0.8

Pit Lane Starts (rmdesigns.pit-lane-start). With **All AI cars stall** on and an AI pit lane starter (Grand Prix:
AI Driver From the Pit Lane): when the start lights begin the log should say `car N: sent to pit status 9 before the
start by another add-on: a pit lane start, left out of Immersive Starts (its start hold dropped)`, that car must not
stall in the queue, and Pit Lane Starts' queue and green light work as before. Then **Your car doesn't start** +
**Grand Prix: Your Car** = Pit Lane Start, formation lap on, box when told: as the start lights begin, `Problem Fixed`
/ `The car will start from the pit lane.` shows and Pit Lane Starts takes your car to the queue; no retirement.

## 1.0.6

One alert card for every overlay: a single HUD editor row ("Immersive Starts Alerts", hud/alerts.json, always composed) instead of a
Nexus row and a Broadcast row. The card is drawn only while the game's alerts are hidden (Nexus Hub with its popup
on, or the F1 Broadcast Overlay); otherwise the row is inert (the editor still shows its preview) and the alerts are
the game's toasts. Hide it in the HUD editor to turn the card off. Check: one row in the HUD editor, the same card
with either overlay.

## 1.0.5

The alert card is a real HUD element now, in the F1TV race control style (navy panel with a sheen, red "!" badge,
upper-case F1 Display type read from the overlay addon's own fonts folder). hud/alerts_nexus.json and
hud/alerts_broadcast.json add a row to the game's HUD editor ("Immersive Starts Alerts (Nexus)" / "(Broadcast)"), each only while
that overlay addon is on, so without Nexus Hub or the F1 Broadcast Overlay nothing is added and alerts are the game's
toasts. Left at its default place the card follows the overlay (under Nexus's popup / under Race Control and
Incident); moved in the HUD editor, it stays where it was put. The editor shows a sample card. Check: the build
log lists the slot; the HUD editor row is there with a preview; moving/resizing/opacity/switching off works; the
log says "alert card: paint on, F1 fonts loaded" and "alerts: own HUD card under ...".

## 1.0.4

F1 Broadcast Overlay (swofty.f1-broadcast-overlay): it hides the game's race HUD notifications (its log: "stock HUD
hidden: ... notifications ..."), so the game toasts didn't show. While its DLL is loaded (and Nexus Hub's popup isn't
in use) alerts are drawn as our own card, centred below its Race Control and Incident boxes, read from its HUD editor
slots so the card follows them if they're moved. Test: with the Broadcast Overlay on, trigger an alert and check the
card sits below Race Control / Incident without covering them.

## 1.0.3

Nexus Hub (nexus.banners): while its DLL is loaded and its Notification Popup is on (note_on=1 in
<game>\swofty/nexus_banners.cfg), every alert is drawn as our own card just below Nexus's popup box (its note_x,
note_y, note_size; read again at most once a second, so moving it on the Nexus page moves our card), instead of the
game's HUD toast. Without Nexus Hub, or with its popup off, alerts are the game's toast as before. Test: with Nexus
on, trigger an alert (e.g. the test switches) and check the card sits under Nexus's cards, centred, red edge, fading
in and out; then turn Nexus's popup off and check the game toast is back.

First check the log has `[immersive-starts] loaded 1.0.0` and no `immersive_starts.dll dropped` line. The did not
start, stall and slow getaway sliders should go from 0 to 10 in 0.1 steps (defaults 1, 0.2 and 5; set them again if
they kept an old value).

## 0. Retirement messages

With **AI issues every race** on: when the formation lap ends, a race notification should say `<driver> - DID NOT
START` with the reason underneath (log: `message "... did not start: ..."`). With the formation lap off it comes at
lights out. Turn **Retirement Messages** off and it should not show.

Turn on **Log starts (testing)** for every test, and send the launcher log afterwards.

## 1. AI issues

Settings: **AI issues every race** on. Run a short race with the formation lap on.

- The log names one AI car each that won't start, stalls and gets away slowly.
- The DNS car should go to its garage a few seconds after the race loads (log: `to its garage, retired at lights
  out`, then `put in its garage`) and not do the formation lap. It stays in the garage; it is retired when the formation lap ends
  (log: `formation lap over (... every other car has stood still ...)`), and the start lights should
  come on a few seconds after everyone else has parked.
- With the log on, its position is written every 2 s (`car N at (x, y, z)`): if it moves, the log shows when.
- At the end of the formation lap its grid box should stay empty. The log shows each move of the game's it stopped
  (`placement "..." dropped` / `teleport "..." dropped`). Do the start lights still come on?
- It must not take the start. If the game sets it running again, the log says `back in the race (...): retired again`.
- Car 22 (the safety car) should no longer be picked.
- Watch the stalled and slow cars at lights out: are they held? (The AI controller hook didn't fire in the 0.1.1
  test, so only the start lock holds them.)
- At lights out the stalled car should sit for several seconds, and the slow car should be a little late.
- Check the log's `lights out (AI hook ..., game tick ...)` line: both should say `seen`.

## 1b. All AI cars stall

Settings: **All AI cars stall** on (the other test switches off). At lights out every AI car should sit for 4 to 9
seconds while you drive away; each one moves off when its time is up.

## 1c. Red flag restart

After a red flag the restart should have no stalls, and no STALLED message for you: the log says `restart after a red flag (lap N): no new
stalls or failures`, and the cars that didn't start stay in their garages.

## 2. Formation lap off

Same as 1 with the formation lap off. The DNS car should be retired as the first light comes on.

## 3. Your car stalls

Settings: **Your car stalls** on. At lights out you should get STALLED and be held for 4 to 9 seconds, even with
full throttle. Then the car should drive normally.

## 4. Your car doesn't start

Settings: **Affects Player Car** and **Your car doesn't start** on, formation lap on.

a) **Box.** As the formation lap starts you should get `Power unit problem` / `Box this lap to retire the car.`
   (log: `on the formation lap: box to retire the car`), and the car slowly loses power. Drive into the pit lane.
   You should no longer be put back on track (log: `illegal pit entry(...)` and/or `reset car to track(...)` with
   `your car, boxing to retire: skipped`). If you still are, the log lists every move of your car while the box
   call is on (`your car (box call on): teleport "..."`): send it. At the pit entry the log should say `given pit
   status 0 -> 2 (in the pit lane)`: the game should drive you to your box, and the crew should stay in the garage (log: `the crew's call-out kept back`, then
   `the pit crews are held still`). The crew should not move
   before the fade. 30 s after lights out the log says `car 21: put in its garage`; with an addon that lets you
   watch on, the crews should then go on normally:
   no tyre change. In the box, `Retiring car after lights out` should stay on screen until the lights go out
   (log: `in its box, waiting for lights out`).
   The log should say `boxed (pit status N)`. Does the game take you to your box, or past it to the pit exit? In
   the box you should stay there (log: `pit status 4 -> N refused: it stays in its box`). Does the start still
   come (log: `formation lap over`)? Are you moved back to the grid (log: `placement ... dropped: it stays in the
   pit lane`)? At lights out you should be retired (log: `retired in the pits at lights out`) with no part wear.

b) **Ignore the call.** Same, but stay out and line up on the grid (log: `stayed out and went to the grid`). The
   race starts; 15 to 35 s later you get `Power unit problem - RETIRED` and are retired (log: `the <part> fails ...
   (wear N -> 1)`). In a career, check the part shows full wear in the power unit menu.

c) **Formation lap off.** The problem shows at the first start light, the part fails on lap 1, and the log says
   `no part wear`.

d) **Ferrari Mode.** With Immersive Pitstops installed and its Ferrari Mode on (Light or Full), driving a Ferrari:
   the log should say `immersive pitstops: Ferrari Mode linked` at load. On the formation lap you should get
   `Losing Power` / `We Are Checking` and no box call (log: `Ferrari Mode: "we are checking", no box call`). Boxing
   anyway still retires you in the pits; going to the grid gives the first-lap failure with full wear. In any
   other car, or with Ferrari Mode off, the normal box call shows.
   With the formation lap off, the same `Losing Power` / `We Are Checking` shows at the first start light.
   Also try a restarted race: your car should still be picked (no `your car isn't known` line).
