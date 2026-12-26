# Bytestorm

A free bytebeat synth for the **M5Stack Cardputer ADV**.

**[Open the web flasher and sound lab](https://meteteq.github.io/bytestorm/)**

[![Bytestorm web flasher and sound lab](docs/screenshot.png)](https://meteteq.github.io/bytestorm/)

Bytebeat is music made from one short line of maths. Bytestorm plays those formulas live on the Cardputer and puts their numbers under your fingers as A, B and C controls.

## What's in it

- **120 built-in programs plus 8 slots of your own**
  - **Glitch Storm (16):** the equations from the Glitch Storm synth by Spherical Sound Society, used with his permission
  - **Classics (16):** well-known one-liners by viznut, tejeez, stephth, xpansive, miiro and others
  - **Community (88):** formulas from r/bytebeat, pouet.net, dollchan, noisebridge and other forums, with the author's name shown on screen
- **Live controls:** A, B, C, pitch, speed, reverse, loop and drift
- **Effects:** filter, wavefolder, reverb, echo, bit crush, stutter and tape stop
- **Tilt control:** bend A and B by tilting the Cardputer
- **SD card:** record WAV files, save and load presets
- **Formula editor** on the device
- **Three visual views**, a full-screen mode and colour themes
- **Web sound lab:** play every formula in the browser, write your own, and send it to the Cardputer over USB

## Install

**Cardputer ADV only.** It has not been tried on the original Cardputer. Start at low volume.

### From SD card (keeps Launcher and your other apps)

You need [bmorcelli's Launcher](https://github.com/bmorcelli/Launcher) on the Cardputer.

1. Download [`Bytestorm-ADV.bin`](https://github.com/Meteteq/bytestorm/raw/main/firmware/Bytestorm-ADV.bin) and copy it to the SD card.
2. Turn on the Cardputer and press **enter** on the Launcher screen.
3. Choose **SD**, pick `Bytestorm-ADV.bin`, then **Install**.

To get back to Launcher, press **ctrl + del** in Bytestorm, then tap a key on the Launcher boot screen.

### Over USB (wipes everything on the Cardputer)

This erases Launcher, any other firmware and your saved USR sounds.

1. Open the [web flasher](https://meteteq.github.io/bytestorm/) in Chrome or Edge on a computer.
2. Plug in the Cardputer with a **data** USB-C cable and press **Flash Bytestorm**.
3. Pick the **USB JTAG/serial debug unit** port. If no port shows up, hold **G0** while you plug in the cable.

You can also flash [`bytestorm-adv-merged.bin`](https://github.com/Meteteq/bytestorm/raw/main/firmware/bytestorm-adv-merged.bin) at address `0x0` with esptool or M5Burner.

## Controls

Hold **shift** for bigger steps. Press **`` ` ``** on the device for help.

| Key | Does |
|---|---|
| `1`-`8` | Program 1-8 in the current bank |
| `,` / `/` | Previous / next program |
| `;` / `.` | Bank up / down |
| `q` `w` `e` / `a` `s` `d` | A, B, C up / down |
| `r` / `f` | Pitch up / down |
| `z` / `x` | Speed (t-step) down / up |
| `t` / `g` | Filter cutoff up / down |
| `y` / `h` | Resonance up / down |
| `b` | Filter type |
| `u` / `j` | Bits up / down (bit crush) |
| `i` / `k` | Echo amount up / down |
| `o` / `l` | Echo time up / down |
| `space` | Loop on / off |
| `n` / `m` | Loop shorter / longer |
| `v` | Reverse |
| `'` | Drift on / off |
| `[` / `]` | Drift slower / faster |
| `enter` | Dice: random A, B and C |
| `\` | Set t to 0 |
| `c` | Change view |
| `p` | Mute |
| `-` / `=` | Master volume |
| `tab` | Edit the formula (`enter` applies, `tab` cancels) |
| `ctrl` + `1`-`8` | Store the sound in USR1-8 (press twice to overwrite) |
| `ctrl` + `del` | Reboot, back to Launcher |

Hold **fn** for the second layer:

| fn + key | Does |
|---|---|
| `q` / `a` | Wavefolder up / down |
| `w` / `s` | Reverb up / down |
| `e` / `d` | Stutter on / off, stutter length |
| `t` | Tape stop |
| `g` | Tilt to bend A and B |
| `r` | Record WAV to the SD card |
| `o` / `l` | Save preset / load next preset |
| `z` | Undo / redo |
| `x` | Turn the fn effects off |
| `c` | Colour theme |
| `f` | Full-screen visual |
| `p` | Rotate the screen (use this if it comes up sideways) |

## Writing formulas

Use `t` (time) and `a`, `b`, `c` (the controls) with the usual C operators: `+ - * / % << >> & | ^ ~ ! < > <= >= == != && || ?:`. The maths is 32-bit integer, dividing by zero gives 0, and the low 8 bits are what you hear. Formulas can be up to 240 characters.

Try `t*((t>>a|t>>b)&c&t>>4)` with A = 12, B = 8 and C = 63.

## Build it yourself

```sh
pip install platformio esptool
./build.sh
```

That makes both `.bin` files in `firmware/` and the flasher page in `docs/index.html`.

## Credits and licence

Thank you to Spherical Sound Society. The Glitch Storm MK2 is what started this project.

Every formula author is listed in [CREDITS.md](CREDITS.md). The Bytestorm code is under the [MIT licence](LICENSE); the formulas belong to their authors. If one is yours and you want it taken out, [open an issue](https://github.com/Meteteq/bytestorm/issues).
