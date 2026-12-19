# Majora's Mask Roguelite: prototype 2

## Design guide
The Binding of Isaac is the reference for how a run should feel. Keep to this when adding features.
No Isaac code or assets are used.

| Principle | How it works here |
|---|---|
| Doors shut until the room is cleared | Red gates rise on every doorway during a fight |
| Items change how you play | Explosive kills and mask-linked effects, not only stat boosts |
| Shops give rupees a purpose | `$` room: potion, one upgrade, bombs |
| Risk rooms trade health for power | `!` room: Great Fairy and Happy Mask Salesman each take a heart container |
| Secrets reward curiosity | A cracked wall that any explosion brings down |
| Boss sits far from the start | End of the main path |

Zelda fights are slower than Isaac's, so prefer fewer, better rooms over more of them.

Built on 2Ship2Harkinian commit `99a989d7a`, branch `roguelite`.

## New game mode (on by default)
The logo screen drops you straight into floor 1: no file select, no story, no Clock Town.
- A run is 4 floors (2 Woodfall, 2 Snowhead), each with a boss. Upgrades and rupees carry between floors.
- Dying starts a new run at once. Beating floor 4 pays 25 bonus Time Shards and starts a new run.
- The first room of floor 1 has three gold pads that sell permanent upgrades for Time Shards.
- F1, Enhancements > Roguelite: give up, replay a seed, or switch the mode off to play the original game.

- Floor 2 ends with Odolwa and floor 4 with Goht, in their original rooms. Goht's floor lends the Goron Mask (C-Left).
- "Clear stuck room" also skips a boss that misbehaves.

The real bosses have not been play-tested.

## Looks
- Walls and floors use simple textures generated in code (`core/Textures.cpp`).
- The starting room has a Great Fairy. Shop and deal pads have a character matching what is sold.
- Both can be switched off in the Roguelite menu. Neither has been seen in game yet.

## What has and has not been tested
| Check | Result |
|---|---|
| Full game build (Linux, GCC, Release) | Builds and links |
| Generator tests, 5,000 seeds x 2 regions | Completable, deterministic, gates hold, 0 failures |
| Game's own collision code vs generated geometry, 200 seeds x 2 regions, including doors raised and lowered repeatedly | 1,425,980 probes, 0 failures |
| Actually playing it | **Not done.** It needs assets from your ROM |
| Windows and macOS builds | Not done |

So rendering, camera, enemy behaviour, menus, rewards, death and saving are **unverified in game**.

## Build and play
You need your own legally dumped Majora's Mask ROM (supported hashes: `docs/supportedHashes.json`).

Get the code and apply the patch (same on every OS):

    git clone --recursive https://github.com/2ship2harkinian/2ship2harkinian.git
    cd 2ship2harkinian
    git checkout -b roguelite 99a989d7a
    git submodule update --init
    git am --keep-cr /path/to/mm-roguelite-prototype2.patch

**Windows:** install Visual Studio 2022 (Desktop development with C++, v143 tools, a Windows SDK), Git,
Python 3 and CMake. Then in PowerShell:

    cmake -S . -B build/x64 -G "Visual Studio 17 2022" -T v143 -A x64
    cmake --build build/x64 --target Generate2ShipOtr
    cmake --build build/x64 --config Release

**Linux / macOS:** install the packages listed in `docs/BUILDING.md`, then:

    cmake -H. -Bbuild-cmake -GNinja -DCMAKE_BUILD_TYPE=Release
    cmake --build build-cmake --target Generate2ShipOtr
    cmake --build build-cmake

Run the built game, point it at your ROM when asked (this creates `mm.o2r`).

## Playing
1. Use a **new, separate, non-randomizer save** and back up your real saves. Get to South Clock Town as human Link.
2. Press **F1**, then Enhancements > Roguelite.
3. Pick a region and seed (0 = random), press **Set out**, close the menu.
4. Entering a fight room spawns its monsters and shuts the doors. Kill them all to reopen.
   - `K` room: boss key, which opens the gold gate.
   - `T` room: a random temporary upgrade.
   - `+` room: healing.
   - `$` room: stand on a gold floor pad and press A, standing still, to buy.
   - `!` room: same pads, paid with a heart container.
   - Secret vault: not on the map. Look for a cracked wall and blow it open (buy bombs in the shop).
   - `B` room: miniboss. Beating it pays Time Shards and returns you to town.
