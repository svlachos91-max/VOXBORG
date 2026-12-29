# VOXBORG

A singing and talking choir for the **M-VAVE FM-1**: men, women, children and robots. Play one key and four voices harmonize around it, record it as a loop, then make the choir speak with your own voice through a vocoder.

![VOXBORG singing](docs/img/screen-singing.png) ![The voice equalizer](docs/img/screen-eq.png) ![A sample](docs/img/screen-sample.png)

By Stéphane Vlachos (M00NΔ@RK). VOXBORG is a modified version of [CHOIR-1](https://github.com/crystalin/fm1choirs) ("David's choirs") by **Alan Sapede**, itself inspired by *Choir* by David Li. The harmonizer, the voices and the presets are his; the additions are listed below. Unofficial, free, without warranty.

**[Play it in the browser](https://svlachos91-max.github.io/VOXBORG/play/)** (there the vocoder uses its robot voice; the microphone works in RemoteFM1).

## What it adds to CHOIR-1

- **Sequencer:** records what the four mouths sing (chords, velocity, pressure) and up to a minute of what the vocoder says, then loops it. While it plays, the vocoder's Mix, Level, Formant shift and equalizer work on the recorded voice too. Tempo, quantize that never changes the take, loop or one-shot, metronome with a one-bar count-in.
- **Who sings:** men, women and children in any mix of up to four mouths, with 1 to 4 singers behind each mouth.
- **16-band vocoder:** the held chord, or the loop, speaks with your voice. Without an input, a talking robot takes over in time with the track. A graphic equalizer (four knobs, 12 dB up and down, over a live 16-band meter) shapes the voice, live or recorded.
- **Sample:** a piece of the voice in the track (an "oh", an "ah", a word, up to about 2 seconds) becomes a sound for the keys. Every key says it at its own pitch, never faster or slower; it can be recorded into a new track.
- **New heads:** men, women and children, or robots; the original floating lips are still there.

## Install

**In [RemoteFM1](https://remotefm1.com)** (browser, iPhone, iPad, Android, Mac): download `voxborg-X.Y.Z.rfm1` from the [releases](../../releases) and open it in the player. Turn on "Audio input" to use the vocoder with your microphone.

**On an FM-1:** download `voxborg-X.Y.Z.fwsc` from the [releases](../../releases) and install it with an FM-1 package installer.

Version 0.7.0 was tested on a real FM-1: installed from the official V15, played, saved, reloaded after a power cycle, and replaced by RemoteFM1.

> **Back up first.** VOXBORG does not read projects, voices or samples of other firmwares, and it writes its own data (settings, the loop and its voice) in the flash area where they keep theirs. Saving a loop can overwrite them.

## Good to know

Neither of these is a bug in VOXBORG.

### The vocoder shows a red "NO USB" or "NO MIC"

The FM-1 has no built-in microphone. A red `NO USB` (`NO MIC` in RemoteFM1, and on the FM-1 up to version 0.7.0) only means that no sound is coming in: the vocoder needs an audio input, and until it gets one the talking robot speaks instead. To record your voice with `REC`, have the sound coming in first.

- **From a computer:** connect the FM-1 over USB and choose **FM-1** or **Felucca** (the name can vary) as the computer's sound output. Play something with speech: `NO USB` becomes `USB`. It comes back about a second after the sound stops.
- **With your own voice:** the computer has to send its microphone to that output. Use headphones, or the microphone hears the choir too.
- **In RemoteFM1:** turn on "Audio input" and allow the microphone.
- **Without any input:** on the Vocoder page (`FX` twice), turn K2 to `ROBOT`.

### The install stays at "UPDATING 0%"

The FM-1 has restarted in update mode and is waiting, but the browser has not found it again over USB. Nothing is broken:

1. Leave the FM-1 on. Unplug the USB cable, wait 5 seconds, plug it back in.
2. Close every other page or program that uses the FM-1 or MIDI, then reload the installer page.
3. Choose **the same `.fwsc` file** again and start the install. It finishes the write.

Then leave the cable in until the installer says it is done.

## Controls

| Button | What it does |
|---|---|
| `REC` | Record: starts at your first note, or after the count-in. Again: stop. Held 1 s: delete the track |
| `PLAY` | End the take and loop it; stop; play. Held, track stopped: drone |
| `SEQ` | With no note held: the Track page. With a note held: another chord |
| `ARP` | Who sings. Held: next colours and layout |
| `SEL` | Auto-choir or free four-voice poly. Held: scale lock |
| `OCT-` `OCT+` | Octave |
| `SAVE` | Save settings and track. Held 1.5 s: reset the preset |

A key played over the loop takes the four mouths; the loop sings on when you let go. A deleted track is gone for good at the next `SAVE`.

`PRESET`: preset. `ALGO`: vowel. `SELECT`: harmony style. These always work, also while the loop plays.

| Page | Button | K1 | K2 | K3 | K4 |
|---|---|---|---|---|---|
| Sing | `HOME` | Vowel | Open | Glide | Breath |
| Harmony | `EDIT` | Mode | Key | Style | Motion |
| Voice | `ENV` | Head size | Attack | Release | Lag |
| **Choir** | `ARP`, or `ENV` again | Men | Women | Kids | Singers per mouth |
| Vibrato | `LFO` | Depth | Rate | Humanize | Delay |
| Space | `FX` | Reverb | Size | Warmth | Width |
| **Vocoder** | `FX` again | Mix | USB (or mic), or robot | Level | Formant shift |
| **Voice EQ** | `FX` a third time | Low | Low mid | High mid | High |
| Touch | `GLO` | Pressure target | Depth | Sensitivity | Velocity |
| **Look** | `GLO` again | Heads | Colour | Layout | |
| **Track** | `SEQ` | Tempo | Quantize | Loop | Click |
| **Sample** | `SEQ` again | Start | Length | Off, once, hold, loop, reverse | Speed |

**The example track:** while nothing is recorded, `PLAY` sings an example, and `SEQ` twice opens a sound from it to play on the keys. Your first take replaces it; delete your track and it is back.

To play a sample: record a voice with the vocoder, press `SEQ` twice (no key held), then `SEQ` again for the next sound in the track, and play. `HOLD` stays on the vowel as long as the key; `SEL` (Poly) plays single notes instead of chords. K3 to `OFF` ends it.

**MIDI in** (USB, TRS): notes, pitch bend, aftertouch, CC1 vowel, CC2/CC11 open, CC5 glide, CC64 hold, CC71 breath, CC91 reverb. **MIDI out** (USB): the notes you play. The loop is not sent as MIDI.

## Build

Linux x86-64 or WSL2:

```sh
git clone --recursive https://github.com/svlachos91-max/VOXBORG.git && cd VOXBORG
./base/tools/setup_toolchain.sh --only jieli,ac79-sdk
./tests/run_unit.sh                    # unit tests
./tests/run_sim.sh                     # the whole app in the simulator (needs Pillow)
./build.sh --no-ble --release 0.9.1    # app/build/voxborg-0.9.1.fwsc
./build.sh --rfm1 --release 0.9.1      # app/build/voxborg-0.9.1.rfm1 (needs Emscripten)
```

`build.sh` applies `patches/fm1-base-voxborg.patch` to `base/` once: the microphone input for RemoteFM1. A new release on GitHub with a tag such as `v0.7.0` makes it build, test, sign and publish the release. Package identity: `FM-1_869` followed by the version (0.7.0 is `FM-1_869000700`).

## Licence

- VOXBORG and CHOIR-1 (`app/`, `tests/`, `build.sh`): **MIT**, see [LICENSE](LICENSE) and [CREDITS.md](CREDITS.md).
- `base/` ([fm1-base](https://github.com/charlesvestal/fm1-base) by Charles Vestal, with felucca-bsp by Leo Kuroshita / Hügelton Instruments), the patch to it, and the browser player: **MPL-2.0**.
- JieLi AC79 SDK boot files inside the `.fwsc`: **Apache-2.0**.

M-VAVE and FM-1 are trademarks of their owners; this project is not affiliated with them.
