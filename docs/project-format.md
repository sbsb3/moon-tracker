# Project format, version 1

How the project saves songs. The usual file extension is `.tracker`. The extension and the `format` identifier are placeholders until the project has a name, and will change once, before the first public release.

A project is a ZIP archive with a JSON file, `project.json`, and separate files for larger blocks of data. It holds everything that our importer reads from a `.sunvox` file, including the parts that it doesn't understand. The reader is `src/formats/project_reader.cpp` and the writer `project_writer.cpp`.

## Archive

- An ordinary ZIP archive in one part, not encrypted, and without ZIP64. Files are stored or compressed with Deflate. We write them stored.
- `project.json` is at the top level. Its position in the archive doesn't matter; we write it first.
- Paths are relative and use `/`. They contain no `.` or `..` parts, backslashes, colons or control characters. No two files have the same path.
- No timestamps are recorded: they are all set to 1 January 1980. The same project always gives the same file.

Limits: 65534 files, 1 GiB in total after decompression, 256 MiB for `project.json`, 8388608 JSON values nested at most 64 deep, 65536 module slots, 65536 pattern slots, and 33554432 stored pattern events.

## Values

`project.json` is strict JSON (RFC 8259) in UTF-8 without a byte order mark. An object can't have two members of the same name. Members can be in any order.

| Kind | Written as |
| --- | --- |
| Integer | A number without fraction or exponent. "i32" and "u32" below are 32 bits, signed and unsigned |
| Text | A string. Text that isn't valid UTF-8, which SunVox files can contain, is `{"bytes": "..."}` with hexadecimal digits |
| Colour | `"#rrggbb"` |
| Hexadecimal | A string with two digits per byte, in either case |
| Data | Two forms, as members of the object that owns the data: `"hex"` with the bytes themselves, or `"file"` with a path in the archive. We use a file for more than 64 bytes. A file belongs to one block of data only |

Every member except `format` and `version` can be left out, and then has the default given below. "None" means that leaving it out has a meaning of its own.

## Project

| Member | Kind | Default | Meaning |
| --- | --- | --- | --- |
| `format` | text | required | `"tracker-project"` |
| `version` | integer | required | Version of this format, `1` |
| `name` | text | empty | |
| `bpm` | 1 to 65535 | 125 | |
| `ticks_per_line` | 1 to 65535 | 6 | |
| `delays` | `"exact"` or `"ticks"` | `"exact"` | Whether effects 40 to 5F are exact or round down to a tick; see [pattern-effects.md](pattern-effects.md) |
| `restart_line` | i32 | 0 | The line that follows the last one when the song repeats. Outside of the song, it is the first line |
| `global_volume` | u32 | 80 | |
| `grid_beat` | 1 to 32 | 4 | Time grid of the pattern editor: lines per beat |
| `grid_bar` | 0 to 32 | 4 | Beats per bar; 0 for no bars |
| `sync` | u32 | 9 | What another MIDI device may do with the song, as in SunVox files. Bit 0: start and stop it. Bit 1: set the tempo. Bit 2: move it. Bits 3 to 5 are the same for a program that SunVox runs inside of, and we only keep them; see [sync.md](sync.md) |
| `flags` | u32 | 0 | As in SunVox files. Bit 0: supertracks, so patterns in the same row share their tracks; see [supertracks.md](supertracks.md) |
| `sunvox_version` | u32 | 0 | SunVox version that wrote the imported song |
| `sunvox_base_version` | u32 | 0 | SunVox version that the song was started in |
| `modules` | array | empty | A module or `null` for each slot. Slot 0 is the output |
| `patterns` | array | empty | A pattern slot or `null` for each slot |
| `sunvox_chunks` | array | empty | See below |

Links, clones and events refer to slots by number, starting at 0, so empty slots count.

## Module