5. Spend Time Shards on the same menu page. They are stored in `roguelite.json` in the game's folder.

Your save is snapshotted when you set out and restored when the run ends (win, death, abandon), so
run items never stick. Saving is blocked during a run. **Quitting mid-run loses the run.**
"Clear stuck room" is there in case a monster gets somewhere unreachable.

## What is in this prototype
- Seeded layouts: critical path, branches, key gate, secret vault; 10 different room counts.
- Real generated geometry and collision: varied room shapes, corridors, ramps, elevation.
- Woodfall (poison pools, Deku Link is immune) and Snowhead (ice floors, taller climbs).
- Upgrades: Razor Edge, Bunny's Favor, Heart Container, Fairy's Blessing, Bow, Bombs, Stone Skin, Cursed Heart,
  Volatile Strikes (kills explode), Goron's Fury, Deku Bloom, Zora Tide (each needs that mask).
- Deal-only: Great Fairy's Kiss (kills heal), Fierce Deity's Echo (stronger as Link).
- Permanent unlocks: Deku/Goron/Zora masks (on C buttons, swap freely), hearts, bow, bombs, fairy.
- Three "days" of six minutes each that add enemies to unvisited rooms. They never end a run.

## Not in it yet
Songs, regular mask perks, real puzzles (only key and clear-the-room), region
bosses (minibosses stand in), Great Fairy and Salesman character models (their offers are floor pads), Great Bay, Stone Tower, textures and decoration (surfaces are flat coloured),
a Clock Town that visibly grows.

## First things to check in game
Report what you see for each; these are where problems are most likely.
1. Does the dungeon appear, and do you stand on the floor?
2. Camera in corridors and against walls.
3. Each enemy type spawns, fights, dies, and the room then counts as cleared.
4. Gold gate disappears after the key room; red doors rise and fall around fights.
   Note whether any monster gets past a door.
5. Dying returns you to Clock Town with your old inventory.
6. Transformation masks work inside the dungeon.
7. Buying from a pad, and bombing the cracked wall.
8. With Volatile Strikes, explosions do not hurt Link.

## How it fits together
`mm/2s2h/Roguelite/core/` has no game headers: `Layout`, `Geometry`, `Content` (enemies and rewards),
`Validate`, `Progression` (run and permanent state). `Collision.cpp` converts a mesh to engine collision.
`Game.cpp` holds hooks, run lifecycle and rendering. `Ui.cpp` is the menu page and map.

The dungeon borrows the grotto scene: its collision, room mesh, actors and spawn point are replaced at
load time, and only during a run.

Upstream files changed (a few lines each):
- `z_scene_2SH.cpp`: swap in generated collision.
- `z_play_2SH.cpp`: swap in the entrance spawn point.
- `BenGui.cpp`: register the map window.
- `SavingEnhancements.cpp`: block saving during a run.

