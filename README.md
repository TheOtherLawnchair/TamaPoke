# TamaPoke

[![Flash in browser](https://img.shields.io/badge/flash-in%20browser-FF6B00?logo=googlechrome&logoColor=white)](https://theotherlawnchair.github.io/TamaPoke/web/)
[![MakerWorld](https://img.shields.io/badge/MakerWorld-3D%20case-00AE42?logo=bambulab&logoColor=white)](https://makerworld.com/es/models/2937822-tamapoke-a-pokemon-pokeball-tamagotchi)
![Board](https://img.shields.io/badge/board-ESP32--S3%20round%20AMOLED-E7352C?logo=espressif&logoColor=white)
![Firmware](https://img.shields.io/badge/firmware-v4.1-8A2BE2)
![Code](https://img.shields.io/badge/code-MIT-blue)
![Languages](https://img.shields.io/badge/languages-8-FFCB05)
[![Stars](https://img.shields.io/github/stars/TheOtherLawnchair/TamaPoke?style=flat&logo=github&color=yellow)](https://github.com/TheOtherLawnchair/TamaPoke/stargazers)

A Pokémon tamagotchi for the
**Waveshare ESP32-S3-Touch-AMOLED-1.75** (round 466×466 AMOLED, CO5300 driver
over QSPI, CST9217 touch over I2C). Raise any of the 809 Pokémon across 7 regions
(Kanto–Alola), evolve them, train them, battle gym leaders, and complete the Pokédex (shinies included).

> ### 🙏 Fork lineage
>
> TamaPoke was created by **Quique Tortosa** — [**socquique/TamaPoke**](https://github.com/socquique/TamaPoke):
> the firmware, the sprite pipeline, the six-language UI, the web installer, the
> whole thing. If you like this, go **[star the original](https://github.com/socquique/TamaPoke)**.
>
> This fork builds directly on [**crenberries428/TamaPoke**](https://github.com/crenberries428/TamaPoke)
> by **Cheng Ren** (which expanded the dex to 809 across 7 regions, biomes, jukebox, and LAN battles)
> and [**DylanPDao/TamaPoke**](https://github.com/DylanPDao/TamaPoke) by **Dylan Dao**.
> MIT, on the same terms as all of the above.

> **Personal, non-commercial fan project.** Code is MIT; the sprites are from
> PMD SpriteCollab (CC BY-NC, Pokémon © Nintendo/Game Freak), and the 3D case is
> CC BY-NC-SA. See **[License](#license)** and **Credits**.

🔴 **3D-printed Pokéball case + print profiles → [on MakerWorld](https://makerworld.com/es/models/2937822-tamapoke-a-pokemon-pokeball-tamagotchi)** · flash this fork in your browser → **[web installer](https://theotherlawnchair.github.io/TamaPoke/web/)**

## What's different in this fork

Compared to upstream [`crenberries428/TamaPoke`](https://github.com/crenberries428/TamaPoke):

- **Step counting & QMI8658 IMU removed:**
  - Stripped the QMI8658 accelerometer driver (`imu.h`/`imu.cpp`), gait detector (`steps.h`/`steps.cpp`), curved left-edge step plate & 10,000-step rim arc, daily step milestones/rewards, `STEPS <n>` serial command, and obsolete step strings across all 8 languages.
  - **`Route 1`** in the Jukebox (previously unlocked at 1,000 steps in a day) is now **unlocked from the start**, matching `Title Screen`.
  - **Save-compatible:** Existing NVS saves and `EXPORT`/`IMPORT` backups containing legacy step keys (`stps`, `sday`, `stpc`) load safely and simply ignore them.
- **Cleaned-up home screen & hamburger menu UX:**
  - Removed the clock and battery icon from the top line of the main screen, leaving only a compact, centered **`☰` hamburger menu icon**.
  - Put the **Pokémon name alone** on the big header line and moved **`Lv. X`** cleanly to the line below it (removing the redundant `"It's happy"` default text while keeping urgent/transient alerts).
  - Removed the side and bottom swipe-hint chevrons and Pokéball/diamond subicons so the animated biome scenery shines uninterrupted (all swipe gestures still work identically).
  - Inside the hamburger menu, replaced the redundant **Stats** button with a live **battery status header** (color-coded icon, charging bolt, and percentage) and removed the scary red **RETIRE** button from below Settings (long-pressing the creature for 3 seconds still brings up release/retire safely).
  - Updated the **Party** screen footer to match every other menu (`tap: back` instead of a non-responsive `CLOSE` box), with tapping anywhere outside the slots or `BOX` button reliably backing out.
  - Reordered **Settings** pages to **Volume → Brightness → Wild Regions → Language → Time → Wi-Fi → About** so daily toggles come first.
  - **Phone QR Wi-Fi Setup & 3:00 AM Automatic OTA Updates:** Open **Settings → Wi-Fi** and tap **`SETUP WI-FI`** to broadcast a temporary `TamaPoke-Setup` hotspot with a **2-step auto-advancing QR code** (Step 1 joins the hotspot; the moment a phone connects, Step 2 shows a `http://192.168.4.1` QR code as a fallback if Android suppresses the captive-portal popup). The mobile setup page scans nearby **2.4 GHz** networks so you never type on the watch screen. Wi-Fi stays **completely OFF** during normal play and only spins up briefly at **3:00 AM** (when **Auto-OTA** is enabled and USB is plugged in or battery ≥ 25%) or on **`CHECK NOW`** to download and SHA-256-verify new firmware directly from GitHub Pages into the inactive 3 MB OTA slot (with silent screen-off reboot at 3 AM and ESP-IDF rollback protection).
  - Added **Box Bulk Release Mode** (hold any occupied Box slot for ~1.5 s to toggle multi-select across Box pages with bottom **Cancel** and **Release (N)** buttons), ensured every Box Pokémon (egg-hatched or wild, even with a full 6/6 party) opens its detail sheet with **Release**, and automatically **compacts/backfills** the Box after releasing or withdrawing so no blank holes are left behind.
  - Moved the `"joined the party!"` banner into the farewell/release ceremony itself so it never blocks or obscures the waiting egg screen afterwards.
- **Endless escalating Speed Dodge Run:**
  - Replaced the short 15-second timed dodge run with an **endless 3-heart arcade run** where boulder speed (`1.0x` → `2.7x`), spawn rate, and double-rock density climb smoothly the further you get.
  - Added **golden bonus orbs (`+5 pts`)** in open lanes for risk-reward weaving, anti-teleport fairness on consecutive double-rock rows, snappier lane switching, and a `0.9 s` post-hit invulnerability window so you can reposition instead of getting combo-hit.
- **Interactive Wild Biome Encounters, Explore Field Trips, Catching & Poké Ball Economy:**
  - **Wild Spawns & Rebalanced Biome Odds:** Unevolved base-form Pokémon appear in the mid-ground across all 7 biomes (Meadow, Beach, Forest, Volcano, Mountain, Snow, Graveyard) on an unpredictable **30–90 minute triangular RTC timer** (10-minute silent active window + 60-second wake grace period) with a **1/64 shiny rate** (sparkle animation + `*!` badge). Rare rates use a dynamic per-biome cap (`min(biomeCap, 100·R/(2·C+R), 4·R)` — `12%` Meadow/Mountain/Volcano/Snow/Graveyard, `8%` Beach/Forest), secondary-type crossover for tiny biomes (**Volcano**, **Snow**, **Graveyard** only), and anti-sniper Meadow Common fallback whenever a biome has `0` Commons. **Starters, Baby Pokémon, Legendaries/Mythicals, evolved forms, and split evolutions** never spawn wild (Egg-only / evolution-only). PSRAM-safe: passive background biome residents temporarily step aside while a wild sprite is loaded.
  - **Interactive Split-Evolution Choice UI:** When **Eevee**, **Tyrogue**, **Slowpoke**, **Poliwhirl**, **Gloom**, **Wurmple**, or **Clamperl** reaches its evolution threshold, tapping Evolve opens a touch-friendly **Evolution Choice picker** (2–3 options on one screen, or a swipe/tap-paginated 2×2 grid for Eevee's 8 forms) showing thumbnails, `NEW` vs. registered Pokédex badges, and `"Keep Form"` — automatically filtered by installed microSD sprite packs. Split targets (**Hitmonlee/Hitmonchan/Hitmontop, Slowking, Politoed, Bellossom, Cascoon, Gorebyss**) are evolution-only and no longer hatch from eggs (**Tyrogue** hatches from eggs; **Shedinja** remains egg-hatchable).
  - **Wild Regions Filter (Settings):** New swipeable **Wild Regions** page in Settings (`6` pages total) with multi-select toggles for all 7 regions (Kanto–Alola). Regions missing a microSD sprite pack are automatically disabled and excluded, along with spriteless species.
  - **Explore (Field Trip) Mode:** Open **Explore** from the hamburger menu to travel to any biome (`-10 ENE`; **Return Home** is free). A **3-tier dual-type habitat affinity matrix** (Native / Neutral / Hostile / Graveyard Spooked) governs stat drain, Restless Sleep, overnight auto-return Home, and **3-strike retreats** whenever a stat hits `≤ 10` away from home.
  - **Wild Battles, Catching & Box-to-Active Raising:** Tapping an active wild Pokémon starts a turn-based wild battle (`-10 ENE`, or `-15 ENE` in Hostile biomes) with a **`BALL`** action opening a Poké / Great / Ultra / Master Ball picker, animated throw arc, 1–3 shake wobbles, and latched capture ball. KO wins award `+1–2` stat training + a guaranteed `+1 Poké Ball` (plus a 15% chance for `+1 Great Ball` on Rare wild KOs). Caught wild Pokémon are stored in the **Box** at Level 1 with `0` training and fresh standard IVs (`8–31`, shiny floor `20`), and can be chosen via **`RAISE FROM BOX`** whenever a new egg waits (while retired pets remain strictly frozen).
  - **Rebalanced Poké Ball Economy & Visual Reward Badges:** Existing and new saves start with **5 Poké Balls** and earn balls across daily first care (`+4`), guaranteed wild KOs, 3-hour wellbeing Pickup, daily minigame variety & `+18` cap runs, Gyms, Elite Four/Champions, per-pet medals, evolutions, proper Farewells, streak milestones, and every 50 Pokédex registrations — with context-aware inline badges on result screens and floating home-screen reward pills. See [Wild Encounters, Biome Exploration & Poké Balls](#wild-encounters-biome-exploration--poké-balls) below for the exact numbers.
- **Private-Group Async Community System (`/server` + Firmware `v4.1`):**
  - Self-hostable **Docker Compose + FastAPI + SQLite (WAL)** relay in [`server/`](server/README.md) with PBKDF2-hashed private group passcodes, strict `groupCode` isolation, idempotent `POST /sync`, and Dockge + Cloudflare Tunnel instructions. When unconfigured, all social features stay completely dormant with zero Wi-Fi wakeups.
  - **Battery-Optimized Burst Sync:** Wi-Fi stays **OFF** during normal gameplay. Sync runs asynchronously on Core 0 in brief bursts (on wake with a 60-min cooldown, every 30 min while USB charging, on manual **Sync Now**, and immediately after a Raid attempt or Trade confirmation), skipping auto-sync below 15% battery unplugged with a 5-second timeout, exponential fast-fail backoff, and NVS offline event queueing. Configure both Wi-Fi and Group Relay together via the phone QR portal (**Settings → Wi-Fi → SETUP WI-FI**) or over serial (`GROUP <url> <code> <pass>`).
  - **Weekend Co-Op Raid Bosses:** Fixed weekend window (Fri 5:00 PM ET – Sun 11:59 PM PT) rolling 1 of 53 Gen 1–3 bosses (~70% Final Forms, ~30% Legendaries/Mythicals; Snorlax/Slaking/Blissey excluded; 12-week no-repeat). Locked **Lv 73** boss (IV 16, `0` ATK/SPE training, `15` DEF/SpD training, offense smoothed toward `100`, bulk smoothed toward `95`, `0.65×` Speed, `0.65×` outgoing damage on Turns 1–9, curated 65–90 BP kit with non-Dark coverage for Psychic bosses, and **Turn-10 Boss Enrage** ramping `1.5^(turn-9)` damage while bypassing immunities/resistances) with shared group HP (`round(19.0 × smoothedLv73Hp × activeMembers)`), 2 attempts per weekend with a 24h heal cooldown (retreating or rebooting mid-fight consumes the attempt), unified 1–3 Pokémon squad picker (Active Pet → Party → Box sorted by Lv desc), atomic delta damage, single color-coded GO-style home-screen Raid Icon next to the Level line (Crimson = ready, Gray = healing, Gold = claim reward), and stacked **Raid Blessing / Golden Egg** victory rewards (`+3 Ultra Balls`, `+1 Raid Victories`, guaranteed 31 IV, and Runaway Curse neutralization).
  - **Cross-Country Playdates, Care Packages, Curated Postcards & 2-Way Mailbox Trading:** Visiting brothers' Pokémon appear for 10 min on wake (strict 11-min clear runway before `nextSpawnEpoch` without shifting wild timers, `+10 JOY / +1 Bond / +1 Poké Ball`), 1 Care Package per brother/day (**Cheer**, **Treat**, or **Gift a Ball** from your bag), curated Milestone Postcards (**Shiny**, **Final-Form Evolution**, **Raid Victory**, 72h expiry + one-tap **Send Cheers**), and **2-Way Mailbox Trading** for any Box Pokémon (locked Outbox, Link Cable swap animation, 7-day auto-expiry, and permanent **`OT` tags** preserved across raising, evolutions, and Party retirement).
- **Browser Web Installer & Built-in Assets:**
  - Live one-click browser installer at **[`https://theotherlawnchair.github.io/TamaPoke/web/`](https://theotherlawnchair.github.io/TamaPoke/web/)** (flashes our `v4.1` firmware without erasing existing saves, and uploads any of the 7 PMD SpriteCollab region sprite packs to the microSD over Web Serial).
  - **What's built into the firmware vs. microSD:** Game Boy chiptune music (`music.h` + `gbsynth.cpp`), Pokémon cries (`cries.h`), all 7 animated biome backgrounds (`drawScene`), battle backgrounds (`backs.h`), gym badges (`badges.h`), trainer avatars (`avatars.h`), and fonts (`uifont.h`, `cjkfont.h`) are **all compiled directly into the firmware**. Only the animated PMD SpriteCollab Pokémon sprites (`web/sprites-*.pak`, unmodified TPK2 format) are loaded onto the microSD card.

## Screens

All shots are straight off the 466x466 round panel, rendered headlessly by the
emulator (`tools/emu/tamapoke-emu --shot <name>`), so they are exactly what the
hardware draws.

### Starting out

| Pick a region | ...then its starter | Johto's three |
|---|---|---|
| <img src="docs/screens/region.png" width="240"> | <img src="docs/screens/starter.png" width="240"> | <img src="docs/screens/starterj.png" width="240"> |

A new game asks which region you are playing before it asks which creature you
want. The choice sets both: you pick from that region's three starters, and it
becomes where your eggs come from afterwards (changeable later on the egg's
region pill). Existing saves never see this screen -- it only appears when the
Pokedex is empty.

### Raising one

| Your creature | Its egg | Moves it knows |
|---|---|---|
| <img src="docs/screens/main.png" width="240"> | <img src="docs/screens/egg.png" width="240"> | <img src="docs/screens/moves.png" width="240"> |

The egg carries a **region pill** — pick whether it hatches from Kanto, Johto,
Hoenn or all three. Switching keeps the rarity it was granted and remembers each
region's answer, so it cannot be flipped to farm a legendary.

*(Note: This fork removes the QMI8658 accelerometer step-counting system, daily step milestones, and left-edge step plate. `Route 1` in the Jukebox is unlocked from the start.)*

### Day, dusk, night

| Day | Sunset | Night |
|---|---|---|
| <img src="docs/screens/sky_day.png" width="240"> | <img src="docs/screens/sky_sunset.png" width="240"> | <img src="docs/screens/sky_night.png" width="240"> |

The sky follows the clock: a haloed sun and drifting clouds by day, a crescent
moon and twinkling stars at night. The boot title card is `docs/screens/splash.png`.

### Battling

| The fight | Choosing a team | Winning |
|---|---|---|
| <img src="docs/screens/btlmenu.png" width="240"> | <img src="docs/screens/pick.png" width="240"> | <img src="docs/screens/win.png" width="240"> |

Turn- and move-based, with the real type chart, ailments and STAB. Real Game Boy
battle music plays throughout.

### Five regions

| Pick a ladder | Johto's gyms | LAN battle |
|---|---|---|
| <img src="docs/screens/gympick.png" width="240"> | <img src="docs/screens/gymsj.png" width="240"> | <img src="docs/screens/lanready.png" width="240"> |

Kanto, Johto, Hoenn, Sinnoh and Unova each have eight leaders, an Elite 4 and a
champion, on easy and hard. Four of the five are the games' own teams, checked
against the pokecrystal, pokeemerald and pokeplatinum disassemblies -- **0
differences across all 39 trainers**, re-checkable with
`tools/verify_rosters.py`.

**Unova is the exception and says so.** pret has no Gen 5 disassembly, so that
ladder is written from knowledge rather than from the game's own tables;
`verify_rosters.py` prints it as NOT VERIFIED rather than letting a clean run
imply otherwise. It follows Black 2 / White 2, which unlike Black/White has no
version- or starter-dependent leaders.

Sinnoh follows **Platinum**, where Fantina is the *third* gym rather than
Diamond/Pearl's fifth; the level ramp only runs 14/22/26/32/37/41/44/50 that
way. Same reasoning that makes Hoenn Emerald throughout.

### Collecting

| Pick a region | Kanto | Johto |
|---|---|---|
| <img src="docs/screens/dexpick.png" width="240"> | <img src="docs/screens/gallery.png" width="240"> | <img src="docs/screens/gallery2.png" width="240"> |

| Trainer card | Johto badges | The box |
|---|---|---|
| <img src="docs/screens/player.png" width="240"> | <img src="docs/screens/player2.png" width="240"> | <img src="docs/screens/box.png" width="240"> |

### Jukebox

Tap the name, then **Jukebox**. Nine Pokémon Red/Blue tunes, played on the
built-in Game Boy synth. Tap a song to play it, and tap it again to stop it.
The song keeps playing after you leave the screen. It stops when the screen
goes off or the creature goes to bed, and a battle replaces it with the battle
theme. Swipe left/right to page; swipe up/down to go back. Locked songs show
what unlocks them (see [the numbers](#jukebox-songs-and-listening)).

| Jukebox | Locked songs | Dancing |
|---|---|---|
| <img src="docs/screens/jukebox.png" width="240"> | <img src="docs/screens/jukebox2.png" width="240"> | <img src="docs/screens/dance.png" width="240"> |

### Settings

Tap the name, then **Settings**. It is seven swipeable pages (Volume, Brightness, Wild Regions, Language, Time, Wi-Fi, About); swipe
left/right to move between them, and the dots show where you are. Only the clock
needs **OK** to apply; sound, brightness, language, wild region, and Auto-OTA toggles take effect the moment you
touch them.

| Time | Volume | Brightness |
|---|---|---|
| <img src="docs/screens/set_time.png" width="240"> | <img src="docs/screens/set_volume.png" width="240"> | <img src="docs/screens/set_bright.png" width="240"> |
| Set the hour and minute | Sound on/off, a draggable 0–100 volume slider, and a TEST beep at the chosen level | Screen brightness 1–10; sleep and idle dimming only ever go below it |

| Language | Chinese UI | |
|---|---|---|
| <img src="docs/screens/set_lang.png" width="240"> | <img src="docs/screens/set_lang_zh.png" width="240"> | The About page shows the firmware version |

## Status

Running on hardware. Implemented: 809 species + shinies animated from microSD, full
life cycle (egg by rarity → evolution → farewell/release/runaway, each gated
behind a decision dialog), **wild biome encounters, Explore field trips, catching, Box-to-Active raising, and Poké Ball economy**, bred-Pokédex with gallery, battle stats (IVs +
training), retention hooks (streak / bond / medals / name), biome + real-time
backgrounds, brace-and-block / endless dodge-run / training-bag minigames, animated bath, RTC with offline
progression, battery (AXP2101) and PWR button, anti-burn-in dimming,
**sound (ES8311) with a volume slider**, adjustable **brightness**, **8 UI languages (English default)**, **starter choice on
first run**, and a one-click **web installer**.

Pending: 24–48 h soak test. See **Roadmap**.

## Game manual (the actual numbers)

A quick reference to how the game really works (values straight from the code).

### Time & leveling
- **1 real minute = 1 in-game minute.** Your Pokémon gains **+1 level every hour**
  of real time. Leveling is purely time-based — caring well doesn't speed it up,
  but neglect *delays evolution*.
- **Level caps at 100**, reached at 4 days 3 hours. Farewell is only *offered* at
  3 days (level 73) — **not a deadline**: your Pokémon is still growing, and
  declining it to reach 100 is a real choice. Declining re-offers a day later.
- It keeps **aging while powered off** (the RTC runs), catching up to **2 weeks** max.

### The four stats (0–100)
Needs: **FOOD**, **JOY**, **ENE** (energy), **HYG** (hygiene). Start 80 / 80 / 80 / 100.
While **awake**, per minute:

| Stat | Drain/min | Notes |
|---|---|---|
| FOOD | −1 | (−2 every 2nd minute) |
| ENE | −0.5 | −0.5 extra if overweight (weight > 50 → sluggish) |
| HYG | −0.5 | **−2 more per poop** on screen (max 3 poops) |
| JOY | −0.5 | **−1 extra** if FOOD < 30, **−1 extra** if HYG < 30 |

Needs drain at half the old rate: the full step lands every 2nd minute (`DRAIN_EVERY`).

- ~**7.5 %/min** chance to poop (only if FOOD > 40). Poops tank hygiene fast.
- **Care slip-up** = letting any stat hit **≤ 10** (60-min cooldown so it counts once).
  Each slip-up **delays evolution by 1 level** and cools the bond by 1.

### Actions
- 🍎 **Berry** (3 flavors): +25 FOOD. Each species has a **hidden favorite flavor**
  → +35 FOOD, +10 JOY, ♥, bond, and it gets revealed.
- 🍬 **Candy:** +10 FOOD, +12 JOY, but **+12 weight** (fattening).
- 🛡️ **Brace and block (minigame):** a 20 s fight that trains **DEFENSE** (5 points = 3
  training pts, cap +18/session) and gives **+5 JOY, plus 2 per point** (max +35), −ENE,
  burns weight. Orbs telegraph from the left, right or above along a dotted path; tap
  that third of the panel to raise a shield, which holds 0.32 s and can only go up every
  0.24 s. A block is **2 pts**, a **parry** (shield raised within 90 ms of impact) is
  **3**, plus +1 per 4 clean blocks in a row (max +2). From halfway in, some attacks come
  (about 1 in 4) as a pair from two sides, 0.38 s apart. The pace climbs (flight time
  1.25 s → 1.0 s). A hit costs a heart, four end the run. Tapping the top quits and keeps what was earned.
- 🎯 **Dodge run:** an endless escalating run that trains **SPEED**. Rows of boulders come
  down three lanes; tap a third of the panel to dodge, and weave into golden star orbs
  for **+5 bonus pts**. Every row leaves at least one lane open, with anti-teleport fairness
  on consecutive double-rock rows. Each row dodged is **2 pts** plus a streak bonus (+1 per
  5 clean rows, max +4). Speed, spawn rate, and double-rock density climb smoothly as dodges
  increase. You have **3 hearts** (a crash costs 1 heart, briefly stuns for 0.2 s, and grants
  0.9 s of invulnerability); losing all 3 hearts (or swiping away) banks your score (2 points
  = 1 training pt, cap +18/session).
- 🥊 **Training bag:** a 10 s timing game that trains **STRENGTH** (3 points = 1 training
  pt, cap +18/session), and tires it. The bag swings like a pendulum, speeding up from
  a 1.5 s to a 1.0 s period, and only a tap as it crosses the line scores: **PERFECT**
  (within 50 ms of the line) = 5 pts, **GOOD** (within 120 ms) = 3 pts, plus a streak
  bonus of +1 per 3 clean passes (max +3). A mistimed tap scores nothing, breaks the
  streak and locks taps for 0.32 s, so mashing earns nothing; a pass with no tap also
  breaks the streak. Tapping the top quits and keeps what was earned.
- 🎵 **Jukebox:** an awake creature dances while a song plays, and every
  **5 minutes** of listening gives **+3 JOY**, up to **30 minutes a day**
  (**+18 JOY** a day at most). The daily allowance resets with the clock's day.
  The song only counts if you can hear it: sound on and volume above 0.
- 🫧 **Bath:** clears poops, HYG → 100.
- 👆 **Pet it:** +5 JOY + bond.
- 🌙 **Sleep:** rest — ENE **+6/min**, needs drain ~**4× slower** with floors
  (FOOD 30 / JOY 35 / HYG 45). No poops, no slip-ups, can't run away while asleep.
  **Screen off + between midnight and 06:00 puts it to sleep**, and it stays
  asleep until you turn the screen back on -- it wakes when *you* do, not at a
  fixed hour. Re-checked every minute, so a device put down at 23:00 nods off
  when midnight comes. The
  evening is deliberately outside the window -- a six-hour night is the only part
  of the day you are not expected to be around. The light
  button beats both: a creature you sent to bed stays there.

### Jukebox songs and listening

Songs unlock for the player, not the creature. Once unlocked, a song stays
unlocked through every new egg.

| Song | Unlocks when |
|---|---|
| Title Screen | always |
| Pallet Town | your first creature hatches |
| Route 1 | always (unlocked from the start) |
| Pokémon Center | your best care streak reaches 3 days |
| Lavender Town | a creature leaves you (farewell, release or runaway) |
| Wild Battle | 8 gym badges (easy and hard both count) |
| Trainer Battle | 4 gym badges |
| Gym Leader | your first gym badge |
| Victory | your first gym badge |

Listening: **+3 JOY per 5 minutes** awake with a song audible, capped at **30
minutes a day** (+18). Asleep, the song stops, so there is no listening joy.

### Wild Encounters, Biome Exploration & Poké Balls

#### Wild spawn rules & RTC timer
- **Eligible pool & Egg-only exclusions:** Unevolved base-form Pokémon only (`R_COMUN` / `R_RARO`), excluding:
  - All **Legendaries & Mythicals** (Egg-only), all **Evolved forms** (including split-evolution targets), all **Starters** (Gen 1–7, Egg-only + initial starter pick), all **Baby Pokémon** (Pichu, Cleffa, Igglybuff, Togepi, Tyrogue, Smoochum, Elekid, Magby, Azurill, Wynaut, and Gen 4 babies — Egg-only), **Shedinja** (remains egg-hatchable, blocked from wild spawns), spriteless species (`noart.h`), and regions unchecked in **Settings → Wild Regions** (or missing their microSD sprite pack).
- **Biome matching & tiny-biome secondary typing:** **Meadow**, **Beach**, **Forest**, and **Mountain** match strictly on primary type (`DexEntry::biome`). **Volcano** (`Fire`), **Snow** (`Ice`), and **Graveyard** (`Ghost`) also include eligible base forms whose **secondary type** matches that biome (e.g., Houndour in Volcano, Sneasel & Lapras in Snow, Sableye in Graveyard).
- **Dynamic Rare rate & anti-sniper cap:** Instead of a flat split, each biome calculates:
  `rarePct = min(biomeCap, (100 × R) / (2 × C + R), 4 × R)`
  where `biomeCap` is **12%** for Meadow, Volcano, Mountain, Snow, and Graveyard (effectively `8%` in Volcano/Snow/Graveyard with 2 Rares via `4 × R`) and **8%** for Beach and Forest. If an active biome + enabled regions yields **0 Commons and 1+ Rares** (e.g., Kanto-only Snow with only Lapras, or Johto-only Graveyard with only Misdreavus), Rare stays strictly capped at `min(biomeCap, 4 × R)` and the remaining `100% − rarePct` rolls from the **Meadow Common pool** across enabled regions (falling back to any enabled-region Common if Meadow is also empty).
- **Shinies:** **1/64 shiny chance** — shiny wild spawns animate with golden sparkles and a `*!` badge on the home screen.
- **Unpredictable RTC timer:** Each wait uses a triangular distribution from **30 to 90 minutes** (peaking at 60 minutes), persisted in NVS across sleep and reboots.
- **10-minute silent window & 60 s wake grace:** A wild Pokémon stays for **10 minutes** strictly on the RTC clock whether the screen is on or off. Missing it despawns silently and schedules the next 30–90 min wait. Waking the screen while a wild Pokémon has `< 60 s` left extends the window to 60 seconds so it never vanishes in your face.
- **Suppression & travel:** Wild spawns never interrupt eggs, sleep, or Evolution/Farewell/Runaway decision prompts. Changing biomes never resets or accelerates the wait timer; traveling while a wild Pokémon is on screen despawns it and rolls the next 30–90 min wait.

#### Explore (Field Trip) mode & habitat affinity
Open **☰ → Explore** to travel to any of the 7 biomes (**−10 ENE**; **Return Home** is free). Affinity is checked against **both** of your active Pokémon's types (**Native** overrides **Hostile**; otherwise **Neutral**):

| Biome | Native types | Hostile types |
|---|---|---|
| **Meadow** | Normal, Electric, Fighting, Poison, Psychic, Fairy, Flying | None |
| **Beach** | Water, Dragon | Fire, Ground, Rock |
| **Forest** | Grass, Bug, Dark | None |
| **Volcano** | Fire | Ice, Water, Grass, Bug |
| **Mountain** | Rock, Ground, Steel | Electric, Grass, Bug |
| **Snow** | Ice | Fire, Grass, Bug, Dragon, Ground |
| **Graveyard** | Ghost, Dark, Psychic | All other types (**Spooked**) |

- **Native (Home or matching biome):** `1.0×` drain, normal passive wellbeing DEF gain, normal sleep, no stress retreats.
- **Neutral (Away):** `1.25×` FOOD, `1.5×` ENE, `1.0×` JOY drain; no passive DEF gain; daytime manual sleep recovers `+4 ENE/min` (cap `80`).
- **Hostile (Away):** `1.5×` FOOD, `2.0×` ENE, `2.0×` JOY drain (**Graveyard Spooked:** `1.0×` FOOD, `1.25×` ENE, `2.5×` JOY); no passive DEF gain; wild battles cost **−15 ENE** (vs. **−10 ENE**); daytime manual sleep is **Restless Sleep** (`+3 ENE/min` cap `60`, `−0.5 JOY/min`).
- **Overnight auto-sleep (00:00–06:00, screen off):** Automatically brings your pet back **Home** before sleeping so overnight sleep never causes hostile wipes.
- **Retreats & 3-strike lockout:** If any stat hits **≤ 10** while away in a Neutral or Hostile biome (including during Restless Sleep), your pet takes the normal care slip-up (`+1` evolution delay, `−1` bond), immediately flees **Home**, and increments its strike counter (**Retreats: X/3**). At **3/3**, that Pokémon refuses away travel for the rest of its life.

#### Wild battles, catching & Box-to-Active raising
- **Wild battles:** Tap the wild Pokémon on screen to fight (level `clamp(pet.level + rand(-4..+2), 1, 75)` with legal level-up moves and the classic Wild Battle theme). Choose **`BALL`** in wild battles to pick a ball; catch chance is:
  `base (0.20 Common / 0.06 Rare) × HP factor (1.0–3.0×) × Status (2.0× Sleep/Freeze, 1.5× Para/Burn/Poison) × Ball (1.0× Poké / 2.0× Great / 3.5× Ultra)`, clamped to `[3%, 95%]` (**Master Ball = 100%**).
- **KO & loss outcomes:** Winning by KO grants **+1–2 training points** in the foe's highest base stat (or a random non-maxed trainable stat if HP is highest, clamped to IV ceiling), a **guaranteed `+1 Poké Ball`**, and a **15% chance** for `+1 Great Ball` on **Rare** wild KOs (displayed inline on the victory screen). Losing costs **−10 JOY / −10 ENE** and the wild Pokémon flees.
- **Box-to-Active raising:** Caught wild Pokémon register in the Pokédex (normal/shiny separately), roll standard IVs (`8–31`, shiny floor `20`, no streak/bond bonus), start at **Lv. 1** with **0 training**, and go into the **Box** (if full, prompts to replace a Box slot or let it go—never silently overwrites). Whenever a new egg is waiting (after your first starter), tap **`RAISE FROM BOX`** (or open its Box detail sheet and tap **`RAISE`**) to raise that wild base form from Level 1 as your new companion. Retired pets remain strictly frozen.

#### Poké Ball economy
New and migrated saves start with **5 Poké Balls** (and `0` Great / Ultra / Master). Current counts appear on the Trainer card and inside the battle `BALL` bag; earning balls displays inline icon badges on result screens or a floating pill on the home screen (suppressed when already at cap):

| Ball | Mult | Cap | How to earn |
|---|:---:|:---:|---|
| **Poké Ball** | `1.0×` | 30 | `+4` daily first care · `+1` guaranteed on every wild KO · `+1` wellbeing Pickup every 3 healthy hours *(max 4/day)* · `+1` daily minigame variety bonus per game with `≥ 9` training pts *(Bag / Dodge / Brace, max 3/day)* · `+2` Easy Gym win *(shared 2/day Gym cap)* · `+2` per active-pet Medal · `+3` on Evolution |
| **Great Ball** | `2.0×` | 15 | `+1` Easy E4/Champion or Hard Gym win *(shared 2/day Gym cap)* · `+1` once/day hitting the `+18` training cap in any minigame *(stacks with variety bonus)* · `+1` on Evolution · `15%` chance on Rare wild KO |
| **Ultra Ball** | `3.5×` | 10 | `+2` proper Farewell · `+2` on 7-day Streak milestones · `+1` Hard Champion clear *(once/day)* |
| **Master Ball** | 100% | 3 | **One-time milestones:** first Hard Champion clear per region · 30-day Streak · every 50 Pokédex registrations |

### Eggs & who you get (spawn odds)
- **First ever pet:** you pick a starter — **Bulbasaur / Charmander / Squirtle**.
- Hatch the egg: tap it **3×** (or wait — it hatches on its own).
- Every later egg rolls a **rarity tier** (over the ~79 base forms that come from eggs):

| Tier | Base chance | After a proper goodbye | # species |
|---|---|---|---|
| ✨ Legendary | ~3 %\* | ~10 % | 5 |
| 🔵 Rare | ~27 % | ~45 % | 27 |
| ⚪ Common | the rest | the rest | 47 |

  \* Legendaries only start appearing once you've **registered ≥ 25** Pokémon.
- A daily **streak** and high **bond** push rare/legendary odds higher.
- A clean **goodbye blesses** the next egg; a **run-away curses** it (forces Common).
- Within a tier it favors species whose **evolution line you haven't finished** (so
  all 386 are completable).
- **Shiny:** base **1 / 48** (→ **1 / 24** right after a goodbye), improved by
  streak/bond down to a best of **1 / 8**. Tracked separately in the dex.
- Every hatch rolls unique **IVs** (see below) — no two are identical.

### Evolution

**Cross-generation evolutions are linked.** When the dex reached 386 the targets
arrived but nothing connected them, so six Kanto species could not evolve into
creatures that were sitting right there in the Pokedex: GOLBAT -> CROBAT,
ONIX -> STEELIX, CHANSEY -> BLISSEY, SEADRA -> KINGDRA, SCYTHER -> SCIZOR and
PORYGON -> PORYGON2. Those six now evolve (friendship pairs at 25, trade pairs
at 40), and the six targets stopped hatching straight from eggs -- rarity is
derived from being somebody's evolution, so they became evolution-only the way
every other evolved form already was.

`gen_dex_data.py --link` is the rule rather than a one-off edit: it fills in any
evolution whose target has since joined the table, and only ever touches rows
whose value is 0, so it cannot retune an evolution anybody already has. Sinnoh
brings ELECTIVIRE, MAGMORTAR and RHYPERIOR waiting on exactly the same thing.

- Triggers when **level ≥ its evolution level** (16 for most base forms; ~30 for
  stone-style, ~40 for trade-style) **and every stat ≥ 40** at that moment.
- **Never automatic** — a button appears and **you tap to witness it** (with a
  flicker between the old and new form). Each **slip-up delays it by 1 level**.
- You can **decline** ("keep form"); it re-offers at the next level.
- **Interactive Split Evolutions (7 families):** When any of these 7 species is ready to evolve and has 2+ installed branches, tapping Evolve opens an interactive **Evolution Choice picker** (showing Pokédex thumbnails, `NEW` vs. registered badges, and `"Keep Form"`):
  - **Eevee:** Vaporeon, Jolteon, Flareon, Espeon, Umbreon, Leafeon, Glaceon, Sylveon *(2-page swipe/tap grid)*
  - **Tyrogue:** Hitmonlee, Hitmonchan, Hitmontop
  - **Slowpoke:** Slowbro, Slowking
  - **Poliwhirl:** Poliwrath, Politoed
  - **Gloom:** Vileplume, Bellossom
  - **Wurmple:** Silcoon *(→ Beautifly)*, Cascoon *(→ Dustox)*
  - **Clamperl:** Huntail, Gorebyss
  All split targets are evolution-only (`R_EVO`) and never hatch from eggs (Tyrogue hatches from eggs; Shedinja stays egg-hatchable). Branches are automatically filtered by installed microSD sprite packs — if only 1 branch is installed, it falls back cleanly to the normal single-target confirmation.

### Your party
- A **farewell** or a **release** doesn't end the relationship any more — the creature
  **joins your party** (6 slots), keeping its species, nickname, shiny status, IVs,
  training and the level it reached. Frozen there: it no longer ages or trains.
- A **runaway does not join.** It's the one ending with a cost, and letting a
  neglected pet come back on the team would remove it. **Neither does an early
  retire** — see "Retiring a creature early" below.
- **Letting one go for good (single & bulk).** Tap any party or box slot (egg-hatched or wild, even when your party is full) to open its sheet;
  **RELEASE** removes that creature permanently after confirmation. In the **Box**, hold down any occupied slot (~1.5 s) to enter **Bulk Release Mode**: swipe across Box pages, tap to toggle additional Pokémon, then tap **Release (N)** (with confirmation) or **Cancel**. A box slot's sheet also offers **TO PARTY** (moving into a free slot or picking a swap if your party is full) or **RAISE** for wild-caught base forms.
- With a full party you're taken straight to the party screen to pick who the
  newcomer replaces — or to let it go. Nothing is ever overwritten silently.
- *(Gym battles, which is what the party is for: on the roadmap.)*

### The three endings (you choose & witness each — none auto-fire)
- 💛 **Farewell** — when it's a **final form** that has lived **3 days**. A button
  appears; triggering it **blesses your next egg**. You can **postpone** ("stay
  together", re-offered in a day). The good ending.
- 💔 **Run-away** — if you let **all four stats sit at 0 for a full hour**. A single
  act of care cancels it. It **curses the next egg** (forces Common). The sad ending.
- 👋 **Release** — long-press the creature to let it go on your terms (neutral).

After any ending, a **new egg** appears.

### Bonds, streaks, medals, Pokédex
- **Streak** (player-wide, survives across pets): first care each real day; milestones
  at **3 / 7 / 30 / 100** days; skipping a day breaks it.
- **Bond** (per pet, resets on hatch): grows with affection (**cap +20/day**), cools on
  neglect. Both streak & bond improve egg/shiny odds — **and the IVs of your next pet**.
- **8 medals** (Lv10/25/50, favorite berry found, 7-day streak, max bond, final form,
  "fit" = weight 0 & no slip-ups), per-pet + a global counter.
- **Pokédex:** raising a species registers it; **809 + shinies** to complete.
  Browsed **one region at a time** — swipe vertically between regions,
  horizontally to page within it, so nothing is more than ten pages from the front.
- **Region:** the pill under a waiting egg picks which generation it comes from —
  **Kanto / Johto / Hoenn / Sinnoh / Unova / Kalos / Alola / All**. A first egg gives that
  region's starter. A handful of species have no sprite art anywhere (13 of
  Unova's 156, and Pyroar); they keep their dex numbers but never hatch, since the egg would
  give a creature that could only ever draw as a number.
  A region whose **sprite pack is not on the card** shows as locked and is kept
  out of the egg pool, so a partial sprite install is a supported state. A pack
  sent from the web installer is picked up **as it lands** — the region unlocks
  without a reboot.

### Battle stats & IVs
Every pet rolls four **IVs** (individual values, 0–31) at hatch — ATK / DEF / SPD /
VIT — that never change and make each one genuinely unique:

```
stat = base + level + (IV × level)/100 + training
```

The `(IV × level)/100` term is the **real formula from Gen III onward** — a perfect
IV is worth +31 at level 100. But IVs do a second job here that they don't do in
the games: **they cap training.**

| | Effect |
|---|---|
| Innate bonus | up to **+22** at level 73 (end of a normal life) |
| Training ceiling | `70 + (30 × IV)/31` → **77** at IV 8, **100** at IV 31 |
| Total spread | ~**40 points**, about **15 %** between a great and a poor individual |

- **Rolls are 8–31, never 0.** In the real games a 0 IV is survivable because you can
  breed hundreds of eggs; here a pet lives 3 days, so a dud would just be a punishment.
- **Streak + bond bias the roll upward** (up to +7) — using the *previous* pet's care
  score. Raising one well genuinely improves the next.
- **Legendaries hatch with 3 of 4 IVs perfect**, exactly as they're guaranteed 3
  perfect IVs in the games.
- **Shinies floor every IV at 20** — a nod to Gen 2, where shininess *was* a DV
  pattern and a shiny was never mediocre.
- IVs are shown on the Battle page of the stat card; a perfect 31 is highlighted.

Training: **STRENGTH** ← the bag, **SPEED** ← the dodge run, **DEFENSE** ← the
brace-and-block game (and still 1 h of wellbeing passively). **VIT** can't be trained.
All three live in the training menu now.

**TMs unlock at level 40**, all of them, and nothing before. A TM carries no level
requirement in the data — true of the games, wrong here, because a young creature
has few level-up moves and the spare slots were filled with the strongest TMs in the
table. A **level 1 Squirtle opened with SURF and BLIZZARD and could beat Brock.**

One number rather than a curve: the first five leaders sit at **14–43**, so you
fight the early ladder on what your species actually learns, and TMs arrive as you
enter the back half. A creature retires at 73 and caps at 100.

That only works because the move table now carries the **cheap early attacks** —
SCRATCH, PECK, POISON STING, BUBBLE, ABSORB, SPARK, FURY ATTACK and the rest. Before
them, ~15 % of species reached level 15 with no attacking move at all and were
quietly leaning on TMs to fill the gap.

**Gym wins train too**, which is what makes the ladder worth replaying rather than
a checklist you tick once:

### Retiring a creature early

The farewell is only *offered* at final form and three days. **RETIRE** on the
menu ends a creature whenever you like -- but what that costs depends entirely
on whether the farewell had been earned yet.

| | |
|---|---|
| Retiring one that has **earned** its farewell | free -- it is simply the farewell reached by another button. It **joins your party** and **blesses** the next egg |
| Retiring one that has **not** | it is **gone for good** -- not banked, not in the box -- the next egg is **neutral** instead of blessed, and the **next** creature evolves a day later |

An early retire used to bank the creature and bless the next egg exactly as a
farewell does, which made it the good ending with a small tax on it: you could
retire, check the egg, and retire again, farming blessed rolls at no real cost.
Giving the creature up is the price now, and the confirm dialog spells out both
halves before you accept.

The penalty is `EVO_PENALTY_LEVELS` (24 at `MINUTES_PER_LEVEL 60`) added to
every evolution threshold, the same sum `careMistakes` moves. It lands on the
creature that hatches next, is spent by hatching it, and does **not** compound:
three early retires in a row still cost one day. The creature's card says
"evolves a day later" while it carries the debt, and the confirm dialog says the
price before you accept it.

### Choosing your egg's region

The species is decided when the egg **appears**, not when it cracks, so changing
region moves the egg you are holding. Two rules stop that being a re-roll button:

| | Rule |
|---|---|
| Rarity | the tier the egg was granted is **kept** — only which species of that tier changes, so flipping can never fish for a legendary |
| Memory | each region's answer is **remembered** for the current egg, so switching back shows the same creature |

The region is first chosen at the **very start of a new game**, on the screen
before the starter -- so the creature you begin with and the eggs that follow
come from the same place. Everything below is about changing it afterwards.

A region is decided by the **base** species, and evolutions follow wherever they
lead — a Kanto run still reaches Crobat and Blissey.

| | Training a win is worth |
|---|---|
| Easy | **3–5** points, **+1 per 3 leaders** deeper into the ladder |
| Hard | **6–10** points, same ladder bonus |
| Which stat | **random**, but only among stats **not already at their ceiling** |
| Who gets it | the **live pet**, and only if it was in the squad |

A random stat that landed on a maxed one would silently evaporate, so it never
picks one; and the IV-bound ceiling above still applies, so a win can never push a
stat past what its IV allows. Banked members are frozen at what they were banked
with, and battling already costs the live pet energy — that, not a cooldown, is
what rate-limits rematching. A fully trained creature is told so.

## Private-Group Async Community System (`/server`)

TamaPoke `v4.1` adds an optional, strictly private async community layer designed for small groups of friends or siblings across different cities — with zero central servers, zero rescue pings, and zero idle Wi-Fi battery drain.

### Battery-Optimized Burst Sync
- **Offline by default:** If no Relay Server URL and Group Code are set, Wi-Fi never wakes and the game plays 100% offline.
- **Core 0 non-blocking sync:** When configured (via the phone QR portal in **Settings → Wi-Fi → SETUP WI-FI** or serial `GROUP <url> <code> <pass>`), Wi-Fi stays OFF during gameplay and only wakes briefly on Core 0:
  - **Wake-triggered:** once per **60 minutes** on battery (skipped automatically below **15%** battery when unplugged).
  - **USB charging:** automatically every **30 minutes** while plugged in.
  - **Manual / Immediate:** tapping **SYNC NOW** at the bottom of **Menu → Friends → GROUP**, or immediately after completing a Raid attempt or confirming a Trade.
- **Fast-fail & offline queue:** Tight 5-second Wi-Fi/HTTP timeout with exponential backoff (60s → 900s) and an NVS-persisted idempotent event queue so actions taken offline flush cleanly on the next sync.

### Weekend Co-Op Raid Boss & Golden Egg Odds
- **Window:** Friday 5:00 PM ET (`22:00 UTC`) through Sunday 11:59 PM PT (`Mon 07:59 UTC`).
- **Boss Pool & Combat Tuning:** 53 Gen 1–3 bosses (~70% Final Forms, ~30% Legendaries/Mythicals; Snorlax/Slaking/Blissey excluded; 12-week no-repeat). Bosses are locked to **Lv 73** (`IV 16`, `ATK/SPE TR 0`, `DEF/SpD TR 15`, offense smoothed toward `100`, `HP/DEF/SpD` smoothed toward `95`, `0.65×` Speed, `0.65×` damage on Turns 1–9) with curated 4-move kits (2 STAB 65–90 BP + 1 coverage 65–85 BP + 1 debuff; Psychic bosses carry non-Dark/non-Ghost coverage) and shared group HP `round(19.0 × smoothedLv73Hp × max(1, activeMembers))`.
- **Turn-10 Boss Enrage:** Starting on Turn 10 (`BOSS ENRAGED!`), boss damage escalates by `1.5^(turn - 9)` each turn (`1.5×`, `2.25×`, `3.375×`, ...), immunities and resistances are bypassed (`min 1.0×`), and Freeze/Sleep/Confusion are shrugged off — keeping fights crisp and preventing stall loops without a hard turn cutoff.
- **Attempts, Cooldown & Retreat Guard:** Each member gets **2 attempts** (Attempt 2 unlocks 24h after Attempt 1) using 1–3 Pokémon picked from Active Pet → Banked Party → Box (sorted by level descending). Retreating mid-raid prompts for confirmation and consumes the attempt with whatever damage was dealt; Turn 1 is committed to NVS so power-cycling mid-fight finalizes the attempt cleanly on reboot.
- **Home Indicator:** One consistent GO-style Raid icon next to the centered Level line: **Crimson** (attempt ready), **Muted Gray** (24h heal cooldown), **Gold** (boss defeated, reward unclaimed), hidden otherwise.
- **Victory Rewards & Egg Odds:** Every participant with `> 0` damage claims **+3 Ultra Balls**, **+1 Raid Victories** on the Trainer Card, and a banked **Raid Blessing** (max 1 charge) that stacks with Lv 73 Farewell:

| Egg State | Legendary (`≥25` dex) | Rare | Common | Base Shiny | IV Bonus |
| :--- | :---: | :---: | :---: | :---: | :--- |
| **Normal** | `3.0%` | `27.0%` | `70.0%` | `1/48` | Standard |
| **Raid Blessed Alone** | `7.5%` | `35.0%` | `57.5%` | `1/36` | **+1 guaranteed 31 IV** |
| **Farewell Blessed (Lv 73)** | `10.0%` | `45.0%` | `45.0%` | `1/24` | Standard |
| **Golden Egg (Farewell + Raid)** | `15.0%` | `60.0%` | `25.0%` | `1/16` | **+1 guaranteed 31 IV** |

*(Hard `1/8` shiny floor after Streak/Bond modifiers. If an egg was Cursed by a Runaway, a banked Raid Blessing is consumed to neutralize the curse back to a Normal egg.)*

### Playdates, Care Packages, Postcards & 2-Way Mailbox Trading
- **Cross-Country Playdates:** Up to 1–2 visits/day rotating across brothers, held until wake and displayed for 10 min using their real PMD sprite (falling back to their banked Party if they are on an egg or missing a local SD pack). Strictly enforces an **11-minute clear runway** before `nextSpawnEpoch` so wild spawns are never delayed or displaced. Tap to play (`+10 JOY`, `+1 Bond`, `+1 Poké Ball`, once/day/brother).
- **Care Packages (1/brother/day):** Send a free **Cheer** (`+15 JOY`, `+2 Bond`), free **Treat** (`+30 FOOD`, `+5 JOY`, `0` weight), or **Gift a Ball** deducted from your own bag (Poké / Great / Ultra / Master).
- **Milestone Postcards (72h expiry):** Curated broadcasts only on **Shiny hatch/catch**, **Final-Form Evolution**, and **Raid Victory**, with one-tap **Send Cheers** (`+5 JOY`, `+1 Bond`).
- **2-Way Mailbox Trading & Permanent `OT` Tags:** Trade any Box Pokémon (including Starters, Babies, Legendaries, Shinies, untrained Lv 1 wild catches, and retired aces) with Outbox locking, inspect-before-accept, Link Cable animation, and 7-day auto-expiry. Traded Pokémon carry a permanent **`OT: <Name>`** tag preserved across Box → Active raising → Evolutions → Party retirement.

### Self-Hosting the Relay Server
See **[`server/README.md`](server/README.md)** for full Docker Compose, **Dockge**, and **Cloudflare Tunnel** setup instructions:
```bash
cd server && docker compose up -d --build
```

## Hardware

- Board: [ESP32-S3-Touch-AMOLED-1.75](https://www.waveshare.com/wiki/ESP32-S3-Touch-AMOLED-1.75)
  — get the **Standard** (no case) or **-G** (GPS, also fits) version; **not the "-B"**
  (ships with a protective case that won't fit). The separate "1.75**C**" is a different board.
- Round 466×466 AMOLED, **CO5300** driver (QSPI, 80 MHz)
- Capacitive touch **CST9217** (I2C, address 0x5A)
- **AXP2101** (power management + battery + PWR button), **PCF85063** (RTC),
  microSD slot, **ES8311** audio codec (→ amplifier → external speaker on the
  MX1.25 connector)
- Pins taken from the [official Waveshare repo](https://github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.75) (see `pin_config.h`)

## Libraries (Arduino IDE / arduino-cli)

| Library | Author | Use |
|---|---|---|
| GFX Library for Arduino (`Arduino_GFX`) | moononournation | CO5300 over QSPI + framebuffer in PSRAM |
| SensorLib | Lewis He | CST9217 touch + PCF85063 RTC |
| XPowersLib | Lewis He | AXP2101 PMU (battery, brightness, PWR button) |
| ESP_I2S (bundled in the ESP32 core) | Espressif | I2S to the ES8311 codec |

## IDE setup / build

- Board: **ESP32S3 Dev Module** · Flash **16MB** · PSRAM **OPI PSRAM**
  (required: the 466×466×16-bit framebuffer ≈ 434 KB lives in PSRAM) ·
  Partition Scheme with FAT (e.g. `16M Flash (3MB APP/9MB FATFS)`) ·
  USB CDC On Boot **Enabled**

```bash
FQBN="esp32:esp32:esp32s3:CDCOnBoot=cdc,FlashSize=16M,PSRAM=opi,PartitionScheme=app3M_fat9M_16MB"
arduino-cli compile --fqbn "$FQBN" .
arduino-cli upload -p /dev/cu.usbmodemXXXX --fqbn "$FQBN" .

# or just, which finds the port itself and can open the console:
bash tools/flash.sh --monitor
```

### Run it on your computer

`tools/emu/` compiles the **real firmware** — `TamaPoke.ino`, `pet.cpp`,
`i18n.cpp`, `party.cpp`, unmodified — into a clickable desktop app, stubbing only
the hardware. Click to touch, drag to swipe, type serial commands in the
terminal, and `--fast 60` runs a whole 3-day life in about an hour.

```bash
brew install sdl2          # Debian: apt install libsdl2-dev
bash tools/emu/build.sh
tools/emu/tamapoke-emu --scale 2 --fast 60
```

There's a headless `--shot` mode for screenshots too. See
[`tools/emu/README.md`](tools/emu/README.md). It won't tell you anything about
timing, DMA tearing, PSRAM or audio — those still need the board.

### Easiest install: the web installer

`web/index.html` flashes the firmware (ESP Web Tools) and pushes the sprites to
the SD over Web Serial, no Arduino needed. Serve it over HTTPS or `localhost`
(secure context) and open it in **Chrome/Edge**. See [`web/README.md`](web/README.md).

### Generate and load the sprites yourself

All sprites come from **[PMD SpriteCollab](https://github.com/PMDCollab/SpriteCollab)**
(CC BY-NC). You can regenerate the whole set and load it onto your board with the
pipeline below — the firmware accepts files over USB (PUT protocol with per-block
ACK), so you don't have to remove the card (it formats the SD to FAT if needed).

```bash
python3 tools/pack_pmd.py       # fetch + pack PMD sprites: 386 + shiny -> tools/sdcard/mons/p[s]NNN.bin
python3 tools/make_thumbs.py    # Pokédex thumbnails (from the PMD sprites) -> thumbs.bin
python3 tools/send_sd.py        # send tools/sdcard/mons/* to the board's SD over USB
```

To make the **one-click web-installer bundle** instead of sending over USB:

```bash
python3 tools/pack_bundle.py    # bundle tools/sdcard/mons/* into web/sprites.pak
```

Then load it from the web installer's **"Load sprites"** button (or `send_sd.py`
above). `pack_pmd.py` also takes individual dex numbers, e.g. `pack_pmd.py 7 25`.
(~40 MB total, all PMD. Versioned under `tools/sdcard/`.)

## How to play

On first run you **choose a starter** (Bulbasaur / Charmander / Squirtle). After
that you start with an **egg**. Tap it 3 times or wait and it hatches. From then
on, care for your companion:

**Four stats** that decay: **FOOD**, **JOY**, **ENE** (energy), **HYG** (hygiene).
If one bottoms out it counts as a *slip-up*.

**Buttons (bottom arc, icons):**
- 🍎 **Feed** → food menu: 3 berries (each species has a hidden favourite that
  gives a bonus) and a candy (+happiness but it fattens; weight makes it sluggish).
- ⚽ **Play** → the brace-and-block minigame (trains DEFENSE, and joy).
- 🌙 **Light** → sleep/wake (recovers energy, dims the screen). While asleep,
  needs decay much slower (rest).
- 🫧 **Bath** → a foam scene that cleans up the poops.

**Touch gestures:**
- **Tap the `☰` hamburger icon** (or name band) at the top = the **menu** (live battery status / Pokédex / Jukebox / Settings). Close it with the CLOSE row, by tapping anywhere outside the panel, or with any swipe.
- Tap the creature = pet it (+happiness, bond).
- Horizontal swipe = open **Party** (right) or **Gyms** (left).
- Vertical swipe up = open the **creature card** (Profile / Battle / Moves / Medals / Progress; swipe between them; tap the name on Profile to rename).
- **Settings** (menu row): clock, sound + volume, brightness, language, about (swipe left/right between the pages). Swipe down = the **player card**.
- Long press (3 s) on the creature = **release** dialog.

**Physical PWR button:** short = screen on/off · long (4 s) = full power-off
(the RTC stays alive, so time passes even while it's off).

## Decisions: you choose, and you watch

The three life-cycle endings and evolution **don't happen on their own** — when
the conditions are met a button appears and you tap it (so you're present to
witness it), each opening a two-option dialog:

- **Evolution** (red button): *Evolve* (epic animation: halo, rays, sparkles and
  a **flicker between the old and new form**) or *Keep form* (re-offered next level).
- **Farewell** (gold button, final form + 3 days): *Say goodbye* (warm farewell,
  rising hearts → new egg) or *Stay together* (keep your companion; re-offered in
  a day). Tension: a maxed-out friend vs. completing the Pokédex.
- **Runaway** (dark button, total neglect for 3 h): a somber "feels abandoned"
  ending in the rain — caring for the creature cancels it.

  **It does not ask, and that is the point** -- a creature you have to authorise
  to leave is not really at stake. What it must never be is the price of going
  to bed, so **the screen being off between midnight and 06:00 puts the creature to
  sleep**, and sleep floors the stats at FOOD 30 / JOY 35 / HYG 45 with the
  neglect check skipped entirely. A night costs you a hungry, grubby creature at
  breakfast instead of an empty one.

  **Both halves are needed.** The screen alone would pause the game every time
  you pocketed the device, and the creature is meant to get hungry during the
  day. The hour alone would send it to bed while you were still playing. Set the
  clock in **SETTINGS** (or `RTCSET`); a board whose clock was never set simply
  never auto-sleeps, which fails safe -- it keeps draining and the light button
  still works by hand.

  This was a real loss: a player left the board running overnight and came back
  to a Dratini that had gone. The live tick was the only drain path with no
  floor -- offline floors at 15, sleep at 30/35/45 -- so a board left *running*
  was punished where a board switched *off* was not. `night_test` runs ten
  simulated hours and fails if that ever comes back.

## Sprites: PMD SpriteCollab everywhere

- **PMD SpriteCollab** (everything — main screen, stat card, minigame **and the
  Pokédex grid + detail view**): behaviour sprites — `tools/pack_pmd.py` packs
  actions (Idle, Walk L/R, Sleep, Eat, Hurt, Attack, Pose, Nod, DeepBreath) into
  the multi-action **TPK2** format (`/mons/pNNN.bin`). The engine in `TamaPoke.ino`
  makes the creature wander, gesture, curl up to sleep, chew and wince. Anchored by
  the feet (lowest content row), not the canvas. The Pokédex thumbnails
  (`thumbs.bin`, TPTH) are derived from these by `tools/make_thumbs.py`.
- **In-house workshop** (`tools/sprites.py`): 9 primitive-drawn sprites as a
  no-SD fallback + the UI icons. Generates `species.h`. Preview in
  `tools/sheet.png`, emit with `python3 tools/sprites.py emit`.

`sdmon.h/.cpp` loads the PMD sprites into PSRAM (`PmdMon` for TPK2) plus the
thumbnails (`SdThumbs`). `SdMon` (TPK1) remains as a dormant legacy fallback only.

## Pokédex and species data

`tools/dex_data.py` is the **single source**: name, slug, type (accent colour +
background biome), evolution line with gen-1 levels, rarities and starters.
`tools/dex_stats.py` has the base stats and `tools/dex_types.py` the typings and
type chart (both from PokéAPI). Note these are **current** values, not Gen 1 ones —
Pidgeot has 101 Speed here, not the 91 it had in Red/Blue. `gen_dex.py` emits
`dex.h` (the `DEX_TBL[152]` table). The pet's identity is its Pokédex number
(persisted in NVS).

- **Evolution** gen-1 style (levels 16/36/…; stones ≈30, trade ≈40; Eevee
  branches to whichever evolution you're missing). Each slip-up delays it 1
  level; it won't evolve with any stat < 40 or while asleep.

## Types

Every species carries its real **typing** (one or two of the 18 types) and the game
ships the full **18×18 effectiveness chart** — `dex.h` holds both, generated from
`tools/dex_types.py`.

The chart is the **current (Gen 6+) one, not Gen 1's**, which is a deliberate call:

- Gen 1's chart shipped real bugs — Ghost moves did literally nothing to Psychic —
  and Psychic was resisted only by Psychic, so it ran away with every fight.
- The base stats here were **already** pulled from PokéAPI at current values, so
  modern stats with an ancient chart was the inconsistent pairing.
- **Fairy earns its keep:** Dragonite has the highest Attack in the dex, and before
  Gen 6 Dragon was resisted only by Steel. Dragon → Fairy is **0×**, so Clefable
  hard-walls the strongest thing you can hatch.

Seven of the original 151 differ from their Gen 1 typing: Magnemite and Magneton gained Steel
(Gen 2), and Clefairy, Clefable, Jigglypuff, Wigglytuff and Mr. Mime gained Fairy
(Gen 6) — the first two losing Normal entirely.

Typing is shown on the Battle page of the stat card. *(Battles: on the roadmap.)*

## Battle stats and training

Each creature has ATK/DEF/SPD/VIT = **base stat** + level + **IV** (0–31, rolled
at hatch, `IV × level/100` exactly as in the real games) + **training**:
- SPEED ← the **dodge run** (2 points = 1 pt, cap +18 per session)
- DEFENSE ← the **brace-and-block game** (5 points = 3 pts, cap +18 per session), and
  accumulated wellbeing (1 h resting or well-cared = +1)
- STRENGTH ← the training bag (timed hits; 3 points = 1 pt, cap +18 per session)
- VIT (vitality, from the base HP stat) — not trainable

### Moves

Each creature knows up to **4 moves**, from a pool of 77. Two kinds:

- **Level-up moves** are gated: Charizard learns FLAMETHROWER at 34, WING ATTACK
  at 36, DRAGON RAGE at 54. A hatchling starts with **only** what its species
  knows at level 1 — a Charmander opens with GROWL alone, and the other three
  slots stay empty. Crossing a gate fills an empty slot silently; with all four
  full you get a **prompt** asking which to forget (or to skip it). Offers queue,
  so coming back to a pet that aged two weeks offline asks one at a time.
  Evolving keeps the moves it already has, and the new form's gates take over —
  moves it would have learned *below* your current level are not backfilled,
  same as the real games.
- **TMs** have no level gate and are chosen on demand, from the **MOVES** page of
  the stats card (swipe across, then tap a slot).

Levels come from FireRed/LeafGreen, the Kanto games that still gate properly.
A move that is *also* a TM keeps its level gate — otherwise every gated move
would come free, since most of them were sold as TMs at some point.

Moves **freeze when a pet is banked** into the party, alongside its level and
training: the set you chose while it was alive is what it fights with forever.

**Special attack and defence** come off the species' own `bSpA`/`bSpD` base stats
(Alakazam is 50 Attack but 135 Special Attack), reusing the physical IV and
training rather than rolling their own: special attack runs off the ATK IV and
training, special defence off the DEF IV and training. So the physical/special
split lives on the species, not the individual — no extra IVs to roll.

The IV also sets **how far each stat can be trained at all** (77–100), so a
well-rolled individual has a genuinely higher ceiling, not just a head start.
See [Battle stats & IVs](#battle-stats--ivs) for the numbers.

Shown on the Battle page of the stat card. The (hidden) weight goes up with candy
and burns off with training.

## Retention: streak, bond, medals, name

- **Streak** (the player's, persists across creatures): the first care of each
  real day advances the streak; 3/7/30/100 milestones are celebrated; skipping a
  day breaks it. Flame badge on the main screen.
- **Bond** (the creature's): rises slowly with care and petting, drops with slip-ups.
- **Medals** for the individual (level, berry, streak, bond, final form, fit) +
  a global counter. Medals page of the stat card.
- **Name**: touch keyboard; the nickname rules the header and the card.

High streak and bond **improve the egg roll** (rarity and shiny): caring well
always pays off.

## Life cycle, eggs by rarity, languages

The life cycle lasts **3 days** of play. Three endings (all leave a new egg):
**farewell** (final form + 3 days), **release** (long press), **runaway** (all 4
bars at zero for 3 h). Each bred species is recorded in the **bred Pokédex**
(normal and shiny separately).

The egg rolls rarity over the ~79 base forms (47 common / 27 rare / 5 legendary),
**biased towards the lines you're missing** (all 386 are completable), blessed by
a farewell and punished by a runaway. Legendaries only with 25+ registered.
**Shiny** 1/48 (better with streak/bond/farewell).

**Languages:** the UI ships in 8 languages — English (default), Chinese (simplified),
Spanish, Korean, French, German, Italian, Portuguese — pick one from the grid on the settings Language page (menu > Settings, then swipe to Language).

Chinese and Korean text is drawn from `cjkfont.h`, a 12x12 subset (only the
characters the UI uses, ~520) generated by `tools/gen_cjk.py` from Fusion Pixel
Font. Re-run the script after editing any zh/ko string; `i18n_test` fails on a
character with no glyph. Species and move names stay in English in every language.

## Backgrounds: biome + real time

The idle screen paints the sky from the **RTC's real time** (dawn / day / dusk /
night) and the scenery from the creature's **biome**, chosen by its primary type
(`TYPE_BIOME` in `tools/gen_dex.py`, stored in `DexEntry::biome`; eggs are always
meadow). The sky follows the clock only: a creature asleep at noon sleeps in daylight.

By day a haloed sun with slowly turning rays sits over three puffy, shaded
clouds that drift at different speeds. At night a crescent moon with craters and a
soft halo rises over 40 stars. Their positions are rolled at random on every boot and each twinkles on its own
rhythm; the brightest ones sparkle with a small cross. The same stars are
behind the minigames.

Each biome is hand-drawn in code (`drawScene()` and one `draw<Biome>()` per
biome in `TamaPoke.ino`): layered tones lit from the sun side, animated, and
laid out around the UI. Scenery is kept off the lower left (where poops land)
and below the sun and moon.

| Biome | Types | Scenery | Day / night residents |
|---|---|---|---|
| Meadow | normal, electric, fighting, poison, psychic, fairy, flying | windy tall grass that ripples in travelling waves, wildflowers, layered hills, drifting seed fluff | Butterfree overhead + Rattata in the grass / fireflies + Venomoth |
| Beach | water, dragon, fossils | banded sea with drifting crests and a glitter path, island, sailboat, a tide washing foam over wet sand | Wingull + Exeggutor on the shore / the shore alone |
| Forest | grass, bug, dark | two tree lines with mist, a swaying oak with Oran berries, a pine, bush, ferns, mushrooms, falling leaves | Beedrill + Caterpie / fireflies + Zubat |
| Volcano | fire | craggy cone with lava streams, bubbling crater, periodic eruption bursts, lava bombs, smoke, glowing ground cracks, faceted boulders, a charred tree | Slugma (any hour) |
| Mountain | rock, ground, steel | three hazy snow-capped ranges, drifting fog, a cliff with an animated waterfall and misty pool, a pine, boulders, edelweiss | Fearow + Geodude / Golbat + Cubone |
| Snow | ice | polar ice: faceted icebergs, an open lead, ridges and cracks, heavy slanted snowfall; at night a swaying aurora of green, cyan and violet rays | Piplup (Seel without the Sinnoh pack) |
| Graveyard | ghost | haunted house with flickering windows, gnarled trees, iron fence, seven gravestones, scattered bones, drifting fog, will-o'-wisps, bats at night | Gastly / Haunter |

Day on the top row, night underneath (regenerate with `bash tools/make_screens.sh`):

| Meadow | Beach | Forest | Volcano |
|---|---|---|---|
| <img src="docs/screens/biome_meadow_day.png" width="180"> | <img src="docs/screens/biome_beach_day.png" width="180"> | <img src="docs/screens/biome_forest_day.png" width="180"> | <img src="docs/screens/biome_volcano_day.png" width="180"> |
| <img src="docs/screens/biome_meadow_night.png" width="180"> | <img src="docs/screens/biome_beach_night.png" width="180"> | <img src="docs/screens/biome_forest_night.png" width="180"> | <img src="docs/screens/biome_volcano_night.png" width="180"> |

| Mountain | Snow | Graveyard |
|---|---|---|
| <img src="docs/screens/biome_mountain_day.png" width="180"> | <img src="docs/screens/biome_snow_day.png" width="180"> | <img src="docs/screens/biome_graveyard_day.png" width="180"> |
| <img src="docs/screens/biome_mountain_night.png" width="180"> | <img src="docs/screens/biome_snow_night.png" width="180"> | <img src="docs/screens/biome_graveyard_night.png" width="180"> |

The residents are real PMD sprites, kept small and behind the pet. Each is loaded
only while its biome is on screen (about 110-180 KB of PSRAM) and freed when the
biome changes; a species whose pack is not on the card simply does not appear.
Flyers use the species' Walk animation, which for Butterfree, Beedrill, Venomoth,
Golbat, Zubat, Wingull and Fearow is a flapping flight (Pidgeotto's is a ground
walk, so it is not used). Battles fight on the foe's biome art; ghosts borrow the
forest's, since there is no graveyard battle scene.

To look at one without hunting for a species, use the serial `BIOME <0-6>`
command (0 meadow, 1 beach, 2 forest, 3 volcano, 4 mountain, 5 snow, 6 graveyard).
It is not saved; a reboot goes back to the species' own biome.

## Layout

- `TamaPoke.ino` — init, game loop, render of every screen, gestures, serial console, audio
- `pet.h` / `pet.cpp` — pet state and logic (stats, evolution, life cycle, streak/bond/medals, NVS)
- `party.h` / `party.cpp` — the 6 retired pets kept from farewells and releases
- `sdmon.h` / `sdmon.cpp` — TPK1 (animated) and TPK2 (PMD) sprites + thumbnails, and file reception over USB (PUT/LS)
- `rtcbat.h` / `rtcbat.cpp` — PCF85063 RTC + AXP2101 PMU (battery, brightness, PWR button)
- `audio.h` / `audio.cpp` — ES8311 + I2S + Game-Boy-style tone synth (non-blocking task)
- `i18n.h` / `i18n.cpp` — the 8-language string tables
- `dex.h` — GENERATED (`gen_dex.py`): the 386 table
- `species.h` — GENERATED (`sprites.py`): fallback sprites, UI icons, colours
- `pin_config.h` — the board's official pins
- `tools/` — pipeline: `dex_data.py` (data), `dex_stats.py`, `dex_types.py`, `gen_dex.py`,
  `sprites.py` (workshop), `pack_pmd.py` / `make_thumbs.py`
  (packers), `pack_bundle.py` (web bundle), `send_sd.py` (SD upload), `touch_log.py`
- `tools/emu/` — desktop emulator (real firmware + stubbed hardware, SDL)
- `server/` — self-hostable Docker Compose + FastAPI + SQLite private-group community relay
- `tools/sdcard/mons/` — the generated .bin files (animated, shiny, PMD, thumbnails)
- `web/` — the browser installer (ESP Web Tools + Web Serial sprite loader)

## Serial console (115200, debug)

`STATS` (full state) · `SPEC <dex>` (change species) · `LVL <n>` ·
`IV <atk> <def> <spd> <vit>` (force individual values) · `HATCH` ·
`EGG <dex> [shiny]` (hatch a chosen species — the only way to test the
legendary/shiny IV guarantees, which apply at hatch) ·
`SHINY` · `NICK <x>` · `BYE` / `RUN` (farewell / runaway) · `ABANDON` (force the
runaway-ready state) · `WIPE` (factory reset → new game) · `BEEP` (audio test) ·
`REG` (Pokédex) · `EGGS` (simulate 20 eggs) · `GAL` (gallery) · `CAREDAY` ·
`PARTY` / `PARTY <dex>` / `PARTY CLEAR` (inspect and fill the party) ·
`MISS <n>` (set care mistakes; 0 forgives the evolution delay) · `EVOPEN <n>` (set/clear the inherited early-retire evolution delay) · `TR <atk> <def> <spd>` (set training, clamped to the IV ceiling) · `EGGSET <dex>` (change the species in the waiting egg without hatching it) ·
`MUSIC` / `MUSIC <n>` / `MUSIC OFF` (list, loop or stop a tune) · `TUNES` / `TUNES ALL`
(the jukebox's unlocks; ALL unlocks every song) ·
`BIOME <0-6>` (force a scenery biome) · `WILD` / `WILD <dex> [shiny]` (immediately spawn a wild encounter) · `WILDINFO` (inspect spawn timer, biome, affinity, retreats, enabled regions & ball counts) · `EXPLORE <0-6>` / `HOME` (travel to a biome or return home) · `BALLS <poke> <great> <ultra> <master>` (set Poké Ball inventory) · `GROUP <url> <code> <pass>` / `GROUP CLEAR` (configure private community relay) · `SYNC` (trigger immediate burst sync) · `RAIDINFO` (inspect weekend raid & blessing state) · `SIMPLAYDATE [dex] [shiny] [trainer]` · `SIMPOSTCARD [kind] [dex] [shiny] [from]` · `TIME <epoch>` / `RTCSET <epoch>` · `HEALTH` (uptime + heap for the soak test) ·
`LS` / `PUT` (SD files).

To test fast: lower `PET_TICK_MS`, `MINUTES_PER_LEVEL` and `FAREWELL_AGE_MIN` in `pet.h`.

## Roadmap

- **Soak test** 24–48 h (instrumentation ready: `HEALTH` command/heartbeat).

*(Done: Interactive wild biome encounters, Explore field trips, catching, Box-to-Active raising & Poké Ball economy; 3D-printed case [published on MakerWorld](https://makerworld.com/es/models/2937822-tamapoke-a-pokemon-pokeball-tamagotchi); repo public with the browser installer + one-click sprite bundle.)*

## Community forks

- **[TamaPoke — Expanded](https://github.com/ShadowEnemyx/TamaPoke/tree/tamapoke-expanded-update)** by **ShadowEnemy** — a substantial community fork (different author/branch): a full **type-matchup battle system**, all **151 + shinies** with a **Pokédex / collection box** and daily goals, **6 UI languages**, **ES8311 sound**, starter choice and a one-click web installer. Worth a look. 🎮

## Credits

Original project: [socquique/TamaPoke](https://github.com/socquique/TamaPoke) by
Quique Tortosa. Code also taken from the fork
[DylanPDao/TamaPoke](https://github.com/DylanPDao/TamaPoke) by Dylan Dao.
UI font: Fredoka (SIL OFL 1.1). Cries: pret/pokered and pret/pokecrystal. Music: pret/pokered.
All sprites: [PMD SpriteCollab](https://github.com/PMDCollab/SpriteCollab)
(community, CC BY-NC). Base stats: [PokéAPI](https://pokeapi.co). Pokémon is a ™ of
Nintendo / Game Freak / The Pokémon Company. Non-commercial, personal-use project.
Full list in [`CREDITS.md`](CREDITS.md).

## License

- **Source code** (firmware + tooling): **[MIT](LICENSE)** — © Cheng Ren, and
  © Quique Tortosa for the original TamaPoke.
- **Sprites & names**: © Nintendo / Game Freak / The Pokémon Company; pixel art
  from [PMD SpriteCollab](https://github.com/PMDCollab/SpriteCollab) (CC BY-NC 4.0).
  **Non-commercial use only.**
- **3D-printed case**: remix of *"Pokeball"* by **yoyothechicken**
  ([MakerWorld #839922](https://makerworld.com/es/models/839922-pokeball)),
  licensed **CC BY-NC-SA**, and shared here under the same terms.

This is an unofficial fan project, not affiliated with or endorsed by Nintendo.
