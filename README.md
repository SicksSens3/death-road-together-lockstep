# Death Road Together (lockstep)

*A DRtC Online mod.* Online co-op for **Death Road to Canada**, for up to four players over Steam.

> **You need your own copy of Death Road to Canada.** Death Road Together is a mod, not the game. It doesn't include or download the game. Every player needs the game, bought on Steam (app 252610).

This is the **lockstep** version: every player's PC runs the real game, and all of them play the same run frame by frame. You get the game's own animations, sounds, road and HUD on every screen.

## Install (one click)

1. **Close the game.**
2. **Download [`Install-Death-Road-Together.cmd`](https://github.com/SicksSens3/death-road-together-lockstep/releases/latest/download/Install-Death-Road-Together.cmd)** and **double-click it**.
3. Windows may warn you the first time ("Windows protected your PC"). Click **More info**, then **Run anyway**.
4. The installer finds Death Road to Canada through Steam, downloads the newest version, checks it and installs it. When it says **is installed**, press Enter to close it.

   ![The installer](docs/images/installer.png)

5. **Press Play** on Death Road to Canada in Steam.

   **Windows says "An Application Control policy has blocked this file"?** That's Windows 11's *Smart App Control*: it blocks the mod because the mod isn't code-signed. Open *Windows Security* → *App & browser control* → *Smart App Control settings*, set it to **Off**, and press Play again. The installer tells you at the end if your PC has it on. On most PCs it can't be turned back on without resetting Windows; Microsoft Defender keeps protecting the PC either way.

This installs into the same place as the other Death Road Together and replaces it. **Everyone in a lobby needs this same version** (it shows in the top-left corner of the title screen).

<details>
<summary>Install by hand instead</summary>

Download `Online-Mod.zip` from the release. Open the game's folder (Steam: right-click the game → *Manage* → *Browse local files*) and put the zip's `Online Mod` folder in it, next to `prog.exe`. Then run `Online Mod\Setup Online.cmd`.
</details>

## Updating

You don't need to download anything again. When a new version is out, a pulsing **NEW UPDATE** button shows in the bottom-right corner of the title screen. Click it: the game closes, installs the update and starts again by itself. Running the installer again also updates.

![The NEW UPDATE button](docs/images/new-update.png)

## Playing together

1. **The host (player 1) presses INVITE FRIENDS.** Steam's own invite window opens (if the Steam overlay is on): pick friends there. Behind it is the mod's invite screen:
   - **STEAM FRIENDS**: pick friends from the mod's list instead. They accept the Steam invite.
   - **COPY FRIEND CODE**: send the code (`DRT-...`) to friends. They copy it, press **INVITE FRIENDS** (or EXTRA's multiplayer settings) and choose **JOIN WITH FRIEND CODE**. **NEW FRIEND CODE** makes a new one, so old codes stop working.
2. **Everyone picks their survivor** by clicking their own card.
3. **The host presses PICK GAME MODE** and picks the mode. Everyone sees which mode it is.
4. **Everyone presses READY UP** (the host too). A paint blob in your colour shows on your card when you're ready (P1 gold, P2 purple, P3 cyan, P4 green). Press it again if you're not ready after all.

   ![Two friends ready, the host about to pick the mode](docs/images/lobby-ready.png)

5. **When everyone is ready, a 5-second countdown starts**, then the run starts on every PC at once.

   ![The countdown](docs/images/lobby-countdown.png)

**Same view for everyone.** In a shared run every PC shows the same 16:9 view of the world, scaled to fit your window (a window of another shape gets black bars). The run also uses the host's custom characters as the people you can meet on the road; your own come back when the run ends, and nothing is saved over them. It plays with the host's unlocks and shop upgrades too: yours come back when it ends, with what you earned in the run added.

**Joining a run that's on.** A friend who accepts an invite while the others are on a run waits at their title (*THE RUN IS ALREADY ON*). At the run's next stop on the road, everyone's game picks the run back up from that spot with them in (it takes about half a second). They play a free teammate, or their own survivor if there's none. The host can invite from the pause menu too (**INVITE FRIENDS**).

**If a connection drops,** the game reconnects by itself and that player is back in at the next stop with their survivor. Meanwhile the run goes on, and their survivor stays with the team. If the host leaves, the run ends and everyone goes back to the title.

**In the run:** the mouse works in the menus: point at a choice to move your cursor there and click to vote, click the game's own buttons, and click in the pause menu. Esc opens a pause menu on your screen only. The run keeps going for everyone else, so be quick. **LEAVE THE RUN** takes you back to the title. When a run ends, everyone goes back to the lobby and can start another.

**Votes.** Road events are voted on. Your vote lands on your choice as a spray-paint tag in your colour.

![A vote tag](docs/images/vote-tag.png)

**Ties roll a d20.** Any tie for the most votes is settled by a d20 per tied choice.

![The d20 tie-break](docs/images/d20.png)

## Known problems

- **Out of sync.** Every PC runs the whole game, and the games are checked against each other every frame. If they ever differ (zombies in different places on two screens), the top of the screen says *Out of sync... correcting*, and a moment later the host's version is copied to everyone (*Back in sync*). A report of what differed is saved to `split-report.txt` in the `Online Mod` folder: send it to us, it shows what caused it.
- **If a join fails**, the title screen says why for 10 seconds. "Your game files differ from the host's" means something in one game folder is changed or extra (often a leftover from another mod): both players run Steam's *Verify integrity of game files*, remove any extra files, and run the installer again.
- **"An Application Control policy has blocked this file" (0x11C7) when pressing Play** means Windows 11's *Smart App Control* is blocking the mod: its files aren't code-signed. Open *Windows Security* → *App & browser control* → *Smart App Control settings* and set it to **Off**, then press Play again. On most Windows versions it can't be turned back on without resetting Windows; Microsoft Defender keeps protecting the PC either way. To play the normal game instead, run Steam's *Verify integrity of game files*.
- **CHECK GAME FILES** (in EXTRA) lists what in your game folder differs from a clean install of this version: extra, missing or changed files. It runs by itself when a join fails because of game files. The full list goes to `Online Mod/game-files-check.txt`; nothing is uploaded.

## Removing it

Run `Online Mod\Remove Online.cmd` in the game's folder, or use Steam's *Verify integrity of game files*.

## For developers

- `src/online/`: the online DLL (C++, built with Zig): networking, lobby, the guest's view, votes
  (`vote_dice.h`, `vote_paint.h`), sound (`sound_sync.h`), lighting (`light_sync.h`), updates (`update.h`).
- `Online Mod/`: the in-game installer, launcher and game scripts. `install.ps1`: the one-click installer.
- `tests/`: protocol tests, and a bench that runs 2-4 copies on one PC as different fake Steam users
  (`tests/fake_steam`, `tests/two_copies.ps1`).
- `tools/build_dll.sh` builds the DLL (running the tests first); `tools/package.py <version>` makes `Online-Mod.zip`.
- `docs/re/`: notes on the game's internals. `NEXT.md`: where work stands.

Building needs Windows, Python, Zig 0.14.1 and the Steamworks SDK headers
([rlabrecque/SteamworksSDK@df2baab](https://github.com/rlabrecque/SteamworksSDK/tree/df2baabf574a738ef1ea90a7e89339107fc0a279/public/steam)).

![How the name was chosen](docs/how-it-got-its-name.png)

## License

Death Road Together's own code is under the [PolyForm Noncommercial License 1.0.0](LICENSE), and its own artwork, audio and other non-code material are all rights reserved. Code from DR2C-Online is used with permission under its own license and credit line: see [LICENSE-DR2C-Online.md](LICENSE-DR2C-Online.md). The game and its files belong to their owners.
