# Third-party notices

## Ported code

Parts of `src/engine/` and `src/modules/` are ported from the SunVox 1.3b engine. [PROVENANCE.md](PROVENANCE.md) lists the files. Copies of this software, in source or binary form, must include this notice:

```
Copyright (c) 2002 - 2009, Alex Zolotov <nightradio@gmail.com>
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

* Redistributions of source code must retain the above copyright notice,
  this list of conditions and the following disclaimer.
* Redistributions in binary form must reproduce the above copyright notice,
  this list of conditions and the following disclaimer in the documentation
  and/or other materials provided with the distribution.
* The name of the author may not be used to endorse or promote products derived
  from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS
"AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT
LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR
A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR
CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR
PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF
LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING
NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

## Linked libraries

The build downloads these. `tracker_play` contains miniaudio and RtMidi, and `tracker_app` all of them. The other tools contain none.

| Component | Version | Licence | Use |
| --- | --- | --- | --- |
| [miniaudio](https://github.com/mackron/miniaudio) | 0.11.25 | Public domain or MIT-0, as you choose | Audio devices |
| [RtMidi](https://github.com/thestk/rtmidi) | 6.0.0 | MIT, with a request to share changes that isn't binding | MIDI ports |
| [dr_mp3](https://github.com/mackron/dr_libs) | 0.7.4 | Public domain or MIT-0, as you choose. It is based on minimp3, which is in the public domain (CC0) | Reading MP3 files |
| [Dear ImGui](https://github.com/ocornut/imgui) | 1.92.9b | MIT. Its font and the stb libraries in it have licences of their own, see below | Interface |
| [SDL](https://github.com/libsdl-org/SDL) | 3.4.22 | zlib licence, which asks for no notice in programs | Windows, input, file dialogs |

Copies of programs that contain RtMidi must include this notice:

```
RtMidi: realtime MIDI i/o C++ classes
Copyright (c) 2003-2023 Gary P. Scavone

Permission is hereby granted, free of charge, to any person
obtaining a copy of this software and associated documentation files
(the "Software"), to deal in the Software without restriction,
including without limitation the rights to use, copy, modify, merge,
publish, distribute, sublicense, and/or sell copies of the Software,
and to permit persons to whom the Software is furnished to do so,
subject to the following conditions:

The above copyright notice and this permission notice shall be
included in all copies or substantial portions of the Software.

Any person wishing to distribute modifications to the Software is
asked to send the modifications to the original developer so that
they can be incorporated into the canonical version.  This is,
however, not a binding provision of this license.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR
ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF
CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION
WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
```

Of the stb libraries inside Dear ImGui, we use the public domain option. Copies of programs that contain Dear ImGui must include this notice, which also covers its font ProggyForever and the code that decompresses it:

```
Copyright (c) 2014-2026 Omar Cornut (Dear ImGui)
Copyright (c) 2026 Disco Hello, Copyright (c) 2019, 2023 Tristan Grimmer (ProggyForever)
Copyright (c) 2004, 2005 Tristan Grimmer

Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## Used for testing only

The build downloads or reads these. They aren't part of this repository or of the libraries it builds.

| Component | Version | Licence | Use |
| --- | --- | --- | --- |
| [doctest](https://github.com/doctest/doctest) | 2.5.3 | MIT | Unit tests |
| [SunVox 1.3b source](https://github.com/bohwaz/sunvox) | commit `7376fbe` | BSD-3-Clause, Alex Zolotov | Compiled into the reference renderer, a local test tool |

The reference renderer isn't distributed. Publishing a build of it would require the notices from the archive, including those for the origins listed in `ROADMAP.md`.
