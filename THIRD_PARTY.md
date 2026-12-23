# Third-party components

Built into the `pooria-audio` program. All are free of charge; the exact commits are in
`scripts/fetch-deps.py`.

| Component | Used for | License stated by its authors |
| --- | --- | --- |
| [miniaudio](https://github.com/mackron/miniaudio) 0.11.26 | devices, WAV, FLAC and MP3 | public domain (Unlicense) or MIT-0 |
| stb_vorbis, inside miniaudio | Ogg Vorbis | public domain (Unlicense) or MIT |
| [PortMidi](https://github.com/PortMidi/portmidi) 2.0.8 | MIDI ports | MIT |
| [KISS FFT](https://github.com/mborgerding/kissfft) 131 | frequency analysis | BSD-3-Clause |
| [POORIA](https://github.com/xpoorib/pooria-language) compiler, VM and standard library | the language | no license file at the pinned commit |
| [POORIA AI](https://github.com/xpoorib/pooria-ai) (`AI.por`) | `SoundAI` | MIT (package manifest) |
| MinGW-w64 and GCC runtime (Windows builds only) | | MinGW-w64 runtime licenses; GPL with the GCC Runtime Library Exception |

On Linux the public headers of [alsa-lib](https://github.com/alsa-project/alsa-lib) 1.2.9
(LGPL-2.1) are used to compile PortMidi. The library itself is not included: `libasound` is
loaded from the system when it is there.

The effects, the synthesizer and the generated drums are part of this repository.

## Notices

PortMidi: Copyright (c) 1999-2000 Ross Bencina and Phil Burk, (c) 2001-2009 Roger B.
Dannenberg. Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files (the "Software"), to deal in the Software
without restriction, including without limitation the rights to use, copy, modify, merge,
publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to
whom the Software is furnished to do so, subject to the following conditions: The above
copyright notice and this permission notice shall be included in all copies or substantial
portions of the Software. THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND,
EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS
FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT
HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT,
TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
DEALINGS IN THE SOFTWARE.

KISS FFT: Copyright (c) 2003-2010 Mark Borgerding. All rights reserved.

Redistribution and use in source and binary forms, with or without modification,
are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice,
this list of conditions and the following disclaimer.

2. Redistributions in binary form must reproduce the above copyright notice,
this list of conditions and the following disclaimer in the documentation
and/or other materials provided with the distribution.

3. Neither the name of the copyright holder nor the names of its contributors
may be used to endorse or promote products derived from this software without
specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE
USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
