# Where we left off

**2026-12-13: v0.6.14 released** (zip sha256 d6bbf85ff76f60b7d7bba3e020756e2ca4836ecf225b896b7167f41a482efe87), on the owner's go:
the car driver and leaving people behind (entry below). Update path 0.6.13 -> 0.6.14 checked on install_test (setup
done, --verify-helpers 0). HONK / GET OUT still not bot-confirmed end to end; no real two-PC session for this one yet.
After the release: install.ps1 warns at the end when Windows 11 Smart App Control is on (registry
CI\Policy VerifiedAndReputablePolicyState 1; it blocks the unsigned mod on Play with 0x11C7), and README install
step 5 says how to turn it off. On the owner's go, the new install.ps1 replaced the one on v0.6.14 (the one-click
.cmd downloads it from the latest release; sha256 9cde27ac...), and main was fast-forwarded to sicks/lockstep-v2,
so the repo's front page shows this README instead of the legacy one. Keep main in step with the release branch.

**2026-12-13 (night): the car belongs to whoever gets in first; drivers can leave people behind. Released in v0.6.14.**
Owner asked: P2 gets in the car, has full control (start, honk,
floor it, get out) and can drive off without P1 ("a troll, but seamless").
- Driver (ls_safe.h): the first living player inside the car drives (ls_safe driver(): seat kind Car, inside, earliest
  `since`). While someone drives, the lead is theirs (set_leader), so the game's own car menu (car-logic.df, minimenu:
  START THE CAR / HONK / GET OUT, then FLOOR IT) reads their pad as `player .actioncmd@`. The car's timer runs as the
  driver (mission_game.h thing_timer -> lsrooms::as_driver). Its menu lines (msgtickxy -> _float_text at 0x49833a) are
  tagged with the driver's seat and drawn only on the driver's screen (ls_rooms.h xymsg_text / hide_particles).
  The driver's camera follows the car; their overlay says YOU'RE DRIVING + who is still out (ls_menu.h kind 4).
- Others: USE within 48 px of the driven car gets them in as passengers. Toasts on the other PCs: PLAYER n STARTED THE
  CAR!, PLAYER n IS DRIVING OFF! (the driveout word 0x4a3670, redirected).
- Driving off: the car reaches the map's edge (0x4bcb4a posts 0x1b, ls_safe post_car_end): leave(true). Everyone still
  out and not at an exit is LEFT BEHIND: the game's blurb, _game_chara_decruit (TEAM_STATUS_GOOD_LEFT), their seat's
  survivor slot cleared, toasts (DROVE OFF WITHOUT YOU / YOU LEFT PLAYER n BEHIND). Exit-safe players come along.