## Tests
    g++ -std=c++20 -O2 -Imm/2s2h/Roguelite/core tests/roguelite/test_core.cpp mm/2s2h/Roguelite/core/*.cpp -o rl_test && ./rl_test
    tests/roguelite/run_engine_test.sh build-cmake 200     # Linux, after a Ninja build

## Roadmap
1. Play-test fixes. 2. Textures, props and doors from game assets. 3. Songs and mask perks.
4. Block, switch and torch puzzles. 5. Real region bosses. 6. Great Bay (water) and Stone Tower (inversion).

## Chests and the death restart

- Winning a combat room has a 25% chance to leave a real chest (the game's own small chest actor) where an
  enemy stood. What is inside is rolled from the dungeon seed and the room (`core/Chest.h`): a regular mask
  you do not own yet, bombs or bombchus, a bow, arrows or the hookshot, or a consumable (hearts, magic,
  rupees, nuts, sticks). Bombs and arrows only appear once you have a bomb bag or a bow.
- Dying in the standalone game now waits for the game-over jingle and then undoes what the vanilla
  sequence would have cleaned up (rumble, button and HUD state, Nayru's Love timer, form) before the new run
  starts. Every step is logged to `roguelite.log` next to the executable.

## Upgrades: rarity, choices, synergies

- Four rarities with weights Common 50 / Uncommon 30 / Rare 15 / Legendary 5. After two reward sets in a row
  with nothing Rare or better, the next set uses 35/30/25/10 (luck protection). New: Gilded Edge, Hero's
  Guard, and the Legendaries Giant's Might (+4 damage) and Moon's Tear (+3 hearts).
- Treasure rooms: win the fight, then three different upgrades appear on pads with a Great Fairy over each.
  Stand on one and press A; the others close. Upgrades already at their maximum are never offered.
- Synergies (Quick Cuts, Chain Reaction, Iron Heart, and one secret, Fairy Court) switch on when you hold
  both upgrades, announce themselves, and are listed on the run HUD.
- Crash fix: fanfares were played as `NA_BGM_GET_ITEM | 0x900`. This port uses 16-bit sequence ids, and
  upstream removed that flag elsewhere (see the BENTODO notes in En_Box); with it, every upgrade, shop
  purchase and unlock played an invalid sequence.

## Room looks, compact shops and the floor-complete crash

- Shops and deal rooms are 5x5 tiles, just wide enough for their three pads. Special rooms have their own
  palettes (Shop: warm planks with a red runner; Deal: crimson and black; Fairy fountains and the camp: pale
  marble with a teal runner and a floating Great Fairy; Treasure: gold; Secret: teal) and pillars in their
  corners. Boss rooms and every other fight room get corner pillars too. Pillars only stand in corner tiles,
  which are never doorways, pads, keepers or enemy spots (tests: 5000 seeds, 200 seeds of collision probes).
- Floor change: the next floor used to be swapped in immediately while the old scene was still fading out,
  and the boss-room exit timer kept firing every frame of the fade. The new floor is now installed only when
  the new scene starts loading, and no run logic runs in a scene that is already being left.

## Treasure rooms, elite chests, Lens and Hookshot

- Treasure rooms have no monsters. Walk in and the three reward pads are live straight away (they were
  dead before because the room never listed them as offers).
- Elite rooms (K on the map) always leave a chest, with better odds of a mask or weapon. The map legend
  says so, so the reward is known before you enter.
- New uncommon upgrades: Lens of Truth (the map shows every room, secret ones too) and Hookshot (hands
  you the hookshot).
- Chests: the contents were being overwritten before the chest had finished setting itself up, so every chest
  held a heart. Contents are now set at the right moment.

## Counters, fountain rooms, mask perks, death

- Offers are now shop counters with their wares on top (instead of coloured floor pads). Stand on the mat in
  front of a counter and press A. Treasure rooms use the same counters for their three rewards.
- Fairy rooms are compact 5x5 fountain rooms: marble, a stone basin of water in the middle, corner pillars
  and a Great Fairy floating above. (Reusing the original game's fountain scene would need in-game testing
  of its event flags and the way back into the dungeon; it was left out on purpose.)
- Chests no longer hold rupees. Masks found in chests now do something when worn (core/MaskPerks.h):
  Keaton +3 rupees per kill, Garo 25% cheaper shops, Captain's Hat refills magic on a room clear, Stone Mask
  stops enemies being hurried awake, Bremen restores a quarter heart per room, Mask of Truth reveals the whole
  map, Great Fairy's Mask regenerates magic, Mask of Scents +15% chest chance, Romani's Mask regenerates
  health, Postman's Hat pays 50% more rupees from room rewards. The active perk shows on the run HUD.
- Death: every game-over state after the fade-out now starts a fresh run (before, if the jingle was already
  over, the game's own reload of the same floor won the race, which looked like only the floor resetting).
