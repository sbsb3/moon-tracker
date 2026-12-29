# Supertracks

Usually every pattern on the timeline has tracks of its own. SunVox 2.0 added a second mode, in which patterns share them: one pattern can start a note, and another can slide, change or end it. This is how our engine plays that mode.

The SunVox manual describes it in a few sentences. The rest was measured with SunVox 2.1.4d: about 150 small songs, played by both, sound the same but for [some differences](#differences).

## How it plays

- The mode belongs to the whole song. The timeline is then divided into 64 rows, 32 units high, which are the supertracks. A pattern belongs to the row that is nearest to its upper edge. Everything above the first row belongs to it, and everything below the last one to that.
- Track 1 of every pattern on a supertrack is the same track, and so on. It plays one note at a time, and has one effect memory. Effects without a module number go to the note that sounds there, whichever pattern began it.
- If patterns on a supertrack overlap, the cells of all of them play, in the order in which the patterns begin.
- The end of a pattern ends whatever sounds on the tracks where it began a note, even if another pattern has replaced that note since. It leaves a track alone if it ended its own last note there itself, with a note off or effect 1C. With "Keep notes" ("don't turn off notes at the end of the pattern" in SunVox), they sound on until another cell ends or replaces them, or until the song ends or repeats. The setting belongs to a pattern and all its clones, and does nothing in the usual mode.
- Splitting a pattern turns "Keep notes" on for its first part if notes sound over the cut and the second part ends them all. Then the song sounds the same.
- A jump ends all notes, also those that would be kept, and resets the effects as described in [pattern-effects.md](pattern-effects.md#jumps). Otherwise the effect memory lasts from pattern to pattern, also over gaps, unlike in the usual mode.
- A supertrack has as many tracks as its widest pattern.
- Edits during playback leave notes alone as long as their pattern stays on the supertrack.

## In files

| SunVox chunk | Ours | |
| --- | --- | --- |
| `FLGS`, bit 0 | `flags` of the project, bit 0 | Supertracks are on |
| `PFLG`, bit 1 | `appearance` of the pattern, bit 1 | Keep notes |
| `PYYY` | `y` of the slot | Position, 32 units per supertrack |

The two bits come from [Radiant Voices](https://github.com/metrasynth/radiant-voices) (MIT) and its test song `supertracks.sunvox`. The height of a row comes from the manual, which gives the timeline's grid as "supertrack / 32".

## Differences

- **Delayed cells** (effects 1D and 40 to 5F) play in every pattern. In SunVox, they are lost if another pattern on the supertrack began earlier and still plays, even on tracks that the other one doesn't have. This looks like an oversight, so we don't copy it.
- **More than 32 tracks:** SunVox doesn't always end the notes of a pattern with more than 32 tracks. We do.

## Guesses

- Turning the mode on or off during playback ends all notes.
- Beyond the 127th row, SunVox gave different results from one run to the next. Ours treats these rows like all others below the last supertrack.
