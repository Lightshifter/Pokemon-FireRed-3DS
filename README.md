![Pokémon FireRed 3D: Lightshifter 3D Fork](docs/images/01-hero.png)

# FireRed 3DS: Lightshifter 3D Fork

<img src="docs/lightshifter/badge-version.svg" alt="version: 1.1"> <img src="docs/lightshifter/badge-console.svg" alt="console: New 3DS / New 3DS XL"> <img src="docs/lightshifter/badge-rom.svg" alt="requires: your own FireRed ROM">

Stereoscopic 3D, easier battle speeds and helpful LED alerts for Pokémon FireRed on the New Nintendo 3DS.

**[Download v1.1](https://github.com/Lightshifter/Pokemon-FireRed-3DS/releases/tag/v1.1)** · [Screenshots](#screenshots) · [Install](#install) · [LED guide](#right-hinge-led) · [Saves](#saves) · [Changelog](#changelog)

> **This download does not include the game.** You need your own dump of Pokémon FireRed (USA, Rev 1).

## Screenshots

<table>
  <tr>
    <td align="center" width="50%"><img src="docs/images/04-battle.jpg" alt="Ariados versus Gastly battle on the top screen, with the move menu on the touch screen"><br><b>Battle and touch-screen move menu</b></td>
    <td align="center" width="50%"><img src="docs/images/05-lavender-town.jpg" alt="Lavender Town on the top screen, with the map and party on the touch screen"><br><b>Lavender Town, map and party</b></td>
  </tr>
</table>

## Credits and inspiration

This fork is built on **[Pokémon FireRed 3DS](https://github.com/NachoGonzalez2001/Pokemon-FireRed-3DS) v0.6.0**, published by **[NachoGonzalez2001](https://github.com/NachoGonzalez2001)**.

A huge thank-you to **DustZallax / [ZallaxDev](https://github.com/ZallaxDev)**, the creator of **[Pokémon Emerald 3Ds Dual Screen](https://github.com/ZallaxDev/pokeemerald-3Ds-dualscreen)**. That project is the inspiration and technical foundation of the FireRed 3DS port: its 3DS platform layer, audio, dual-screen design, voxel renderer and tools.

- Thanks to the [pret](https://github.com/pret/pokefirered) team for the FireRed decompilation.
- Thanks to all the artists and contributors listed in [NOTICE.md](NOTICE.md).
- Lightshifter added the stereoscopic 3D, battle speed behaviour, LED alerts and the fixes listed below.
- The original port's features and instructions are in the [upstream README](README-upstream.md).

## Features

| | |
| --- | --- |
| **Full stereoscopic 3D** | Depth in the overworld, battles, evolution scenes and the title screen |
| **ADHD mode** | Battles and evolution screens start at normal speed; your previous speed returns afterwards |
| **Hinge LED alerts** | Catch results, type matchups, shinies, low health, Pokémon Center healing and more |
| **Battery % + FPS** | Two small badges on the bottom screen |
| **Performance** | About 59 FPS at 1x with the 3D slider at maximum |

## Stereoscopic 3D

![Diagram showing Pokémon in front, text on the screen plane, and the world behind](docs/lightshifter/depth.png)

- **Overworld:** characters and the voxel world have depth.
- **Battles:** Pokémon pop out from the background, with a softer, comfortable depth.
- **Evolution:** the evolution scene is in 3D too.
- **Title screen:** stereoscopic, with the credit **LIGHTSHIFTER 3D FORK © 2027**.
- **3D slider down:** the game returns to 2D.
- **Text:** the battle HUD stays flat on the screen plane so it is easy to read.

## ADHD mode

![ADHD mode: explore fast and start every battle at normal speed](docs/images/03-adhd-mode.png)

![Speed diagram: your chosen speed, then 1x at battle start, then your previous speed after the battle](docs/lightshifter/adhd-mode.png)

- Start every battle at **1x**, even if you were exploring faster.
- Choose a faster speed during the battle if you want, using **OPTIONS > GAME SPEED** or **ZR / ZL**.
- When the battle ends, the speed you were using **before the battle** comes back.
- **Evolutions:** every evolution screen automatically drops to **1x**, then returns to your previous speed afterwards. This includes evolutions after a battle, from **Rare Candy**, from **evolution stones** and from **trades**.
- If one or more Pokémon evolve after a battle, the game stays at 1x through the evolutions and restores the speed from before the battle when the last one ends.
- LED alert timings use real time, so they stay the same at 4x.

## Right-hinge LED

![Hinge LED alerts guide](docs/images/02-led-guide.png)

![Colour guide for the right-hinge notification LED](docs/lightshifter/led-legend.png)

### Catch light

- While the ball shakes, the LED breathes in that ball's colour.
- **Green:** caught. **Red:** escaped.

| Ball | LED colour |
| --- | --- |
| Master Ball | Purple |
| Ultra Ball | Yellow |
| Great Ball | Blue |
| Poké Ball | Red and white |
| Safari Ball | Green |

### Type advantage

- **Green:** you have the upper hand.
- **Amber:** the matchup is even.
- **Red:** you are at a disadvantage.
- The colour starts **solid at 80% brightness for 3 seconds**, then gives a **gentle glow between 20% and 80%** over 5-second cycles. It never blacks out, and the colour stays consistent as it dims.
- It updates when a battle starts and when either Pokémon changes. Every colour change, and every return from another alert, starts with 3 seconds of solid colour.

![Timing graph: 3 seconds solid, followed by repeating 5-second breathing cycles](docs/lightshifter/breathing.png)

<details>
<summary>How the type colour is calculated</summary>

- Uses the game's own type chart and both types of each Pokémon.
- For each side, find the best multiplier of its types against the other Pokémon.
- **Score = your best multiplier − the enemy's best multiplier.**
- Above zero: green. Zero: amber. Below zero: red.
- This compares types, not the individual moves each Pokémon knows. In double battles, it compares one active Pokémon from each side, preferring the left slot.

</details>

### Pokémon Center healing

- **Red and white:** while your Poké Balls are on the healing machine, the LED alternates between these colours, like an ambulance.
- **Green:** when the healing jingle ends, the LED turns green for **0.8 seconds**, then turns off.
- The light works every time the healing sequence plays, even if your party is already at full HP.

### Other alerts

- **Shiny:** rainbow cycle for about 4 seconds when a wild shiny Pokémon appears.
- **Low health:** slow red pulse between 20% and 80% brightness while your Pokémon is below 1/5 HP. It never blacks out.
- **Level up:** quick gold flash.
- **Evolution:** gold shimmer during the evolution scene.
- **Legendary:** purple glow during legendary encounters.

**Priority, highest first:** catch → shiny → level up / evolution → low health → legendary → type advantage.

The LED turns off outside battles and evolution scenes, except during the Pokémon Center healing sequence described above.

## Fixes and performance

![About 59 FPS at 1x with maximum 3D; battery percentage and FPS on the bottom screen](docs/lightshifter/performance-badges.png)

- **Pokédex:** fixed a crash caused by the Pokédex header.
- **Yellow battle text:** fixed battle messages staying yellow after viewing the move list.
- **Whiteout fade:** the 3D world now fades correctly when the screen fades or goes black or white.
- **Battle HUD:** clean, readable text without doubled text or seams in 3D.
- **Performance:** about **59 FPS at 1x** with 3D maxed on a New 3DS XL. Higher game speeds are still available.

## Requirements

- **New Nintendo 3DS** or **New Nintendo 3DS XL**. Tested on a **New 3DS XL (EUR)**.
- Custom firmware (**Luma3DS**) and **FBI** or the Homebrew Launcher.
- Your own clean dump of **Pokémon FireRed (USA, Rev 1)**.
  - SHA-1: `dd5945db9b930750cb39d00c84da8571feebf417`
- For sound: `/3ds/dspfirm.cdc`, dumped from your own console with DSP1.

## Install

![Install steps: back up your save, build game data from your ROM, add this fork](docs/lightshifter/install.png)

### 1. Back up your save

- Close the game.
- Copy **`/3ds/firered3ds/firered3ds.sav`** from your SD card to somewhere safe.
- Optional: keep a copy of your current **`FireRed3DS.3dsx`** too, so you can switch back to the original port.

### 2. Build the game data

- Open the [original FireRed 3DS web builder](https://nachogonzalez2001.github.io/Pokemon-FireRed-3DS/build.html), or use the Windows builder from [upstream v0.6.0](https://github.com/NachoGonzalez2001/Pokemon-FireRed-3DS/releases/tag/v0.6.0).
- **Use upstream v0.6.0.** This fork uses the same game data as that version.
- Choose your own ROM and copy the generated `3ds` folder to the root of your SD card.
- If you already have **upstream v0.6.0** installed, you can keep its data pack.
- The builder creates `/3ds/firered3ds/firered3ds.pak`. Your ROM stays on your device.

### 3. Add the Lightshifter fork

1. Download **`FireRed3DS.3dsx`** from [this fork's v1.1 release](https://github.com/Lightshifter/Pokemon-FireRed-3DS/releases/tag/v1.1).
2. Copy it to **`/3ds/firered3ds/FireRed3DS.3dsx`**, replacing the file the builder put there.
3. Optional: copy **`FireRed3DS.smdh`** into the same folder.
4. Start the game from the **Homebrew Launcher**.

### HOME Menu icon with FBI QR

The QR code installs a small **forwarder CIA**. It only adds a HOME Menu icon that starts `/3ds/firered3ds/FireRed3DS.3dsx`, so finish steps 1–3 first.

1. Open **FBI**.
2. Choose **Remote Install → Scan QR Code**.
3. Scan this code and confirm the install.

<img src="docs/lightshifter/qr-fbi-forwarder.png" alt="FBI QR code for the FireRed 3DS forwarder CIA" width="264">

This is the same unmodified forwarder published with [upstream v0.6.0](https://github.com/NachoGonzalez2001/Pokemon-FireRed-3DS/releases/tag/v0.6.0). If you already installed that forwarder, you do not need to install it again. To update from v1.0, replace **`/3ds/firered3ds/FireRed3DS.3dsx`** with this release's file.

## Saves

- **Compatible with upstream FireRed 3DS.** This fork uses the same save file and does not change the save format.
- Save location: **`/3ds/firered3ds/firered3ds.sav`**.
- It is the standard 128 KB GBA save, which upstream also supports moving between the 3DS, GBA emulators and cartridges.
- **Back up your save before installing, updating or switching versions.**
- To go back to upstream, copy the original v0.6.0 `FireRed3DS.3dsx` back into the same folder.

## Known notes

- This release supports the **English USA Rev 1** ROM only. Upstream's Spanish, French, German and Italian builds are separate.
- Tested on a European New 3DS XL. Older 3DS and 2DS consoles are not supported by this fork's 3D mode.
- This fork and upstream share one install folder and one save file. Installing upstream again replaces this fork's executable.
- The type light is a guide based on Pokémon types. It does not check which moves are available.
- The LED turns off when you leave a battle or an evolution scene, after the Pokémon Center healing light finishes, or when the console goes to sleep.
- The web builder installs the original upstream executable. Replace that executable with this fork's `FireRed3DS.3dsx` after using it.
- Downloading optional follower Pokémon sprites needs an internet connection once, as in upstream. The game works without them.

## Changelog

### v1.1 — 2 January 2027

- **ADHD mode for evolutions:** evolution screens automatically drop to **1x** speed, then return to the previous speed afterwards. This covers evolutions after a battle, from Rare Candy, from evolution stones and from trades. If a battle is followed by one or more evolutions, the speed from before the battle returns when the last evolution ends.
- **Pokémon Center healing light:** the right-hinge LED alternates **red and white**, like an ambulance, while the balls are on the healing machine. When the healing jingle ends, it shows **green for 0.8 seconds**, then turns off. This works even if your party is already at full HP.

### v1.0 — 1 January 2027

- First release of the Lightshifter 3D fork: stereoscopic 3D, ADHD mode for battles, hinge LED alerts, bottom-screen battery and FPS badges, and crash and display fixes. See the [v1.0 release notes](https://github.com/Lightshifter/Pokemon-FireRed-3DS/releases/tag/v1.0).

## Build from source

```sh
python tools/bootstrap.py --dir C:/fr3ds/upstream
make -C C:/fr3ds/upstream/3ds_port release
```

- Needs devkitARM, libctru, citro2d and citro3d.
- `make release` builds the executable that reads the separate game data pack.
- See the [upstream README](README-upstream.md#build-developers) for more details.

## Licence

- This fork keeps the same licence terms and credits as [upstream](https://github.com/NachoGonzalez2001/Pokemon-FireRed-3DS/blob/v0.6.0/NOTICE.md). Upstream does not provide a single licence for the whole repository.
- The port code from **ZallaxDev / Pokémon Emerald 3Ds Dual Screen** is under the **MIT License**. See [NOTICE.md](NOTICE.md).
- Voxel code from **pokeemerald-multiplatform** is under the **MIT License**. See [3ds_port/src/voxel/NOTICE.md](3ds_port/src/voxel/NOTICE.md).
- Other credited artwork remains under the terms listed in those notices.
- Keep all copyright and attribution notices when sharing this project.
- Pokémon and Pokémon FireRed are trademarks of Nintendo, Game Freak, Creatures and The Pokémon Company. This is an unofficial fan project, not affiliated with or endorsed by them.

The diagrams on this page were made for this fork.