| Member | Kind | Default | Meaning |
| --- | --- | --- | --- |
| `type` | text | empty | SunVox's name of the type. Empty for the output |
| `name` | text | empty | |
| `flags` | u32 | 0 | As in SunVox files. Bit 1 marks the output, bit 7 mute, bit 8 solo, bit 14 bypass |
| `finetune` | i32 | 0 | 256 units per semitone |
| `relative_note` | i32 | 0 | In semitones |
| `x`, `y`, `layer` | i32 | 0 | Position in the module view |
| `scale` | u32 | 256 | Size in the module view; 256 is normal |
| `color` | colour | none | |
| `picture` | text | none | What the module shows of its sound: `none`, `oscilloscope`, `points`, `bars`, `mirrored_bars`, `stereo` or `spectrum`. Without this member, it shows what the module view is set to |
| `inputs` | array of i32 | empty | Slots that feed this module. −1 is an unused place |
| `input_ports` | array of i32 | empty | For each of `inputs`, its place among the outputs of the module that it comes from. Missing ones are 0; if two links claim a place, the second one takes the first free place |
| `input_targets` | array of i32 | empty | For each of `inputs`, the number of the controller of this module that the link leads to, from 1 to 255; see [event-modules.md](event-modules.md#links-to-controllers). Missing ones are 0: the link leads to the whole module. A link with any other number does nothing |
| `controllers` | array of i32 | empty | Values in the order of SunVox's controller numbers |
| `midi_notes` | text | `selected` | When the module plays the notes of MIDI devices: while it is `selected`, `always` or `never` |
| `midi_channel` | 0 to 16 | 0 | The MIDI channel of these notes, or 0 for all |
| `midi_out` | text | empty | Name of the MIDI port that the module plays; see [midi-output.md](midi-output.md) |
| `midi_out_channel` | 1 to 16 | 1 | Its MIDI channel |
| `midi_out_bank` | −1 to 16383 | −1 | Bank to choose before the first note, or −1 for none |
| `midi_out_program` | −1 to 127 | −1 | The same for the program, counted from 0 |
| `midi_controls` | array | empty | Controllers of MIDI devices that change this module, as below |
| `data_slots` | u32 | 0 | Declared number of data blocks |
| `data` | array | empty | Samples and similar data, as below |
| `sunvox_chunks` | array | empty | See below |

An element of `data` has `index` (u32, default 0), optionally `flags` and `sample_rate` (u32), and the data itself. What it means depends on the type of module. Bytes are kept as they were in the SunVox file. A MetaModule's block 0 is a complete song file, either in SunVox's format or a project as described here; see [metamodule.md](metamodule.md).

An element of `midi_controls` has these members. No two of a module have the same `controller`; without one, or with a second one, the element is left out.

| Member | Kind | Default | Meaning |
| --- | --- | --- | --- |
| `controller` | 1 to 255 | required | The module's controller, by its SunVox number |
| `channel` | 0 to 16 | 0 | MIDI channel, or 0 for all |
| `number` | 0 to 119 | 0 | Number of the MIDI controller |
| `first`, `last` | 0 to 65535 | 0, 32768 | Values as in patterns, for the lowest and the highest position. The first may be the larger one |

A module of an unknown type is valid. Programs keep all of it and treat it as silent.

## Pattern slot

| Member | Kind | Default | Meaning |
| --- | --- | --- | --- |
| `x` | i32 | 0 | Position on the timeline, in lines |
| `y` | i32 | 0 | Vertical position on the timeline |
| `flags` | u32 | 0 | As in SunVox files. Bit 0: a clone. Bit 3: mute. Bit 4: solo; only such patterns play then, but not those that are muted |
| `pattern` | object | none | The pattern in this slot |
| `clone_of` | i32 | none | Slot of the pattern that this one repeats. Not together with `pattern` |
| `sunvox_chunks` | array | empty | See below |

### Pattern

| Member | Kind | Default | Meaning |
| --- | --- | --- | --- |
| `name` | text | empty | |
| `tracks` | 0 to 1024 | 0 | |
| `lines` | 0 to 1048576 | 0 | |
| `height` | u32 | 0 | How the timeline shows it, in the units of `y`. 0 is 32 |
| `appearance` | u32 | 0 | As in SunVox files. Bit 0: no icon. Bit 1: with supertracks, notes sound on after the pattern's end |
| `foreground` | colour | `#000000` | |
| `background` | colour | `#ffffff` | |
| `icon` | hexadecimal, 32 bytes | none | 16 × 16 pixels, one bit each |
| `events` | array of strings | empty | The events that aren't empty |
| `stored_events` | integer | `tracks` × `lines` | Only for damaged songs whose events were cut short: how many cells the pattern really has, line by line |

An event is a string of eight decimal numbers with one space between them:

```
line track note velocity module controller effect value
```

Lines and tracks start at 0. In the other six, 0 means "nothing here":

| Number | Range | Meaning |
| --- | --- | --- |
| note | 0 to 255 | 1 is the lowest note, 128 is note off, and higher ones are commands |
| velocity | 0 to 255 | Velocity plus one |
| module | 0 to 65535 | Module slot plus one |
| controller | 0 to 255 | Controller number, starting at 1 |
| effect | 0 to 255 | Effect number |
| value | 0 to 65535 | Parameter of the controller or the effect |

Each cell appears at most once.

## Files for single modules

A module can have a file of its own. The usual extension is `.trackermodule`, a placeholder too. It is an archive with the same rules and limits, but with `module.json` instead of `project.json`:

| Member | Kind | Meaning |
| --- | --- | --- |
| `format` | text | `"tracker-module"` |
| `version` | integer | Version of the project format, `1` |
| `module` | object | A module as in a project. It needs a `type` |

Links belong to the song, so `inputs`, `input_ports` and `input_targets` are written empty and ignored. Unknown members of the module are kept. There is no place for those beside it, nor for unknown files, so they are reported and dropped.

## Unknown contents

- **`sunvox_chunks`** has the chunks of an imported song that we don't interpret, in their order. Each has an `id`, a text of exactly four bytes, and data.
- **Unknown members** of the project, a module or a pattern slot are kept as they were written, and saved again. In other objects they are dropped with a report.
- **Unknown files** in the archive are kept too, except those with an unsafe path.

## Damaged files

An archive whose directory or `project.json` can't be read is rejected. Otherwise the reader loads what it can: a bad value gets its default, a missing or damaged data file becomes empty, and each case is reported.

## Versions and migration

1. A program rejects files with a higher `version` than it knows. It must not guess, because saving again could lose data.
2. The version goes up with every change to what we write: a new member, a new meaning, or another range or default. It is one number, without minor versions.
3. A program opens every earlier version. The reader converts older files step by step, from each version to the next, and saves in the current one.
4. `tests/data/` has a file of every version, which must load with the same contents for ever. A released file is never replaced. A new version adds a file.
5. Until the first public release, version 1 may still change without these rules.

Unknown members are therefore not a way to extend the format. They protect what other tools add; such tools should use a name with a prefix of their own.

## Saving safely

`replace_file()` writes a temporary file in the same folder, flushes it to the disk, and then renames it over the old one, so a crash leaves either the old project or the new one. Before that, `write_project()` reads its own output back and compares it with the project, and refuses to save if anything differs.
