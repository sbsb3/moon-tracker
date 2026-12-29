# Sync

Another MIDI device or program can start and stop the song, set its tempo, and move it. The code is `src/engine/midi_sync.cpp`, on the audio thread, and `editor/midi_settings` chooses the messages. We don't send a clock ourselves.

## Settings

- **The source** is one MIDI port, in the settings on the MIDI page. At first there is none, so that no device starts a song by surprise. Notes of the port are only used if it is chosen for notes too.
- **What it may do** belongs to the song: start and stop, tempo, and position. SunVox files have this in the chunk `SFGS`: bits 0 to 2 for MIDI, and bits 3 to 5 for a program that SunVox runs inside of, such as an AU host. We only keep the latter. A song without the chunk allows start and stop.

The meaning of the bits comes from Radiant Voices, an open-source library for SunVox files. No code was taken, and it wasn't checked with a file that SunVox wrote with other values.

## Messages

| Message | Needs | What it does |
| --- | --- | --- |
| `FA` start | start and stop | Plays from the first line, also if the song plays already |
| `FB` continue | start and stop | Goes on at the last song position, or else at the line where the song stopped. Nothing if it plays |
| `FC` stop | start and stop | Stops the song and ends a recording |
| `F2` song position | position | Moves a song that plays. Otherwise, continue begins there |
| `F8` clock | tempo | Sets the tempo |

- The song position counts sixteenths, which are 6 ticks. It becomes a line with the ticks per line that the song starts with, rounded down. Effects that jump or change the speed aren't taken into account.
- A position after the end stops the song, or goes round if it repeats.
- While notes are recorded, start and position do nothing if the song plays, so that what was played stays in order.

## Clock

A MIDI clock is a tick, because both have 24 per beat.

- **Tempo:** the average over the last beat. If the last 4 clocks differ from it by more than 20 %, only they count, so that a new tempo is taken over soon. From 10 to 1000 BPM. It replaces the tempo of the song and of tempo effects, but not the ticks per line.
- **Beginning:** the song starts with the start message. The first clock after it is the beginning for the other device. The song then speeds up or slows down by at most 5 % until its ticks lie on the clocks, which takes some seconds. After that, the two don't drift apart.
- **Started here:** if the song was started in our program, it has no common beginning with the other device, and only follows its tempo.
- **End:** if the clock stops while the song plays, the song goes on at the last tempo. Once it has stopped too, its own tempo is back after a second. If the other device then starts it again, it begins with the last tempo of the clock.
- **Delay:** the delay of the sound card isn't made up for, so what is heard comes later than the clock by that much.

The clock's messages are timed when they arrive, not when the next block of sound begins. Unlike everything in the song itself, the result depends on that time.

## Guesses

How SunVox behaves wasn't measured, since its library has no MIDI input. All of the above beyond the three permissions is ours, above all: where continue goes on, what happens with a clock that stops, that tempo effects are overridden, and that recording comes first.