- A left-behind player is like one whose survivor died: no vote, watching, and they take a free teammate when there
  is one. seats_frame (ls_net.h) now covers seat 0 (the host) too, the lead seat first (_cycle_set_buddy fills the
  lead's slot while that is empty, whoever asks), and only characters with a survivor on the map. The "you died" red
  flash no longer fires for a survivor that's gone rather than dead (ls_rooms.h flash_step).
- Old bug fixed on the way: thing_cyoa popped mission.vehicle@ as the car's address; it's the car's thing id (1).
  _vehicle 0x7ccd20 is the address. (The 'u' test step crashed the same way: "DEATH ERROR RISKY CODE".)
- Tests (bots, 2 PCs unless said): fixtures2, P2 gets in, starts, floors it, P1 left behind, 0 splits to 10800
  (car9). fixtures4 (spare teammates): P1 left behind at 4446 takes the AI teammate riding along at 4447, walks in as
  them at the next stop, 0 splits to 10800 (car11). A bot walked up and rode along as a passenger, 0 left behind.
  3 players (NEXT recipe): 0 splits to 10200. Menu moves: DRTC_TEST_DRIVE=90:D (D presses down, then USE) moved the
  selection (actioncmd 0x90 = DOWN|MOVE). Getting in stuns the survivor ~60 frames: no input polled until then.
  HONK/GET OUT weren't confirmed end to end: the bots' random USE starts the car first. A test seat that can't press
  USE on its own is the next step for that.
- Open: two rare splits. (1) car7: right after a door leave, P2's copy alone went into the game's Loot/Status/Gear
  screen and stayed there (split for good). Not reproduced in 3 reruns; nothing found that opens it on one copy
  (Start is stripped from pads, focus is pinned at the sync, our panel code needs the party session). (2) A GET OUT
  run split at 6237 (RNG plus zombie wander targets) right after P2 got back in, in rain. Not reproduced (each run
  has its own seed).
  Tools for the next time: every screen change in lockstep is now logged ("lockstep state: frame F: from -> to (popup),
  game callers", online.cpp ls_state_switch, always on), and DRTC_TEST_RNG_RING=1 keeps every game-thread RNG draw
  with its callers in a 1 MB ring that each copy writes to rng_ring.txt at its first split report (diff the two).
  A loop of GET OUT runs with the ring was started and stopped (owner said finish up); run it again to catch (2).
- Test switches added: DRTC_TEST_DRIVE=N[:D] (the driver, N frames after getting in, presses down D times then
  holds USE; its log lines show actioncmd, the pad, menu count/selection/ticks, car state and stun).

**2026-12-13: v0.6.13 released** (zip sha256 6b0dcd30e9348566452263f10afcfd7c3fb7af384cfc45780a0c845919e9a04b), on the owner's go:
separate rooms, the particle RNG, the leave-timing fix, each player's own sound, shake, flash and rain. Update path
0.6.12 -> 0.6.13 checked on install_test (setup done, --verify-helpers 0). No real two-PC session for this one yet.

**2026-12-13 (later): each player's own screen finished; splits in heavy rain heal now. Released in v0.6.13.**
- Splits that never healed (the important one). A heavy-rain test (DRTC_TEST_RAIN=3) split once at frame 4938 and
  stayed split: a correction every 65 frames, split again each time. Cause: the particles' update (_particles_update,
  in the game's update) draws from the game's RNG (rain splashing near someone, smoke, blood and guts bits, kicked
  things). Once the copies differ at all, their pools differ, and those draws push the game's numbers apart again
  after every correction (ls_sync copies things and the RNG, not particles). Reproduced: DRTC_TEST_PNUDGE=4900 on one
  copy (50 rain drops moved 1 px) with the old way (DRTC_TEST_PARTICLES_GAME_RNG=1): split at 4929, never healed
  (2237 split frames by 7200). Fix (lockstep.h install_particle_rng): the three _particles_update calls (0x47d180,
  0x46dae7, 0x487dfc) run on their own RNG word, the same seed on every copy at the sync. The same nudge now: 0
  splits. A nudged thing in heavy rain (DRTC_TEST_NUDGE=4500): corrected at 4504, 4 split frames, in sync after.
- Particles are simulation state but stay identical while the copies agree. DRTC_TEST_PDUMP: pools byte-identical at
  13 frames in heavy rain. DRTC_TEST_PDRAW (pool hashed before and after each draw; a particle made while drawing or
  off the game's thread): the draw only stamps +008 (the tick it was drawn; only the draw reads it), nothing made.
  Particle updates touch only particles, sounds, tile decals (_game_debris_try_drop) and _gnome_generic_explosion
  (particles and a sound only).
- The first split's own cause is still unknown (one heavy-rain run in about six). Ruled out: window size (the display
  lock keeps the game at 1280x720 on every copy), drawing, window events (the game acts only on focus and resize),
  the audio thread's RNG use (_babble_effect only reads the word, _dice is script-only). With the fix it heals.
- Leaving: lsnet::left_at[k] is set when the Leave arrives, to a frame still ahead, so for a few frames some copies
  knew and others didn't. ls_safe's present() (who counts for safe/lead), ls_rooms' roaming() and sound volume, and
  seats_frame read it as a flag; they now ask lsnet::gone(k, a frame every copy has the pads for). Test: 3 players in
  separate rooms, copy 3 dies (DRTC_TEST_CRASH=5200) alone in room 1: dropped at 5204, the other two 0 splits to 7200.
- Sound volume per player: _thing_vol 0x44fb00 and _pos_vol 0x44fb70 give how loud a spot is at the nearest living
  player in its room (or the camera), the same on every copy (synced positions only), so a fight near any player is
  made, not only near the leader's camera. Each PC then turns each new sound to its own screen at the walking frame's
  _sound_effects_post_all (its own volume over the shared one, up to x4).
- Camera shake and the red death flash per PC: _main_rumble_camera 0x477870 keeps the game's shake numbers as they
  were (the camera's jitter draws from the game's RNG) and also adds to this PC's own shake when it is its player's
  (or its room's); lsview adds that to its own camera. The flash (0x9d629c) shows on the dying player's PC only.
- Rain for a player outdoors while the leader is indoors: the game spawns rain only while the shown room is outdoors.
  Now, at the walking frame's sound post on every copy alike, if the lowest-seat roaming player is in room 0 and the
  shown room isn't, the game's own rule and count spawn drops around that player (view, map and camera swapped for
  _rain_particle 0x445d30). Screenshot: leader in the store, P2 on the street in heavy rain. Limits: those drops'
  splash sounds are silent (pos_vol is 0 off the shown map); one outdoor player gets rain around them.
- Fast Text with different settings per PC (host on, guest off): 31 votes, 5 locations, 0 splits.
- Test switches (TEST ONLY): DRTC_TEST_RAIN=v (the weather's rain every walking frame), DRTC_TEST_PNUDGE=frame,
  DRTC_TEST_PARTICLES_GAME_RNG=1, DRTC_TEST_PDUMP="F/F..." with DRTC_TEST_PDUMP_DIR, DRTC_TEST_PDRAW=1,
  DRTC_TEST_FAST_TEXT=0|1, DRTC_TEST_FAST_TEXT_OWN=1. ls_safe's log lines can be 600 characters.
- Regression after the RNG change (runs now go other ways than before, the same on every copy): 3 players in
  separate rooms, 0 splits to 10200; lobby -> run -> safe door and edges -> locations 1 and 2 -> car, 0 splits to 10200.

**2026-12-13: separate rooms, unreleased (branch sicks/lockstep-v2).** The owner asked: anyone goes into any room on
their own, nobody tied to P1. Done in src/online/ls_rooms.h (DRTC_LS_ONE_ROOM=1: the game's own way).
- How: every room is simulated every frame anyway (_game_update_things). While a non-leader player's own survivor is
  updated, and while a thing in a room other than the shown one that a player is in is updated, that player is made
  the leader for the update: _leader 0x9e223c, the leader's character 0x9e2238 (else _human_update hands the leader
  slot back to the old leader's survivor), _game.view 0x9d6294, the camera. All put back right after. It hooks in
  through mission_game.h's with_owner (actor_event, thing_timer, follow_link), which now has a lockstep branch first.
  Doors then work the game's own way for anyone: the room behind is made, its leave/enter scripts run. It reads only
  synced state at the same points of the frame, so it is the same frame on every copy.
- The door's room switch (call at 0x454c44 in _game_follow_link -> switch_map): in a swap the game's own switch runs,
  then the shown room's particles and lighting go back.
- Drawing: each PC draws its own player's room (lsview -> draw_begin swaps view, _map_select and lighting for the
  draw). Lighting = all of _game_update_lighting's state (0x9d62b8..+0xb8, and _timelight 0x7d1d40..0x7d2000 with
  the time-of-day keys _tl), kept per room when the game sets it, worked out for the time now when drawn. Checked: a
  non-leader's interior gets the same numbers as the leader's native interior at the same moment.
- Fixed on the way: the light cache first missed _tl, so a non-leader's door left the street lit with that room's
  keys. Dynamic light (flashlights, fire, car lights) is cleared each frame only in the shown room (0x457649
  _map_reset_dynamic_light on _curmap), so lights piled up in other rooms (lit flat). reset_lights clears every
  player's room too (drawing only, nothing in the simulation reads it).
- Sounds and particles: each PC hears and sees only the room it draws. Particles are tagged with the shown room when
  made (0x41f5b4/0x41f8c0 -> _particle_new) and other rooms' are skipped while drawing. Sounds are tagged with the room
  of the thing whose update made them (0x4090cd/0x40911b -> _new_effect_ex); other rooms' new sounds go silent at the
  walking frame's _sound_effects_post_all (0x4577d2).
- Health: a survivor's +0x254 is NOT alive/dead. _human_add_health sets it to (health > 1); it counts down while
  they bleed at 1 health. Dead = _human_is_dead 0x45d0f0 (character +0x140 <= 0). ls_safe's alive() used +0x254, so a
  bleeding player counted as dead ("everyone living is safe" could go without them); in rooms the game's follower AI
  then pulled them to the leader. alive() and roaming() use _human_is_dead now.
- A dead player sees where they fell for 2 s, then the shared camera (as when safe).
- Known limits: event screens show the shared view. (Rain outdoors and sound volume: done later the same day, above.)
- Tests, all 0 splits: 2 players (P2 into the store, later P1 into rooms 2 and 4: lighting numbers match); 3 players
  in 3 rooms at once; the lead passing to a player in another room (the view follows); leaving a location with
  players in different rooms (moved to the leader's room); death in a room nobody watches (the body stays, the dead
  player then watches the leader); bleeding in a room (stays in control); bots wandering through doors on their own;
  lobby -> new run -> safe -> car regression.
- Test switches (TEST ONLY): DRTC_TEST_DOOR_WALK="[L.]F,seat[:nth][,...]" (that seat walks into its nth nearest door
  at walking frame F of location L; waits until out of the car; the push pauses while a menu is up),
  DRTC_TEST_ROOM_LOG=1 (every second: view, lead, each player's room, position, health and swaps, sounds muted,
  particles hidden; every 2 s per PC: the lighting it draws with), DRTC_TEST_HURT="L.F,seat,damage[/...]" (_human_hit).
- Bench recipe (3 copies, ~190 s): 1:DRTC_LS_NET_START=25000, 1:DRTC_LS_NET_PLAYERS=3, 1:DRTC_LS_FIXTURE=<fixtures4>;
  every copy DRTC_LS_BOT=1, DRTC_LS_TEST_SAFE=0.200:1,0.200:2,0.200:3,1.1:1n,1.1:2n,1.1:3n (on to location 1, a
  street with a store, walking from frame ~4748), DRTC_TEST_DOOR_WALK=1.300,2,1.300,3:1, DRTC_TEST_ROOM_LOG=1. Bots
  open the car menu at random (shared, as before). Screenshot "t" times run a few seconds ahead of the log's ticks.

**2026-12-12: v0.6.12 released** (zip sha256 5b9e069f55155e64999161fc929148606c0f4a2267ac7bb048cb517eb43100dd), on the owner's go. Fast Text with different settings per PC still untested.

**2026-12-12 (later), still unreleased, branch sicks/lockstep-v2.** Stopped here on the owner's request.
- Late joiner's own survivor works (9ed4c0e: team 2 -> 3 in the bench). Pause menu INVITE FRIENDS (host), JOINING SOON
  for a late joiner, a guest's INVITE FRIENDS is a greyed HOST INVITES (it was a dead end), no upgrade warning/merge
  on joining in lockstep (the run uses the host's unlocks anyway; README says so), lobby lines on dark pills, overlay
  text centred for real (the runtime's glyph plotter draws ~8/9 of _glyphs_w; text is centred on its y), README
  steps and pictures redone.
- Fast Text (_settings+0x18 = 0xa10398, per PC): typing went 10 letters a frame or 1, so the same A press finished
  the text on one PC and turned the page on another. Now the run uses the host's (GO is 9 bytes, byte 8), swapped in
  by lsinput::enter at the sync, own value back at leave, an options save in a run writes the player's own.
  Checked only that a 2-copy run still starts and stays in sync; NOT yet tested with different Fast Text per PC
  (next: set 0xa10398 differently on two copies, e.g. a DRTC_TEST_ switch, run events with MORE pages, 0 splits).
- Checked fine: game over -> both back in the lobby, mode kept; a minimized guest keeps the run at 60 fps
  (DRTC_TEST_MINIMIZE); 3-player bad-network bench (50 ms, 40 ms jitter, 5% loss) 0 splits. Its low fps was this PC
  being busy (the owner was playing CS2), not the net code: a no-lag control was just as slow.
- Ideas not done: host migration (comparable co-op games end the run when the host leaves), separate rooms (owner's
  call), mouse aim (not in the base game either).

**2026-12-12: after v0.6.11 (not released; branch sicks/lockstep-v2 up to 46b65f3).** Release notes must mention the
data fix below (the shared run used to overwrite every player's own third save slot).
- Menus (03c0e72): the game's hover highlight and hand follow this PC's mouse (_cursor_timeout 0x4d1340, _mouse_state
  and _mouse hold our own pointer while our screen draws, and go back before the next frame).
- Controls (b583af9, 9489c63): every copy uses the game's default bindings table in a run; each player's own bindings
  (keys, Moki's mouse buttons, controller buttons, deadzone per axis) make their pad. A guest with other bindings
  split the run before (26 splits in 2400 frames, now 0). Space confirms in menus only.
- Connection loss (1a68140): the host drops a silent/closed player at the first frame it lacks their pad, resends
  their last 24 pads, then a Leave, so every copy stops them at the same frame; their survivor stays with the team.
  Effective patience is 15 s (the main mod's heartbeat closes a silent peer then). WAITING FOR PLAYER N overlay after
  1 s; toasts when someone leaves/drops; after a stall over 100 ms the frame clock restarts from now (no catch-up race).
- Drop-in (d78d9d3, 9ed4c0e): a friend who joins while the run is on waits at their title (THE RUN IS ALREADY ON,
  greyed JOINING SOON button). The run's save hook (call at 0x4423f6 -> strbuf_open) marks the frame the game saves;
  if the host's pad that frame has Regroup (bit 22: someone waiting), every copy stops there and everyone loads the
  host's save (~0.5 s). Players get their survivors back by name; a newcomer takes a free teammate, or, while the
  team has fewer survivors than players, their own lobby character is recruited on frame 2 (start-game1's recruit
  steps as our own word dr-ls-recruit: game-start.df's words are gone once a saved run loads, and the script's
  if/then only works inside a defined word). A save on the run's end screen (no one alive) never regroups.
- Reconnect: a guest that loses the host stays in the Steam lobby and reconnects every 3 s for up to 60 s, then comes
  back in at the next save with its survivor. A copy loads only once its title has settled (queue 0xa1163c empty,
  500 ms at the title): loading over leftover main events split the run.
- DATA FIX: saveslot! (0x494ec0) clamped any slot above 2 to 2 (cmp al,2 at 0x494ecf), so the shared run (slot 7)
  wrote over each player's own slot 2 file ("third slot"), and saved-run loads read each guest's own 2.save. Patched
  to 0-7; the shared run is now 7.save/7.slot.
- "Press START to JOIN!" off during online runs (0x45d5c7 je -> jmp). The host's private pause menu has INVITE FRIENDS
  (Steam's invite dialog; overlay off: the friend code to the clipboard).
- Font: a colon drops out in lowercase overlay lines (uppercase ones like MODE: NORMAL are fine): use dashes.
- Test switches: DRTC_TEST_BINDS/_BINDS_SET/_OLD_BINDS/_KEYS/_SAVE_OPTIONS (controls), DRTC_TEST_STALL/_CRASH/_NOTE
  (connection loss), DRTC_FAKE_INVITE_AFTER_MS (fake Steam takes invites late), DRTC_LS_TEST_GOD (every copy: the
  team can't be hurt, so bots reach a road save).
- Bench recipe, late joiner (3 copies, ~160 s): 1:DRTC_TEST_HOST_START=20000, 1:DRTC_LS_TEST_MODE=normal,
  2/3:DRTC_LS_TEST_READY=8000, 3:DRTC_FAKE_INVITE_AFTER_MS=39500, every copy DRTC_LS_BOT=1,
  DRTC_LS_TEST_SAFE=0.400:1,0.400:2, DRTC_LS_TEST_GOD=1. Result: regroup at the save near frame 2417, team 2 -> 3
  (the joiner's own character), player 3 takes it at the first walking frame, 0 splits over 6000 frames.
  Frozen guest: 2:DRTC_TEST_STALL=3500:20000 ("frame:ms") -> dropped, reconnects, back in at the next save, 0 splits.
- Next ideas: host migration (every copy has the whole state), separate rooms (see 2026-12-09 below), vsync pacing.

**2026-12-09 (later): rooms.** The owner reported (their split v0.6.9 game): P1's camera followed P2, P1's survivor
vanished, P1 couldn't go through a door. P1's log: "player 1 is safe (door) at 230.8,271.8 room 1" then "the lead goes
to player 2": the first location's door out is a safe zone; P1 became a spectator. Working as built, but confusing.
- Found while checking: the engine DOES run survivors in rooms that aren't shown (DRTC_TEST_ROOM="F,seat,room" in
  ls_safe.h moves a seat there at walking frame F and logs view/rooms every 30 frames: P2 walked around room 0 and back
  through the door with the view on room 1, 0 splits). But each screen draws only the shown room (0x9d6294):
  lsview::mine() needs my room == the view, so a player in another room sees the shown room, not themselves.
  Separate rooms need: draw my own room on my PC (swap 0x9d6294/_map_select/_camera around the room draw, like the
  camera swap), and check what the native door does to the view when a non-leader crosses (mission_game's with_owner
  is off in lockstep: it runs only in the main mod's own session).

**2026-12-09: v0.6.11 released** (zip sha256 2e36e48218d5651408fe435ea5e0a489a1d36606649822724fd221a6d289c765). One pointer: our extra arrow is off (DRTC_LS_OWN_ARROW brings it back); the game's hand is the system cursor. TODO: menu hover/popups don't follow the mouse (the game computes hover in its shared update) - plan: find what's under this PC's pointer locally and draw the highlight/popup ourselves.

**2026-12-09: v0.6.10 released** (zip sha256 27ac0feb219c3522cae2369f52f44a1cd7a7d5ee4718af9b54fdd315273c440b).
- Ownership in corrections (the owner's rule: everyone is where they see themselves; zombies and loot are P1's):
  each guest sends its own survivor at the correction frame (OwnOp 15); the host copies it in and passes it to the
  other guests; a guest keeps its own survivor out of the host's world copy. Values only: addresses stay each PC's.
  Costs about one ping of waiting on both sides at a correction (63 ms host / 31-47 ms guest at 40 ms lag).
  Tests: DRTC_TEST_NUDGE_ME=frame (+ DRTC_TEST_NUDGE_EVERY) moves this copy's own survivor 2 px: the host takes it
  ("player 2's survivor from their PC ... moved 2.00"), one correction per nudge, 2 and 3 players.
  DRTC_TEST_HOST_OWNS=1: the old way. DRTC_TEST_REPORTS=n: more split reports.
  Watch: two 3-player runs with both guests nudging every 5 s never settled (old way too): extra hidden survivor
  fields (+020 oldpos, +034/+038 speed, +1c0.. counters) differed right after each correction; a third run settled
  fine. Probably the test (a teleport outside the game's update); if a real game shows corrections every second,
  look there first. The owner's first real 2-player game on v0.6.9 split for good:
- Cause (both players' online.log): the ballot opened when the question had typed out on THIS PC's screen. Typing
  runs per PC (a busy/unfocused window is late): the guest opened the run's first vote at frame 102, the host at 239.
  The guest's vote at 238 counted only there; the tie dice then applied choice 1 on one PC and 0 on the other, and
  the two runs went different ways (thing counts 87 vs 90 for the rest of the run: zombies and loot in different places).
- Fix (ls_vote.h): each PC puts Ready (pad bit 23) in its pad while the choices are up on its screen; the ballot opens
  at the frame every voter's pad says so (same frame on every copy). Once anyone is ready, the others' text stops
  typing (0xa61478 = 0xa6147c). The native pick (button event 3) is always off; after 600 frames it opens anyway (logged).
- Why it never healed: ls_sync stopped after 12 corrections, all spent in that menu (nothing there to correct) within
  5 s. Now unlimited, at most one a second (Gap 60), quieter on screen; the guest logs how long it waited for each
  (about 47 ms at 40 ms lag: a small hitch, and only while the copies differ).
- Tests: DRTC_TEST_SLOW_TYPE=150 on the host (types each question late) splits at once with DRTC_TEST_OLD_VOTE=1 (the
  old way) and stays at 0 splits with the fix; DRTC_TEST_NUDGE_EVERY=120: 43 corrections in a run, each healed;
  3 players at 40 ms lag, 0 splits, identical vote frames.
- Still open: "new page typing: ballot closed" reads this PC's typing counter too (could close on one PC only).

**2026-12-08: v0.6.9 released** (zip sha256 798a825b69f8cd0fe7f040f96cb07e0744ec70d6543875cb04de9a9a9cd55a98; released on the owner's go with the checks below still open):
- ls_safe.h wraps the one _game_thing_cyoa call (0x4646c8 in _handle_use_commands): a player who isn't the leader
  pressing USE on the car (mission.vehicle@) runs it with the leader seat swapped to them, so they get in (car-safe)
  instead of nothing happening. Logs "player N used the car". NOT yet seen working in a run.
- eval_kept(): scripts run by ls_safe put the game's selected room back (logs if a script changed it).
- Test switches: DRTC_LS_NO_SAFE, DRTC_LS_TEST_NO_EXIT, DRTC_LS_TEST_SAFE seat suffix n (uses no exits),
  "vN:seat" (N walking frames with the car on the map), 9 / -9 seats. Spawning a test car in location 0 via
  `mission{ 1 spawncar }` gives no mission.vehicle (dropped).
- To check next: (1) run `v60:9u,v400:-9` long enough that bots reach a location with the car (2 tries didn't);
  (2) a run with 420 s asked for logged nothing after frame 3600 on both PCs (hash "things 0", right after a
  vote): maybe a freeze, maybe the bench ending early. A 200 s rerun reached frame 5280 / location 3 fine, 0 splits.
  Rerun with -Shots to tell; (3) the rare self-healing split (zombie at ~152,72, ~frame 1439, a player safe at
  the location 0 door, about 2 runs in 20) is still unexplained.

**2026-12-08: v0.6.8 released** (zip sha256 2070fad7bf49b0c8ee84c4fdd72bf2f7c614644968ca9f3eea547fdf5cb2a9f5): **exits are safe zones** (the owner's design; src/online/ls_safe.h).
- A player who walks off an open map edge (mission-events.df edge-leave-check, run as them, stick pushing out), onto
  a door out of a no-outside location (tile 0xfa==0, 0x9dfbec; from mission_game.h's follow_link hook) or into the
  car is SAFE: hidden and pinned where they left (THING bytes nocollide/nopick/unseen/invisible/noshadow/no_hit/
  no_do_damage/no_shoot set each frame, restored after), their pad goes to the game still, the shared camera (the
  leader) is theirs, and their screen says SAFE - SPECTATING / PRESS USE TO GO BACK IN (IN THE CAR: GET OUT).
  USE (after 30 frames) puts them back where they were half a second before the exit. Re-arms 20 frames off it.
- The leader going safe hands the lead (_leader_set_playerid 0x446a00 + _leader_thing_sync 0x4549d0) to a player
  still searching, so doors keep working for the group.
- The game's own leader-only exits are off in a run: the edge event post (0x4678a7, MAIN_EVENT 0x13) and the car
  driving off with the leader (0x4bcb4a, 0x1b = mission end). Once every living player is safe: 3 s countdown
  (EVERYONE'S OUT - LEAVING IN N, anyone stepping in cancels), then: anyone in the car -> the rest .enter it and
  0x1b; on foot with the car still on the map -> the game's LEAVING menu (0x13; it warns the car is left: a vote);
  else mission{ walk-try-end-mission } (the game's "yes, let's go").
- Car: only climbing in counts (a location starts with everyone in it). The follower logic (0x4694a0, copy the
  leader in/out of the car) no longer pulls a walking player in or a player who climbed in out (dr_player_survivor).
  That copying was why one player getting in the car took everyone.
- TEST ONLY: DRTC_LS_TEST_SAFE="location.walkframe:seat[,...]" ("-seat" back in, "seat c" into the car; USE then
  doesn't bring a safe bot back); DRTC_LS_NO_SAFE=1 turns it all off.
- Bench: 2 players, bots: real door exits (both safe, lead handed over, left on the countdown), a real edge exit,
  scripted edge safe/back in, P1 in the car staying in while P2 walks, both out -> drove off with the car, back on
  the road with both; a dead leader + the last living player safe -> left. 0 splits in all. 3 players at 40 ms to game
  over: 13930 checks, 0 splits (bots going safe at doors and coming back in over and over).
- Not tried with real people yet: a non-leader using the car's own GET IN (the car's cyoa uses `player`, the leader).

**2026-12-08: v0.6.7 released** (zip sha256 19bec043443473a5a6b699fb1871aef5d8ec3adc7d0cf9e2cbf3c1ab0dd45244): vote
fixes from the owner's playtest, and SPECTATING.
- **Votes showed on a question still typing** (the owner's screenshot: "Do you want to leave thi" with two paint
  tags under the box): lsvote::shown() read 0x962848/0x96284c/0x962a40, not what the native choice button checks
  before drawing (_cyoa_btn_choice 0x4329e0: [0xa61478] >= [0xa6147c], !0xa11644, !0xa61830). The ballot opened and
  drew its tags on hidden buttons. Now the native test: the leave prompt's vote opens at frame 2466 (was 2412,
  12 frames into typing). A page that starts typing again under an open ballot closes it (fresh vote).
- **One-button screens (OK, CONTINUE) are no vote**: no paint tags, the first press goes on (no 12-frame wait).
  Votes stay for real choices (events, locations).
- **SPECTATING** at the top of a player's own screen while their seat has no survivor and someone else's does
  (walking screen only, after 30 frames: a room's start leaves a seat empty for one frame). lsspectate in ls_menu.h.
- TEST ONLY: DRTC_LS_TEST_SCRIPT="frame[,frame]:script" runs script on every copy at that frame end; "!NAME" fires
  that main event (e.g. !MAIN_EVENT_MISSION_LOCATION_LEAVE).
- Bench: leave prompt fired twice (2400, 2440): one vote after typing, in sync; 3 players at 40 ms with different
  unlocks to game over: 10670 checks, 0 splits, spectating on deaths; 4 players at 40 ms to game over: 27145, 0
  splits, every guest's own file back with the run's kills/heals/deaths; two runs in one session: swapped and restored
  each time.

**2026-12-08: v0.6.6 released** (zip sha256 b6da3cf6466e91dcc11d53bd68b77acf51e45fb708c7fef04ec61fb46e9befbe): each
player keeps their own unlocks, plus the two fixes below.
- **Separate unlocks** (the owner's ask: join with your own custom characters and unlocked traits). gstats.save (perk
  levels, traits, modes, wins, kills, a few options) is read on the road, so different unlocks split. The host sends
  its gstats.save before GO (op StatsChunk=21, like CustChunk); a guest keeps its own aside as dr-own-gstats.save and
  writes the host's in its place for the run. It has to be the file: starting/continuing a run rebuilds the script VM
  (_script_init), which reloads gstats.save before our native words are bound (a gstats.df redirect through
  dr-party-action was tried: the rebuild read the own file, and the lockstep run answers every party action 0).
  At the title after the run: merge_stat adds what went up (total-/wins- counts add, streaks add or reset, perk/trait/
  best values max, options stay the player's) into the kept file, which goes back. A copy that died mid-run puts the
  kept file back at its next title. Lobby seats already carry each player's own custom character (perks, traits).
  Bench: guest with other perks/traits/kills/screenshake-on: 2400/2400 in sync (before: 400-1000 splits from
  screenshake-on alone: its -500 rumble skips the camera shake's RNG draws); own file back with +7 kills, +1 win and
  a perk from DRTC_LS_TEST_EARN (TEST ONLY); a leftover dr-own-gstats.save restored at start; 3 players 0 splits.

**Also in 0.6.6** (found by click-driven bench tests after 0.6.5):
- **Split from opening any menu at the title** (also in 0.6.4 and earlier): closing a script menu (the character
  picker's BACK, RANDOM, REMOVE BOT...) runs pause-scene = `0.1 main-event-pause!`, which sets 0xa11640 to 6. The game
  update (0x435808) skips and counts it down only in a run, so the copy that used a menu skipped its first 6 frames:
  split from frame 2 (different main RNG, same run RNG). lsnet::begin now zeroes 0xa11640 with the other leftovers.
  Bench: picker + BACK, the full bot/mode click sequence, 4 players with a guest's picker: all 0 splits.
- **The mode page lost its one-tab layout on a mode click**: clicking a mode (its popup's OK) calls 0x459c50, which
  jumps to the game's full layout 0x459900 (Leader/Buddy tabs back). That jump goes to refresh_setup_layout, which
  uses ours while the page is open (mode_page_open, cleared at the title). Bench: locked mode -> "Maybe later" only;
  Familiar -> OK -> page still one tab -> Start -> lobby shows FAMILIAR CHARACTERS, run in that mode, in sync.
- Test clicks: DRTC_TEST_CLICK "ms:~text" (label contains), "ms:@handler:n" (the n-th button with that handler, e.g.
  @458a60:1 = the mode page's second mode); a failed click logs the visible buttons.

**2026-12-08: v0.6.5 released** (zip sha256 f6f5f236f68e0b9d5214fd2cb2183f31d61b1d56a16919aaabdcf0fef1bdbf22): the lobby
redone (the owner's design). Next: a real two-PC run; then the inline x87 trig (about 50 fsin/fcos/fsincos/fpatan sites
outside dmath, may differ Intel vs AMD).

**The lobby in 0.6.5:**
- **PICK GAME MODE** (the title's START GAME in a lockstep lobby) opens the game's own setup screen with only its Game
  Mode tab: party_game.h mode_screen_layout copies the game's layout (0x459900: tabscreen reset 0x478ab0, start func
  0x475140, exit func 0x4599e0, add_tab 0x478bc0("Game Mode" 0x4d5a34, page 0x4592b0), layout_ex 0x478c40, locked
  check 0x458cb0) less the Leader/Buddy tabs, opened like to-gamestart-setup (0x459c60: 0x478190(0xb), 0x478b10,
  0x48ae20(layout)). Its Start comes back through party action 60 (now without marking the host ready). The button
  then shows the mode's name; guests' is hidden until the host picks, then greyed.
- **READY UP for everyone** (a new action button; a lockstep guest's OPEN LOBBY/READY toggle is hidden). The host can
  ready only after picking a mode, and isn't ready off the title. lobby_tick: all = mode picked && host ready && every
  guest ready; a host alone (maybe with bots) starts a 1-player lockstep run the same way. Shared choice screens
  now run for 1 player too (ls_vote step: players<1), so the mouse works there alone.
- **Characters:** every occupied seat gets a random one (host side, at the title). The picker has RANDOM CHARACTER
  (rerolls and stays open) and no LET THE GAME PICK.
- **Bots** (from the main mod's 1.3 bot seats): clicking an empty seat's card or its name button adds one (a random
  character, no player); its card opens its picker with REMOVE BOT. A guest joining takes a bot's seat (Hello clears
  it). Party actions 110 (is seat a bot) / 111 (remove the picker's bot), handled before the progression range.
  game-start.df: `dup 110 dr-party-action if drop dr-recruit-bot else dr-recruit-party-member then` (dr-recruit-bot:
  recruited, no player slot). party.h read_seat accepts a buddy seat with a character and no id.
- **Seat gaps** (a seat below the last player's with no player, e.g. a bot where someone left): players = last
  player's seat + 1, GO byte 7 = human_mask, and begin() marks the empty seats gone from frame 1 (left_at = 1, no
  unjoin), so nobody waits for them; voters skip gone seats (ls_vote voters(f,players), by frame: same on every copy).
  seats_frame gives a player without a body their own seat's character first (lsnet::seat_char, set at op 13).
- **Cards:** the head is lower (y - height*.06), a player's card is framed in their spray colour (online.cpp
  lobby_border), a bot's card shows its head.
- Bench (all 0 splits): 2 players + bot (Short Trip picked on the page); host alone + bot (party of 2 on the road);
  3 copies with copy 2 leaving and a bot in seat 2 (players 3, mask 5, voters 5, player 3 keeps character 3);
  plain 2 players at 30 ms. Picker: RANDOM CHARACTER rerolls, REMOVE BOT removes (its menu closing on a real click
  not yet seen).

**2026-12-08: v0.6.4 released** (zip sha256 f5afe23004c397f6e404cd1188100283f67edd8b9035207ca78a5af3b8ed10a6): the real two-PC splits found and fixed. Next: a real two-PC run.

**The fixes in 0.6.4:** Two test copies given the owner's own
custchars.save and settings_v5.data split (frame 1 and frame 354); cheevos.save and gstats.save didn't. Three causes,
each found by bisecting the files and an RNG-caller trace (DRTC_TEST_RNG_TRACE=frame logs every game-thread RNG draw
with the code addresses on the stack, both copies, into rng_trace.txt):
- **Custom characters.** game-start.df's finalize-setup does `savechar#-list shuffles to familiar-stack` and road
  events recruit from it, so a different custom list drew different numbers from frame 1. Now the host sends its
  custchars.save before GO (op CustChunk=20); every copy, the host too, snapshots its custom table (0xa116b4, 256 x
  0x2e0), loads that text into memory through a temp file (`filesave{ !!sel_custchars !!clear_custchars ...
  $load-savefile !!sel_gamechars }`), with main-event-do-save-custchars set to noop; when the run is over the table
  is copied back byte for byte and the save event put back. Nobody's custchars.save is written (bench: unchanged).
- **The window size** (settings_v5.data is the 0x724-byte image of 0xa10380: +4 music, +8 sound, +0x10/0x14 window,
  +0x18 Fast Text, +0x1c Grain, +0x20 Scratch, +0x48 Glitch). The game picks its zoom and view from the window
  (0x472330; window 0x4d112c/0x4d1128, view 0x86c940 w / 0x86c93c h, scale 0x4d14ac): 1280x720 -> 640x360 at 2x,
  960x540 -> 480x270, 1920x1080 -> 480x270 at 4x, 2560x1440 -> 640x360 at 4x. The update spawns from the tiles in
  view (0x44cf50 -> 0x4c3710 for each tile in view), so different monitors = different zombies. **Display lock**
  (lockstep.h): from start_clock until the run is over the game's window is 1280x720 on every copy (view 640x360);
  glViewport/glScissor (OPENGL32 imports; the game draws straight to the window, no FBOs) are scaled into the real
  window, black bars around; the window's resize events (5, 6) are kept from the game and their size remembered;
  the options save (0x474f20, calls at 0x474f46/0x474f69) stores the real size, never 1280x720; our mouse reads are
  mapped (lockstep::to_locked). Bench: 1280x720 vs 960x540, 1100x400 vs 600x640 mid-run: same picture, 0 splits.
- **Scratch** (the film effect, 0x477b10) is run from the game's update and draws from the game's RNG (only when the
  option is on). Both calls (0x4576dd, 0x458202) now give it its own RNG state in lockstep. Fast Text, volumes, Grain
  and Glitch don't split (bench).
Bench after the fixes, the owner's files on the guest: 2 players at 60 ms ping + 15 ms jitter + 1% loss, a whole run
to game over (4462 frames) with 0 splits, delay 5, no waits; 3 players 4800 frames 0 splits; mouse votes same frame
everywhere; two runs back to back (lock and custom characters on/off each time); injected faults (NUDGE 1500, DROP
2000, EXTRA 3000) each corrected once and then in sync (EXTRA at 3000 never converged before).
Also in this batch: jitter-aware input delay (second-worst of the last 24 pings), the guest's own-movement prediction
refit (mean error 0.76 -> 0.24 px), corrections that copy heap-free values only and make/free things, page hashes
in the fix message (split-report.txt says which pages of the game's memory differed). Not done: rollback (the game
can't save and restore its whole state cheaply; lockstep with the causes fixed should not need it).

**2026-12-08: v0.6.3 released** (zip sha256 1dbc35cd581cd9a5e0465468ce8bfde1e0495eb596ae5e881f6ce8d7d3bd0ef6): mouse in the run's menus, Steam's invite window, steadier maths, split checks. Next: a real two-PC run; if it splits, their split-report.txt.
- Mouse (src/online/ls_vote.h, ls_menu.h): the pointer goes into our pad (bits 24-29 the game button under it, bit 30 a
  click), so every copy applies it at the same frame. Votes: hover moves your cursor, click votes. Other game buttons
  (handlers in prog.exe only, never our title/lobby controls): a click presses them (handler(b,3)). Pause menu: hover
  and click, local. The game hides the system pointer and never sees mouse events in lockstep, so we draw a pointer for
  3 s after the mouse moves. The game's own hover highlight on its buttons doesn't follow the mouse (only clicks).
  Bench: DRTC_TEST_MOUSE_VOTE=n, DRTC_TEST_MOUSE_CLICK=frame:LABEL; 2 and 3 players with lag: same frames, 0 splits.
- INVITE FRIENDS opens Steam's invite dialog (ActivateGameOverlayInviteDialog) over our invite screen; the host lets in
  any Steam friend who joins that lobby (it's private: only invited people get in). Bench: invite via the fake dialog joined.
- dmath.h: sin/atan2/pow and the game's sinf replaced with bit-exact versions; x87 control word pinned.
- Player rings sit at the feet and fade out in the dark.

**2026-12-08 (0.6.3 packaged, not released): splits are checked every frame, reported and corrected** (src/online/ls_sync.h).
A real two-PC test (0.6.2) split after a while (zombies in different places); two copies on one PC never split (same
saves, different saves, different window sizes, bad network: all in sync), so the cause is something that differs
between PCs. Suspects: x87 trig (the game has ~50 inline fsin/fcos/fsincos/fpatan, which can differ by CPU), the x87
control word (now pinned in lockstep), msvcrt's sin/atan2/pow. split-report.txt (both CPUs, x87 words, the differing
values) should tell which. Correction: the host marks a frame ahead in its pad stream (bit 31), sends its things + RNG
words at that frame, guests copy every differing non-address dword. Things that exist on one side only can't be fixed
yet. Also: 0.6.2's expected-files.txt was built from a game whose UVULA.df was not Steam's (a leftover from an older
mod); 0.6.3's list is from a Steam-verified install. Next: the first real split report; mouse in shared menus
(the user asked).

**2026-12-07 (not released): CHECK GAME FILES.** EXTRA > CHECK GAME FILES (and a failed "game files differ" join) hashes
the game folder like the launcher's fingerprint and names extra / missing / changed files against
`Online Mod/expected-files.txt` (src/online/filecheck.h, tools/expected_files.py; release step in AGENTS.md).
Tested on the bench with planted differences. Bench-only `DRTC_TEST_CLICK="ms:LABEL|..."` clicks a button by its label.
Fixed before it shipped: the GAME FILES script in online.df used a party.df word, which stopped all later scripts loading.
build.py doesn't catch script load errors: after a .df change, check the copy's `dr2c_log_*.txt` for ERROR.

**2026-12-07: v0.6.1** (zip sha256 be28f4a385e22a00b7293308368dcec94607bc6fd3b863832155dfa792eb1313): friend codes back, a failed join says why
on screen. Update path 0.6.0 -> 0.6.1 tested. The game-files fingerprint changed: everyone needs 0.6.1.

**2026-12-07: first release, v0.6.0** (from sicks/lockstep-v2, zip sha256 9188366840ff6d63f6a2f2b055bfcbec56834a1d7c67f7287e0ebaf6280e1f52).
Not yet tested on two real PCs. Known: different unlocks split the run (next fix: the host's unlocks for the run, players'
own custom characters kept).

## 2026-12-06: back to pure lockstep, on top of the main mod (the owner decided)

**Goal:** the same game as Death Road Together (death-road-together, the main mod), but every PC runs the real game in
lockstep: the same pre-lobby on the title screen (LEADER / BUDDY cards, paint splats at 3/4 of the card, invites), the
same votes (paint tags, our d20 dice), and the game's own animations, HUD, road and sound everywhere (free with lockstep).
The owner chose "lockstep mode on the main mod": start from the main mod's C++ (lobby, vote art, dice, installer)
in this repo, port the small Rust lockstep core into it, drop host streaming here. The Rust code stays in history.

**Menus (the owner, 2026-12-06):** some are each player's own, some are shared.
- Own (private overlays, outside the simulation, never pause or change only one copy; coop-anything lesson 100):
  settings, character picking (the title lobby's waiting screen with its character pick), the pause screen.
- Shared (the simulation, every copy at the same frame): in-run choices: event options, locations, map picks, the car.
  Everyone votes with paint tags and dice; the game's menu gets neutral pads meanwhile; the winner goes in as the
  menu's pick on every copy at the same frame.

**Done: seats (branch sicks/seats, e0f1936).** Player k = fake controller k (host included), joy_base held at 0, a
guest without a character takes the first free teammate (`_cycle_set_buddy`). Bot test over fake Steam: P2 took
character 2 at frame 3124, the two moved apart, identical on both copies, no desync. Unknown: why P1's slot read
empty from frame 4200 (likely the bots dying or swapping in the tutorial).

**The game exe has its own symbol table** (COFF, after .rsrc at file offset 0x11f800, 8150 symbols; the PE header's
pointer is stale): function names like `_human_buddy_join_logic`, `_controls_get_joyid`, `_team_at_loc`. Moki's
patched runtime exe (GameCache/prog.exe, sha256 250ad548...) keeps the same layout; it differs from stock in ~1283
bytes of .text (e.g. `_controls_test_key` 0x430990, his mouse bindings) and adds a `.drmod` section at 0xa60000.

**Status (end of 2026-12-06), branch sicks/lockstep-v2:**
- Main mod tree imported (f941af7); updater and installer point at this repo (it has no releases, so nothing
  overwrites a lockstep install). Bench: `tests/bench.ps1` (wraps two_copies.ps1: opens the owner's game pause
  menu with Esc if it's in front, copies at low priority on the second monitor), root `~/Desktop/projects/lockstep_test`
  (a copy of online_test; never share online_test with the main repo's bench). Save fixture: lockstep_test/fixtures/0.save.
- `src/online/lockstep.h`: import hooks (Moki's bridge doesn't patch imports; dr_online_start runs before the game opens
  controllers), virtual clock, frame end, four fake controllers always, the local controller on fake 0 before lockstep,
  real input hidden in lockstep (keys still go to dr_online_key), a seeded bot, a state hash.
- **Determinism: DONE (2026-12-07).** Two copies loading the save 13 s apart with the same bot on pad 0: 309 of 309
  state hashes identical over 5 minutes (18,540 frames: driving, events, fights). What it took (all in lockstep.h,
  start_clock and the install_* patches; coop-anything lessons 99-101 in practice):
  1. A fixed clock (BaseMs = 100,000,000 ms) on every copy, one frame = ceil(frame*1000/60) ms, `_logic_ticks`
     (0x530360) set to match, so every copy runs exactly one update per frame. (A per-copy base gave different update
     counts per frame.)
  2. The rest of the update batch the sync lands in is skipped (stub at `_mad_run` loop top 0x404f70): its length came
     from the real clock.
  3. At the sync: `_mad_ticks` 0x530320 = 0 (road exhaust every 4th update, `[0x530320]&3`), byte 0x9526e9 = 0,
     `_main_state_timestamp` 0x86ca74 = 0 (timed state changes, e.g. event popups), the run RNG 0x9d6280/0x9d6284,
     `_start_seconds` 0x530358 (script word mad-seconds) and `_demo_seconds` 0x530348.
  4. Drawing gets its own RNG (both `_state_render` calls in `_mad_run` go through render_with_own_rng): the event
     choice buttons draw from the RNG while rendering.
  5. Continuing a run rebuilds the script VM a few frames before the load handler; the five `_script_init` calls go
     through script_init_pinned (pinned RNG, held clock) while a lockstep load is armed.
  6. The audio thread's sound effects (`_crunch_effect` ...) used the game RNG: every load/store of 0x567f60 in the RNG
     functions goes through a stub, the game's thread uses the game's word, other threads their own.
  Earlier: the sync is INSIDE the load handler (`main-event-do-load` -> `dr-ls-sync filesave{ game-load-continue }`,
  re-bound after each VM rebuild); one identical FOCUS_GAINED at the sync; only keys reach dr_online_key.
- Test tools (env, tests only): DRTC_LS_EXPERIMENT/FIXTURE, DRTC_LS_FRAMES=a-b (per-frame line with hash),
  DRTC_LS_RNGTRACE=a-b (hardware write watch on the RNG, all threads, -> rngtrace.txt; render writes skipped, T! = other
  thread), DRTC_LS_DUMP=f1,f2 (.data+.bss -> dump_f.bin; diff two copies), DRTC_LS_BREAK=hexaddr (execute breakpoint,
  logs callers), DRTC_LS_EVTRACE=a-b, DRTC_LS_BARE=1 (no main-mod tick in lockstep).
- **One game, different people: WORKING (2026-12-07), src/online/ls_net.h.** Messages marked "LS" ride the main mod's
  authenticated Steam connection (taken in poll_messages before the packet decoder). Guests send only their own pad;
  the host relays; each copy waits at frame end for every player's pad for the next frame (delay 3 frames). The host
  sends its run save (0.save/0.slot) and GO; every copy loads it by gogo + `_main_trigger_event(9)` (a lobby guest's
  VM has no `cyoa{ continue-the-saved-game-here }`); the sync in the load handler starts the clock. Seats each frame:
  player k = controller k, a player without a character takes the first free teammate (`_cycle_set_buddy`).
  Guests send a hash every 60 frames; the host logs "in sync" / "SPLIT".
  Bench: `tests/bench.ps1 -Root lockstep_test -Players 2 -SkipTutorial -Env "1:DRTC_LS_NET_START=20000;
  1:DRTC_LS_FIXTURE=<lockstep_test>ixtures2;1:DRTC_LS_BOT=1;2:DRTC_LS_BOT=1"` (fixtures2: Samir + Rosa).
  Result: one game (same zombies, P1 and P2 each moving on their own), 60 fps, no input waits; player 2 took Rosa at
  frame 2331 on both; in sync for 237 checks (to frame 14220, ~4 min), then SPLIT from frame 14280.
  **The split, solved (66f2afb):** it came after the bots' party died: game over -> title -> START GAME -> New Game ->
  a slot. The host went on to character creation, the guest's handler stopped after cyoa-start-result (a lobby
  guest's title flow; not chased further). Title menus read each player's own save slots and aren't shared, so the
  shared session now ends when the game-over screen closes (same frame on every copy: "the run is over"). Also: keys
  typed before the sync sat in the game's key buffer (`_keybuf`/`_inkey`, `_events` ring) on one copy only; emptied
  at the sync (`_input_clear_buffer` 0x4042b0, 0x529304/8, 0x529320). 2 players: 236 checks matched, 0 split.
- **Votes and dice: WORKING (2026-12-07), src/online/ls_vote.h.** On a shared choice screen (cyoa modal 0x4d1344 /
  0x4d1354 with native choice buttons, handler `_cyoa_btn_choice` 0x4329e0), every copy runs the same vote from the
  synced pads at frame end: up/down moves that player's cursor, A votes, B takes it back; the menu gets neutral pads.
  Everyone with a character votes; most votes wins; a tie -> d20 roll-off (the main mod's dice art, numbers from a
  xorshift seeded by the ballot frame and the run seed, so every copy rolls the same); one-choice screens (OK) go on
  with anyone's A; 15 s after the first vote non-voters are skipped. The winner goes in like the main mod's host
  (0x13e8 = 0x13ec, 0x179c = 0x17a4 = winner, 0x17a0 = 1) on the same frame everywhere. Paint tags (player colours)
  on the voted choice, a faint tag on each cursor. Nothing extra on the network. Test switch DRTC_LS_VOTE_SPREAD=1
  (player k's cursor starts on choice k: ties). Results: 2 players, ties and dice identical on both copies, 0 split;
  **4 players** (fixtures4: Samir, Rosa, Kendra, Theo): every copy a different player with its own character, 630
  checks matched, 0 split; 2-2 tie by dice and 3-1 majority identical on all four.
  Known limit: the event text types out in drawing only (no simulation value says when the buttons appear), so a
  player can vote before the choices are drawn. People wait to read; bots don't.
- **Private pause menu: WORKING (ls_menu.h).** Start (Esc/P) never reaches the shared game (it would pause every
  copy): it opens PAUSED / RESUME / LEAVE THE RUN on that player's screen only, drawn at the end of the top screen's
  render pass (run_ui.h wrappers; drawing at SwapWindow is too late, the frame is already on screen). The run goes
  on; that player's pad is neutral while it's open. LEAVE THE RUN (press twice): the player sends Leave for the frame
  its next input was due (it arrives before anyone needs that frame), every copy stops waiting for them and calls
  `_try_unjoin` (0x42d5f0, eax = player) at that frame, so their survivor goes back to the team; the leaver goes
  back to its title (`quit-to-title`). The host leaving ends the session for everyone. Lockstep keys no longer go
  through dr_online_key's native menu shortcuts. Test switches DRTC_LS_TEST_PAUSE=frame (open 300 frames),
  DRTC_LS_TEST_LEAVE=frame. Results: 3 players, menu open on one copy for 5 s then a guest left at 2404: 0 split
  (139 checks), the other two in sync to the end; host leaving: the guest ends the session the same frame.
  Not yet: settings in the menu (which settings are safe to change in one copy only), a player who drops without
  Leave (still the 30 s neutral timeout, which can split), a player with the menu open can't vote (skipped after
  15 s).
- **Start from the host's real START: WORKING.** With guests in the lobby, the host's START GAME (enter_run) checks
  the seats (freeze_party: missing characters rolled, the roster sent), then GO (new run). Every copy, the host too,
  starts the new run from its own title in slot 7 (SharedSlot: guests' own slots 0-2 are never touched), with the
  clock synced inside the new-session handler (ls_bind_sync wraps main-event-new-session). start-game1 recruits the
  lobby seats' characters on every copy (dr-party-action 12/13/14 answer from the shared seat list); every other
  dr-party-action answers like offline (2drop 0) during lockstep, since scripts branch on host/guest. Guests ignore
  the host-streaming run (Activity 1/2 and the stream packets) when ls_online (DRTC_HOST_STREAM=1 turns lockstep
  off). Tried first and dropped: the host makes the run alone, saves on the road, everyone loads it; the host keeps
  state from making the run that the save doesn't hold (run seed 0x9d6284, _session, _state_stack, the pause
  counter), so it split from frame 60 even after going back to the title. Results: 2 players 80/80 checks, 3
  players 180/180 checks, each player on their own lobby character (Margaret, Britta...), same rooms on screen.
  Not yet: the host's game mode and car choice (default mode for now), resuming a shared run from slot 7.
- **Own camera and player rings: WORKING.** Each player's screen follows their own survivor: while the room screen
  (0x4d1400) draws, _camera (0xa10340) is swapped for this player's eased camera on their survivor and put back
  after (lsview in ls_net.h); the shared camera stays in the simulation (zombie updates, on-screen checks, spawns
  and room links read it). Every human is always in the same room. A dead or missing survivor: the shared camera.
  Rings (lsrings in ls_menu.h): a faint pixel ellipse in each player's vote colour (gold, magenta, cyan, green) at
  their survivor's feet, drawn just before the room's things (patched call at 0x44be9b in _base_render), so they sit
  under the survivors; in the dark they still show where a friend is. Tests, all from the real START: 2 players own
  cameras 70/70 checks; 4 players votes (voters f, 2-2 tie by the same d20 on all four, 3-1 majority, each tag in its
  player's colour) 450/450 checks; 4 players rings 270/270 checks.
- **Less input lag: WORKING on the bench.** Inputs go as unreliable windows (every pad not yet confirmed, resent
  every 15 ms while waiting), so a lost packet costs one resend, not a reliable retry. The host measures round trips
  (Ping/Pong every 15 frames; the fake Steam's ping is always 1) and sets the input delay for everyone (SetDelay):
  ceil(one way / 16.7 ms) + 1, from 2 to 15 frames, up at once, down only after 5 s. DRTC_LS_DELAY=n fixes it.
  A copy that waits for input moves its 60-a-second schedule back by the wait (lockstep.h t0), so it doesn't
  hurry and wait again. Each copy logs delay, hitches (waits over 10 ms) and the time waited every 10 s.
  Latency hiding (lsview): your own survivor and your camera are drawn ahead by the moves you've pressed but
  that aren't simulated yet (stick x learned speed, up to 48 px); drawing only, the shared state is untouched
  (DRTC_LS_NO_PREDICT=1 turns it off). Test, 3 players, 60 ms lag + 20 ms jitter + 5% loss each: delay 12-13,
  0-3 hitches per 10 s on every copy (the host had ~90 before the schedule fix), 196/196 checks, 0 split.
  Not yet: a real two-PC test of how it feels.
- **Ready up and countdown (the owner's lobby design): WORKING.** In a lockstep lobby a guest's middle button is
  READY UP / READY! (ReadyUp to the host); the host's START GAME marks the host ready (again: cancel). The host owns
  the ready mask and countdown and sends them (LobbyState); once everyone in the lobby is ready, every screen shows
  STARTING IN 5..1, then GO. A ready player gets a paint pin in their colour on their name card; one line in the
  middle says what we wait for. Un-readying, START again or someone leaving stops it. Test only:
  DRTC_LS_TEST_READY=ms (a guest readies that long after joining). Tests: 3 players (host START first, then the two
  readies 30 s apart: countdown at the last one, GO 5 s later) 160/160 checks; 2 players 20/20.
- **The host picks the mode: WORKING.** The host's START GAME opens the game's own setup screen (Leader / Buddy /
  Game Mode tabs) straight away, without the save-slot menus (the run lives in SharedSlot 7). Its Start rebuilds the
  script VM and posts the new session; the session handler is wrapped (dr-ls-lobby-new, put in again after every VM
  rebuild in bind_online_vm) to ask party action 60 first: on the host of a lockstep lobby it marks the host ready and
  the next tick reads the mode and goes back to the title. The mode is an index in gamemodes.df's order (23 modes,
  lsnet::mode_words): gamemode_applyword is native and returns the applyword of the mode at *(int*)0xa3f6b8, so
  every copy writes that index before MAIN_EVENT_NEW (checked by reading it back). LobbyState and GO carry it;
  everyone's lobby shows MODE: <name>, and THE HOST IS CHOOSING THE MODE while the host is on the setup screen.
  Script values: a word popped from C++ reads as 1, so scripts hand values to party action 61 (lsnet::vm_value) and
  compare words themselves (dr-ls-same: v= into 1/0). Test only: DRTC_LS_TEST_MODE=word (START skips the screen),
  DRTC_LS_TEST_CONFIRM=ms + DRTC_LS_TEST_PICK=word (press the screen's Start). Test: 2 players, Deadlier picked on
  the screen, both copies start Deadlier (index read back 6), 70/70 checks.
- **Runs start at the right input delay.** The host pings the guests in the lobby too (every 250 ms) and GO carries
  the delay the round trips ask for; every copy starts with it (the saved-run start uses 3). Increases now go straight
  to what's needed (they were one frame a second: ~8 s of stutter at the start of a laggy run). Lockstep messages only
  go to peers past the handshake (send_raw): an LS message before that is invalid on the main mod's decoder and
  dropped a joining guest. Tests, 3 players, 60 ms lag + 20 ms jitter + 5% loss: started at delay 12, 2-5 hitches in
  the first 10 s (was ~200), 160/160 checks; with a guest un-readying mid-countdown (stopped, restarted) and Short Trip
  picked on the setup screen: 176/176 checks, every copy in Short Trip.
- **Run after run in one lobby: WORKING.** When the shared run is over and a copy is back at its title, lockstep is
  off (lsnet::active false: the main mod and the lobby tick again) while the virtual clock keeps running locally, so
  the game's time never jumps; its own keyboard and mouse reach the game again (lockstep::pass_local) and pad 0 is its
  own controller (no bot). begin() starts each run clean: input ring, leavers, over flags, hash records, the vote and
  the pause menu. Test only: DRTC_TEST_HOST_START and DRTC_LS_TEST_READY take a list of times (ms,ms...). Test, 2
  players: run 1, the host leaves, both back in the lobby, START + READY again, run 2 in sync (20/20), back again. With 3 players run 2 split (frame ~900): game statics
  a fresh boot has at 0 but a run leaves behind, different on each copy. begin() now zeroes them: the zombie wave timer
  (_val in _game_update_state, 0x7cbd48), the walk sound frame (0x7d1cf8), the last sound thing (0x7cba24), and calls
  _particles_init (0x41ef40; particles carry callbacks). Test, 3 players, 60 ms lag: three runs in a row, 0 split.
  Test only: DRTC_LS_DUMP files are dump_r<run>_<frame>.bin; DRTC_LS_NO_PASS keeps local input hidden after a run.
- **Ready mark: the seat tag.** The main mod always draws each seat's paint tag on its character card, which looked
  like "ready" before anyone was. In a lockstep lobby that tag now shows only once the seat is ready (the host's: once
  it has picked the mode), and the separate splat on the name bar is gone: one blob, meaning ready.
- **A different mode each run: WORKING.** Test only: DRTC_LS_TEST_CONFIRM fires on each visit to the mode screen and
  DRTC_LS_TEST_PICK takes a list (one mode per visit). Test, 3 players: run 1 Deadlier, run 2 Short Trip, every copy
  on the host's pick, 0 split.

**Plan, in order:**
1. Bring the main mod's tree into this repo (branch), building with its build.py; its runtime (GameCache: patched exe,
   r5 bridge calling dr_online_start/tick/key/stop) is how our DLL runs.
2. Lockstep core in C++: the virtual clock (SDL_GetTicks, time, clock), fake controllers (player k = controller k),
   input stream with delay over the existing Steam sockets, the RNG check (0x567f60) every 60 frames, seats.
   Lockstep starts at the host's START GAME: every copy gets the same RNG state, timers, settings and save.
3. Shared menus: votes on the game's cyoa menus (the main mod's vote UI + dice), neutral pads meanwhile, the pick
   at the same frame. Private menus as overlays (pause, settings).
4. The pre-lobby: the main mod's cards and character pick feed CHARMAKE on every copy at START.
5. Bench: two copies, bots, RNG/state hash over minutes; then a real two-PC test.

## The direction now: host-authoritative, like moki's mod (the owner decided 2026-11-29)

**One PC (the host) runs the real game. The guests' games become screens and controllers:**
- they show the room around their own survivor;
- they send their inputs to the host;
- they keep their own menus and settings.

This is what allows separate rooms and cameras, per-player menus, and no lockstep desyncs. Lockstep (everything below) stays in the repo as the fallback and test harness.

**Plan, in order:**
1. **Read the world on the host: DONE (2026-11-29).**
   - THINGs live at `0x9632e0 + id * 0x304` (ids 1-599; `.id` u16 @0 is nonzero when in use, `.typeid` @2 (1 = a person), `.mapid` @4 = room/map, `.pos` f32 @0x2c).
   - `dump_things = 1` logs them. In a bot run: 77 in use over maps 0-5; the two survivors (#1, #2, type 1) walked across map 0 and then entered map 5 (a building).
   - Below: the original notes for this step.
   - The native struct field table has been extracted into `docs/re/struct_fields.txt` (from the `0x490020(name, offset, type, struct)` calls). THING = struct 1: `.pos` at 0x2c, `.vel` 0x38, `.angle` 0x44, `.spriteid` 0xd8, `.roomid`, `.aim_angle` 0x164, `.hitpoints` 0x254, and so on.
   - To find next: where the THING array lives, and its count (the scripts' `things`, `things-in-xyrad`); then the camera, rooms and the map.
2. **Snapshots: first test PASSED (2026-11-29).** `mirror.rs`: the host sends every thing in use (id, map, pos, vel, angle; 31 bytes each, 40 per UDP packet) every 6 frames; the guest overwrites its own.
   - Test: two local copies, identical until frame 2400, then the guest's bots re-seed (`bot_reseed = 2400:999`). Without snapshots the guest's survivors drifted by 50-300 px. With snapshots they stayed within 1 px of the host's (44,737 updates, 0 missing).
   - Not tested yet: things created or removed on one side only (here both worlds still had the same things); the guest's own AI fighting the snapshots between updates; different maps.
   - Next: send thing creation/removal (full records for new ids; clear ids the host no longer has), then switch off the guest's own simulation of things (AI and spawning).
   - The original note for this step: **Snapshots.** Host to guest at about 10 per second (moki's rate): the things in the guest's room (id, position, sprite, angle, animation), plus the guest survivor's state.
2b. **The whole thing table, created and removed things included: PASSED (2026-11-29).** `mirror.rs` v2:
   - the host sends all 599 slots as word changes every 2 frames, plus 20 full slots per send in rotation (everything refreshed each second, so lost packets heal); about 35 KB/s;
   - the guest keeps the host's table (the "shadow") and writes it over its own every frame, so its own AI and spawning can't drift;
   - two words are pointers into each game's own memory: `.cyoa` (0x94) and `.events` (0x98) (found by diffing two identical runs' tables). Copying them crashed the guest (the game shows a crash as "DEATH ERROR: RISKY CODE"; it's SIGSEGV). The guest keeps its own (or 0 for a thing it doesn't have);
   - test: the guest's bots re-seeded at frame 2400; table hashes matched at 60 of 60 checks over 60 s, no crash, survivors within 1 px, same picture on both screens;
   - `probe::install_crash_log()` logs any access violation (where, registers, code on the stack); run_test.ps1 now saves each copy's console to `runs/<run>.out`.
   - Still open: the game's other state (event menus, party, inventory, car, the map itself) isn't mirrored; the guest still runs its own sim for a frame between overwrites (things it spawns flash for a frame).
2c. **Guest input: WORKS (2026-11-29).** The guest sends its player's pad (`mirror_me`, default 1 = P2) every frame; the host's input stream uses it for that player instead of anything else (`mirror::input`). Test: 2,037 pads received in 34 s, the host applied the guest's sticks and buttons ~4 frames later; tables still matched at every check.
2d. **Over the session's connection, with a switch: WORKS (2026-11-29).** `mirror = on` with net (UDP or Steam): mirror packets ride the session (net.rs `MIRROR` = 3); the host announces a switch frame with its inputs (a u32 after the entries); from it lockstep stops waiting and the desync check stops, the host's table is copied, the guest's pad plays its player. Test (net = udp, two copies, switch at 2404): 39 of 39 table checks match, survivors at the same spots.
   - Problem seen: the guest's own game still opens event menus from its own sim ("EXITING ZOMBO TOWN"), and the lockstep vote then waits there. Events must come from the host only (step 5).

**The owner's flow (2026-11-29), replaces "lockstep through the menus":**
- everyone starts the game normally; the title screen has our lobby (moki-style slots, INVITE, and the UPDATE button like the lobby window has); the title's background is interactive (clicking the logo changes car and location; random zombies get run over);
- the host hits play, or invites someone into a slot; each player picks their own character;
- menus are never synced (each player's own); only in-game event votes are shared, shown as tags (no cursors).
- So the guest must load the host's run without lockstep: send the host's starting state (seed, characters) and have the guest start the same run, then mirror. Open question: the map. Find where the level's tiles live and mirror them, or seed the guest's level generation with the host's RNG state at each new location.
2e. **The level (maps and tiles): WORKS (2026-11-29).** `level.rs`. Maps: table at 0x86dbc0 (0x34 each, 8 used; current index 0x86dba4, its address at 0x4d14b0): +0 tileset (static), +4 tiles (heap), +8 w, +0xc h, then tile size 16x16, scale, pixel size. A tile is 0x110 bytes (struct 4), (x, y) at tiles + (y*w + x)*0x110. Pick a map: 0x47d2e0(k) (returns the old index); resize the picked one: 0x47d380(w, h) (frees, allocates, clears). Two identical runs differ only in the +4 pointer (no tile had script handles).
   - The host sends headers every send and tile word changes, plus each map's tiles in full over ~2 s; the guest sizes its maps with the game's own resize and writes the host's tiles every frame. Everything together: ~104 KB/s.
   - Test: the guest's map 0 wrecked on purpose (5x5, cleared) after the switch; 2 s later it was 46x22 again; level hashes matched at every check after that (27 of 29; the two misses are before the rebuild); no crash.
   - Seen: each game shows its own menus (host in its pause screen, guest elsewhere) - good. But the guest's own sim still opens events (it sees the same triggers as the host, with the host's positions), and its picks would act locally (e.g. "go back to the title screen").
   - The owner's start flow: everyone picks or tweaks their own character, readies up; when all are ready a 5 s countdown (game font, middle of the screen) starts the run. Ready-up is the method for everything shared (event votes already are).
3. **Events: WORK (2026-11-29).** The host runs the vote with every player's pad (guests' over the network) and sends it every send ('V': cursors, locks, dice, winner, its picks) plus the open event's content ('E': title, text at 0x9614bc, choice labels at the start of each 0x70 slot at 0x962864). A guest's own event menu never gets its pads; when the host picks, the guest's menu picks the same (logged "picked choice N ... as the host did"). When the guest's game didn't open the event (e.g. the host's player triggered it), the guest draws it itself in the game's layout (title bar, text box, blue buttons in the bottom 41 px) with the spray tags on it. Tests: `vote_force_overlay = 1` (draw ours even over the game's), `dump_after = frames` (pictures after our drawing).
   - Not yet: an event the guest's game opens but the host's doesn't (it waits; logged after 10 s). Party state (food, gas, inventory, characters' stats) isn't mirrored yet: the guest's HUD shows its own.
   - The old plan for this step:  On the guest, its event menu shows but its pick never applies locally: the pick is sent to the host as a vote (vote.rs tags/d20 carry over); the host applies the winner; the guest's menu then takes the host's pick. Hooks: cyoa picked 0x962a44, confirm countdown 0x962a40, cursor 0x962a3c, count 0x96285c, title 0x961460.
4. **Guest mode.**
   - The guest's game stops simulating its world (hold its simulation step, or move its things to the snapshot) and draws the host's world around its own survivor.
   - The guest's own camera follows its survivor (`camera.pos`).
4. **Guest input.** The guest's pad goes to the host, which applies it to that guest's survivor (the fake controller there).
5. **Shared events.** The host's event menu is mirrored on the guest with voting (`vote.rs` carries over), and the menus are local.

**Reuse from lockstep:**
- the Steam lobby and the updater;
- vote visuals (spray tags, the d20, the blessing);
- localpad;
- the fake controllers;
- the input and widget-table findings (0x6ca300);
- the cyoa menu addresses.


## Owner's request (2026-11-29): the lobby inside the game
moki's mod puts the lobby on the game's own title screen: a row of LEADER 1 / BUDDY 2-4 boxes (name + character portrait, "?" when empty) and INVITE FRIENDS / OPEN LOBBY: OFF buttons, above the normal START GAME / CUSTOM CHARACTERS / UNLOCKS / EXTRA / EXIT menu. Copy it: draw ours on the title screen in the game's style (like the vote tags), clickable, instead of the Win32 lobby window before the game.

## First thing next session: the v0.3.5 real test (the owner + Ryan)

The menus "kinda" worked, but the games were not in sync from the start (different characters, menus, locations). The owner could walk, Ryan could melee, but **both controlled the same character**.
1. **Same character.** With the host as the keyboard player, `f.count = players - 1`, so Ryan became controller 0. The game gives controller 0 to P1 too (P1 = keyboard + first pad). Fix: keep a placeholder fake controller 0 (always neutral) and put Ryan on controller 1, so he's P2.
2. **Desync from the start.** The likely cause is the host's mouse replay on different window sizes (a fraction of the window -> a different pixel -> a different button or hover). Check both logs for the DESYNC frame. Options: replay only keys (drop the mouse), or send mouse clicks as "button i of the current menu" (widget table 0x6ca300) instead of positions.
3. **Then Buddy = Player 2 automatically** (see below).

## Where we stopped (end of 2026-11-29, v0.3.5)

- **v0.3.5: the host plays as the game's own keyboard + mouse player (P1).** Keys and the mouse (as a fraction of the window) travel through the input stream and are replayed on every copy. The key fix: every copy gets one identical "focus gained" event at the start; the game ignores keyboard input until its window has focus, and lockstep hides real focus events. Tested with bots: replayed keys move through the menus, and two copies stayed identical. Real mouse use is untested.
- **Next:** the owner's test results; then own menus part 1 (lobby characters into the CHARMAKE slots via `mod/dr_together.df`, verified to load and run; the installer must add `USES dr_together.df` to boot.df); Buddy = Player 2 automatically.

## Building now: own menus (the owner chose "1 and 2", 2026-11-29)

**1. Character setup in the lobby, per player.** Each player makes their own character (name, perk, trait, look, from their own unlocks), and the host picks the save slot and game mode. At START, the game skips its own character screen.
- **Our script.** `mod/dr_together.df` is the mod's own script. `boot.df` gets `USES dr_together.df` after `USES boot-end.df` (the installer adds it, the uninstaller removes it). Verified on a test copy: it loads, and `$swrite` writes into the save folder, which in co-op is the session folder the mod controls.
- **The game's flow.** `select-boot` -> cyoa menus -> `new-gamestart` (`saveslot!`, then `to-gamestart-setup` = the native character screen) -> `start-the-actual-game-here` (`MAIN_EVENT_NEW main-post-event`) -> `game-start-new` -> `start-game1`, which clones `CHARMAKE_LEADER` / `CHARMAKE_BUDDY` savechars (`#savechar-clone`), `.recruit`s them and applies perk and trait.
- **Plan.**
  1. The DLL writes `drt_session.df` (all characters as savechar data, plus slot and mode) into the session save folder.
  2. Our script loads it (`$load-savefile`), fills the CHARMAKE slots, sets Buddy = Player 2, and replaces `main-event-do-select` to start the run directly.
- **The savechar format** (from a real `custchars.save`): one `save-prop` line per property, `<value> <savechar#> #c .prop!`, e.g. `"Name" 2 #c .name!`, `<seed> 2 #c .seed!` (the look), `"Megabuff" 2 #c .perk!`, `"Warrior" 2 #c .trait!`, then stats (`<v> <stat> 2 #c .stat!`, `.knownstat!`, `.bonus!`), loot and weapons. The custom-character slots go through `slot>savechar#`, and savechar #1 is the one being edited. `char-gen ( chara )` rolls a full random character.
- **Simplest hook (next):**
  1. When `drt_session.df` exists, our script runs `CHARMAKE_LEADER #c char-gen` and `CHARMAKE_BUDDY #c char-gen`, then loads the session file, which overrides name/seed/perk/trait per player.
  2. The game's own character screen then already shows the players' characters, and the host just presses Start (host-only menus).
  3. Still to find: the native per-character "controlled by Player N" field (strings "Controlled by PLAYER.", "PLAYER 2 INPUT").
- **Old note:** the savechar format (`game-save-char.df` `#dumpchar`: `.name .seed .perk .trait` stats, voice, weapons, as `save-prop` lines) and how a CHARMAKE slot is filled.

**2. During the run.** Events are voted on (done). The game's own menus are the host's, with a working mouse (needs replayed input to work: see below). A per-player overlay shows your own character's stats.

## Controls in real play (2026-11-29, open)

The owner (host, P1) couldn't move, only press Enter. Ryan (P2) could move, but only after the Buddy slot was switched from AI to "Player 2" by hand.

Findings:
- **Real key messages work.** Sent to a test copy's window, they're read by `localpad` and land on fake controller 0, and Enter took the copy from the title screen into character creation (pad mode).
- **Keys injected by the mod are ignored.** With the host as the game's keyboard player (`host_keyboard = 1`), the game never reacted to the injected key events, even on the title screen, although they match the layout the game reads (type, repeat at +13, sym at +20). It's off by default; the cause is unknown.
- **The game's key map.** `0x40ba60` turns an SDL key code into the game's key number (Enter 8, Space 9, Esc 11, Backspace 12, arrows 2-5, a-z 47-72). Then `0x403c10` sends the key event to the scripts. `dump_keymap = 1` logs the whole map.
- **Likely cause:** the game's Controls options assign a device to each player ("P1 Controls" ... "P4 Controls", "PLAYER 2 INPUT" at 0x48b83a), and are probably stored in `settings_v5.data` (which the leader now shares). If P1 is set to the keyboard, P1 ignores our fake controller 0.
  - To do: find the P1-P4 device fields and, in co-op, set player k to controller k (fake pad k).
  - To do: set Buddy to "Player 2" (and so on) automatically ("Controlled by PLAYER.", CHARMAKE_BUDDY, native).
- **Possible stuck vote:** "only Enter works" also fits a vote held open. In 0.3.4 there's a hint bar and a 20 s limit. Ryan moving at the same moment suggests a desync, so check both logs.

## Tomorrow (2026-11-30)

**Test with a friend over real Steam (release v0.3.0):**
1. Both install v0.3.0 with `install.ps1`. Check that it finds the game on its own: it says "Death Road to Canada: <folder>" and "Installed.".
2. Both start the game from Steam. The lobby opens.
3. Try all three ways to join: INVITE FRIENDS > SEND INVITE, the friend's Steam list > Join Game, and COPY CODE > JOIN CODE.
4. The leader presses START. Check that both games boot into the same menu.
5. Play for 10+ minutes with real keyboards and controllers: move, fight, events, the car.
6. Afterwards, both send `death_road_together.log`. Look for `DESYNC`, long `waiting for player(s)` lines, and `audio: N underruns`.
7. Check that perks and traits unlocked by the friend can be picked by the leader.
8. **Voting.** At an event, both pick, lock with A, and check the spray tags match on both screens. Try a 1-1 tie (the d20 roll-off) and B to unlock.
9. **The game's menus are host-only.** Save slots and new game: only the leader's controls work there.

**Then build (in this order):**
1. **Fix whatever the friend test finds.**
2. **Voting: version 2 done** (spray tags, the game's colors, events only, host-only menus).
   - Open: map the game's own P1-P4 cursor bubbles. A candidate at 0x7d3d24 (stride 200) was wrong. The bubbles sometimes show at positions that differ from our votes, which could confuse players: consider hiding them during votes, or driving them.
   - The rest of the original plan: **Voting version 1** (`vote.rs`; native menu addresses are in its header). Next:
   - an underline in each player's color under their character's name on the game's character cards (the owner's mockup), which needs the native player-to-character mapping;
   - menus whose choice count doesn't match the buttons shown;
   - the 16:9 layout assumption.

   The owner's design:
   - a colored icon per player on their card;
   - the vote stamps the chosen option in that player's color;
   - ties roll a d20, using lockstep random numbers.

   First map the native cyoa menu in `prog.exe` (choices, cursor, confirm), then draw an overlay.
3. **Split up.** The game keeps one shared camera, and each copy draws its own player's view (see "Split-up findings" below).
4. **In-game co-op menus.** Move the lobby into the game, in the style of the friend's menu.
5. **Personal unlocks, part 2.** Limit perks and traits to the player who unlocked them; custom characters per player.
6. **A full game-state checksum** (today only the RNG word is compared).

## Working (tested)

- **Lockstep core.** It covers:
  - the virtual clock from the first GetTicks call;
  - audio mixed in frame time on the game loop;
  - focus events hidden from the game;
  - real controllers hidden from the game (the mod reads them itself).
- **Input stream.** Input delay, up to 4 players, and record and replay. A 10-minute two-bot soak was identical in both copies.
- **Online over UDP.** Two copies, one player each, stayed identical, also with 25% packet loss. A forced desync is caught by both copies.
- **Steam.** The lobby window (`lobby.rs`) works on a real account. The game boots from the leader's session saves through the `getenv("APPDATA")` hook.
- **Install.** `install.ps1` installs and uninstalls (tested on a scratch copy).

## Not yet tested

- **Two players over Steam.** Needs a friend on a second PC: invite, join code, start, play, check that `DESYNC` never shows in `death_road_together.log`.
- **Real keyboard and controller play.** Only tested idle, against a bot.
- **`install.ps1` auto-detect** on a real Steam install. Tested only with `-GameDir`.

## To do, in order

1. **First friend test** (see above). The release is up (v0.1.0).
2. **Personal unlocks, part 2.** Part 1 is done in `lobby.rs` (`merge_unlocks`, "DTU" messages, the leader waiting up to 5 s for them): perks and traits are combined across players.
   - Still the leader's: `cheevos.save` and `custchars.save`.
   - Wanted: perks, traits and characters stay each player's own, while gameplay and map unlocks come from the leader.
   - `cheevos.save` holds `cheevo-list` (see `deathforth/cheevos.df`); custom characters are in `game-save-char.df` (`custchars.save`).
   - Each player's personal part has to be sent to everyone and merged identically on every copy.
3. **Split up.** A camera per player (deathforth: `camera.pos`, see `car-logic.df`), so players can be in different rooms.
4. **Voting** for 2 to 4 players. Ties go to a d20 roll-off, using random numbers from the lockstep stream.
   - The owner's design: a colored icon per player on their card, and the vote stamps the chosen option in that color.
   - Needs: mapping the native cyoa menu in `prog.exe` (choices, cursor, confirm), then drawing an overlay.
5. **In-game co-op menus.** The lobby is a Win32 window for now.
6. **A full game-state checksum.** Today only the RNG word at `0x567f60` is compared, every 60 frames.

## Repo

- **Public:** https://github.com/SicksSens3/death-road-together, branch `main`.
- **Release v0.2.0 (pre-release, personal unlocks; v0.1.0 before it):** `SDL2.dll`, `install.ps1`, and a zip with `PLAYING.md`.
- **History** was rewritten to `SicksSens3 <120611523+SicksSens3@users.noreply.github.com>`. This repo's git config uses that identity. Never commit the owner's Gmail address.
- **Fake Steam two-copy test:**
  ```
  run_test.ps1 -LeaderSkipsTutorial -Ini "online = steam`nbot = 1`n..." -PerRun "fake_steam = 1`nlobby_autostart = 2 || fake_steam = 2`njoin = 4201"
  ```
- **Split-up findings:** gameplay reads `camera.pos`:
  - zombies spawn relative to it (`zombies.df` 176-192);
  - events bound players to the screen around it (`PANCREAS.df` 103-107);
  - things spawn around `camera.pos.y` (`graveyardcar.df`, `cemetery.df`).

  So the simulation needs one shared camera, and each copy draws from its own player's view (intercept the GL view transform). Where the game keeps players on one screen is still unknown.
