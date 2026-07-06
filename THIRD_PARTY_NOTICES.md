# Third-party notices

## Geiss (github.com/geissomatik/geiss)

The `warp_feedback` effect's per-pixel turbulence (`src/gfx/Shaders.h`,
`valueNoise`/`turbulenceUv`) was designed after studying the real Geiss
Winamp plug-in / screensaver source, published by its original author under
the license below:

```
3-Clause BSD License

Copyright (c) 1998-2022 Ryan Geiss (@geissomatik)

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice,
   this list of conditions and the following disclaimer.

2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

3. Neither the name of the copyright holder nor the names of its
   contributors may be used to endorse or promote products derived from
   this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
POSSIBILITY OF SUCH DAMAGE.
```

No source code was copied verbatim -- the original is C++ with MSVC-style
x86 inline assembly targeting Win32/DirectDraw and isn't portable to our
GLES2/Linux stack. What was reused is the *algorithmic idea*: the original's
`Process_Map` (`proc_map.cpp`) resamples the previous frame through a
precomputed per-pixel offset map (regenerated in scrolling chunks over time
by `GenerateChunkOfNewMap`) instead of one uniform closed-form warp formula,
which is why it looks organic/"boiling" rather than a clean, rotationally
symmetric spiral. Our GLSL reimplementation gets the same qualitative effect
idiomatically for a live fragment shader: a 2-octave value-noise turbulence
term evaluated per-pixel and added to the existing polar warp displacement
(see `docs/presets.md` / `docs/architecture.md#gfx`), rather than a
CPU-side, chunk-scanned offset-map texture.

Geiss also implements several secondary overlay effects we don't have yet
(radial particle bursts/"Nuclide", scrolling grid flashes, "chaser" dots,
shade-bob blooms) layered on top of the warp -- a good source of further
inspiration for future presets/effects (docs/roadmap.md).
