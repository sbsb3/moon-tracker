# XM and MOD files

How songs of FastTracker 2 (XM) and ProTracker (MOD) become ours. The readers and the conversion are written from the published layouts of the files and from what is generally known about both programs. No code of a player was used, and least of all the GPL library in SunVox's archive.

"Open" and "Merge" take both kinds of file, and so does `tracker_convert`. The result is a new song, which has no file yet. `formats/xm_reader` and `formats/mod_reader` read them, and `editor/xm_import` makes the song.

## What can be read

- XM files of version 1.04, with up to 128 channels. Samples that ModPlug Tracker has packed with ADPCM are left out, which is reported.
- MOD files with 31 samples whose mark tells the number of channels: `M.K.`, `M!K!`, `M&K!`, `N.T.`, `FLT4`, `CD81`, `OKTA`, `OCTA`, `6CHN` and the like, `12CH` and the like, `TDZ1` to `TDZ3`. Not `FLT8`, and not the older files with 15 samples, which have no mark.
- A file that ends early gives what is there.

## How it becomes a song

The importer plays the file through once, and writes down what happens.

- **Patterns** follow each other as they are played. Jumps, loops inside a pattern and repeated rows are written out. If a pattern comes again and would be the same, it is a clone. If it isn't, because a note or an effect goes on from before, it is a pattern of its own. The song ends where it would repeat, and its restart line is there.
- **[Supertracks](supertracks.md)** are on, and all patterns keep their notes, because notes in trackers sound on from pattern to pattern.
- **Tracks:** a channel has the same tracks in all patterns. It gets one for each effect that a cell needs, connected with "previous track" (`<<`). FastTracker's cells have two effects, one of them in the volume column, and some effects need more here. What concerns the whole song is on the last tracks.
- **Instruments** become Samplers, with their envelopes, vibrato, loops and tuning. Those without sound, which often hold a text, are left out. The volume of a sample is in the notes, because effects set it anew.
- **Notes cut each other:** in a tracker, a new note ends the old one of its channel at once. Here a released note goes on for as long as its envelope lets it. So if an instrument has a volume envelope, the next note takes a second set of tracks, while the old one is made silent.
- **Slides** lead to the exact pitch at the end of the line ("set pitch" with effect 03), so nothing adds up. Slides in Amiga periods, as in MOD files and some XM files, are right at the end of each line, and even in between. A slide in the same cell as a new note is rounded to 1/64 of a semitone per tick.
- **Volume slides** leave out the first tick of a line, as in trackers. Effect 34 sets this at the start of every pattern.
- **The global volume** is an Amplifier behind all Samplers. It exists only if the song uses it.
- **Panning** of MOD files: channels 1 and 4 to the left, 2 and 3 to the right, half as far as on an Amiga.

## What is left out

These are reported: tremolo, tremor, the place in an envelope, changes of the volume when a note is repeated (Rxy), glissando, and other shapes of the vibrato than the sine. The filter switch of the Amiga is ignored.

Other differences:

- A sample's panning is added to that of the notes in the Sampler. If a sample is far to one side, a note can't get all the way to the other. This is reported.
- A repeated note (E9x, Rxy) loses the panning that an effect gave it.
- If the instrument's own vibrato is a ramp, it always goes the same way.
- A delayed note keeps its volume and panning, but not the other effects of its cell.
- When the song repeats, notes don't sound on over its end.

## Compared with SunVox

SunVox 2.1.4d can open these files too. Eight small songs were opened with its library and with ours, and pitch and volume were compared on every tick. Notes, tuning, the units of slides and volumes, arpeggio, delay and repeated notes are the same. SunVox does less than a tracker in some places, where ours follows the tracker:

| | SunVox 2.1.4d | Ours |
| --- | --- | --- |
| Two effects in a cell | Drops one | Keeps both |
| Slides in Amiga periods | As if they were linear | As on an Amiga |
| Vibrato | An eighth as deep, and the pitch stays where it ends | As in FastTracker, and the pitch returns |
| New note with an envelope | The old one rings on | Silences it |
| Global volume, E5x, ECx, panning slides | Without effect | Played |

No song by a real musician has been tried yet, and nothing was compared with FastTracker or another player.

## Guesses

- The volume and pitch effects of ProTracker without a parameter do nothing (1, 2, A, E1, E2, EA, EB). In XM files they repeat the last one.
- FastTracker plays the notes of an arpeggio in the other order if the ticks per line can be divided by 3. At other speeds, ours takes the usual order, though FastTracker begins elsewhere in it.
- FastTracker's bug with loops that carry over into the next pattern isn't copied.

## Limits

A song ends after 65536 lines, or 2^21 events, which is reported. A pattern has at most 256 lines and 256 tracks. If channels need more tracks, some effects are left out. All patterns together have at most 2^22 cells.
