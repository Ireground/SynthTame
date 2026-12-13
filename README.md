# SynthTame

Synth resonance and fizz tamer (VST3), the synth version of AutoTame. It tames supersaw fizz, harshness, whistling resonances and filter-sweep peaks with clean dynamic EQ: learned fixed corrections plus FOLLOW, which chases resonances as they move.

## How to use

1. Put SynthTame right after the synth, or on a bus of synths.
2. **FOLLOW** is on from the start: it chases resonances as they move (filter sweeps, whistling chords, fizzy supersaws). Set **DEPTH** (the most it may cut), **SENSITIVITY** (how little a peak must stick out) and the **RANGE** where it works (drag the two round handles).
3. To also learn the fixed problems, pick how to learn:
   - **WHOLE SONG**: in REAPER, a synth already rendered to audio is read straight off the track (no playback). On a MIDI track the synth only makes sound while playing, so press play and let the song run: it stops by itself when playback stops.
   - **LEARN**: starts over. Play a part, then **STOP LEARNING**.
   - **ADD SECTION**: learn another part and add its corrections to the ones you have.
4. **AMOUNT** sets how hard the learned corrections work. Right-click a correction (list or graph) to remove it.

## What it learns

| Correction | What it is | How it cuts |
|---|---|---|
| Fizz | Too much above 6 kHz (the supersaw headache) | High shelf, cuts the excess and harder on spikes |
| Harshness | Too much 2-5 kHz bite | Wide bell, same idea |
| Whistle / Resonance | A narrow peak that sticks out (resonant filter, wavetable formant) | Narrow bell when it sticks out |
| Rings on C2, G2 (for example) | A resonance that only rings while certain notes play, chords included | Only while those notes play. Needs MIDI: REAPER's MIDI items on the same track, or MIDI input |
| Mud | Low-mid build-up (150-500 Hz) | Broad bell |

## Controls

- **STEREO / MID-SIDE**: in Mid/Side the centre and the sides are learned and corrected separately (list tabs MID and SIDE). Wide supersaws often get harsh only in the sides.
- **SPEED**: Smooth, Normal or Fast (for both learned corrections and FOLLOW).
- **FOLLOW** on/off and **LISTEN** (hear only what FOLLOW removes). The headphones on each correction play only what it removes.
- **DELTA**: hear everything SynthTame removes. **AUTO GAIN**, **OUTPUT**.
- **SAVE PROFILE / LOAD PROFILE**.

No saturation anywhere, so there is nothing to alias and no oversampling is needed.
