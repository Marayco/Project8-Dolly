# Third-party notices

Project 8 Dolly itself is under the MIT licence in `LICENSE`. What follows is by others.

## Parts of the source that follow other work

### Xbox 360 texture addresses (`src/ui/art.cpp`) and the register layout (`src/plugin/ppc.h`)

The address arithmetic follows [Xenia](https://github.com/xenia-project/xenia) and [ReXGlue](https://github.com/rexglue/rexglue-sdk), which is built on it. The order and names of the registers are those of ReXGlue's `PPCContext`, which names XenonRecomp and UnleashedRecomp as its base. BSD 3-Clause.

```text
Copyright (c) 2015, Ben Vanik.
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:
    * Redistributions of source code must retain the above copyright
      notice, this list of conditions and the following disclaimer.
    * Redistributions in binary form must reproduce the above copyright
      notice, this list of conditions and the following disclaimer in the
      documentation and/or other materials provided with the distribution.
    * Neither the name of the project nor the
      names of its contributors may be used to endorse or promote products
      derived from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL BEN VANIK BE LIABLE FOR ANY
DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

----

Copyright (c) 2026, Tom Clay <tomc@tctechstuff.com>

Portions of this software are derived from the Xenia project:
Copyright (c) 2022, Ben Vanik and Xenia project contributors
https://xenia.jp

All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this
   list of conditions and the following disclaimer.

2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

3. Neither the name of the copyright holder nor the names of its
   contributors may be used to endorse or promote products derived from
   this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE
FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

### Unpacking (`src/core/inflate.cpp`)

Follows puff.c 2.3 from [zlib](https://github.com/madler/zlib/tree/master/contrib/puff). Rewritten and shortened: it is not the original.

```text
puff.h
  Copyright (C) 2002-2013 Mark Adler, all rights reserved
  version 2.3, 21 Jan 2013

  This software is provided 'as-is', without any express or implied
  warranty.  In no event will the author be held liable for any damages
  arising from the use of this software.

  Permission is granted to anyone to use this software for any purpose,
  including commercial applications, and to alter it and redistribute it
  freely, subject to the following restrictions:

  1. The origin of this software must not be misrepresented; you must not
     claim that you wrote the original software. If you use this software
     in a product, an acknowledgment in the product documentation would be
     appreciated but is not required.
  2. Altered source versions must be plainly marked as such, and must not be
     misrepresented as being the original software.
  3. This notice may not be removed or altered from any source distribution.

  Mark Adler    madler@alumni.caltech.edu
```

### Film grain (`src/shaders/grade.frag`)

Follows [Hash without Sine](https://www.shadertoy.com/view/4djSRW). MIT licence, text at the end.

```text
Copyright (c)2014 David Hoskins.
```

### Sharpening (`src/shaders/grade.frag`)

Follows [AMD FidelityFX CAS](https://github.com/GPUOpen-Effects/FidelityFX-CAS). MIT licence, text at the end.

```text
Copyright (c) 2017-2019 Advanced Micro Devices, Inc. All rights reserved.
Copyright (c) 2020 Advanced Micro Devices, Inc. All rights reserved.
```

### Formulas

The turn for every pixel in `src/shaders/shade.frag` and `src/shaders/rays.frag` (interleaved gradient noise, 2014) and the curve for light that comes back from coloured things in `src/shaders/world.frag` (Practical Realtime Strategies for Accurate Indirect Occlusion, 2016) are by Jorge Jimenez and, for the second, his co-authors. Smoothing the steps along edges in `src/shaders/smooth.frag` follows the idea of FXAA by Timothy Lottes (2009); the code is new. The samples in `src/shaders/lens.frag` lie on the sunflower spiral by Helmut Vogel (1979). Gathering a blur that depends on depth in a single pass is described by [Dennis Gustafsson](https://blog.voxagon.se/2018/05/04/bokeh-depth-of-field-in-single-pass.html) (2018); the code is new.

## Libraries

### Dear ImGui 1.93.1

<https://github.com/ocornut/imgui>, in `third_party/imgui`. MIT licence, text at the end.

```text
Copyright (c) 2014-2026 Omar Cornut
```

### stb_rect_pack, stb_textedit, stb_truetype

<https://github.com/nothings/stb>, as they come with Dear ImGui. MIT licence or public domain; used here under the MIT licence, text at the end.

```text
Copyright (c) 2017 Sean Barrett
```

### ProggyClean and ProggyForever

The fonts inside Dear ImGui, used when neither the game's font nor one from Windows can be read. <https://github.com/bluescan/proggyfonts>, <https://github.com/ocornut/proggyforever>. MIT licence, text at the end.

```text
Copyright (c) 2004, 2005 Tristan Grimmer
Copyright (c) 2026 Disco Hello
Copyright (c) 2019, 2023 Tristan Grimmer
```

### KinHook

<https://github.com/Marayco/KinHook>, in `third_party/KinHook`. MIT licence, text at the end.

```text
Copyright (c) 2026 Marayco
```

### Zydis and Zycore

<https://github.com/zyantific/zydis>, <https://github.com/zyantific/zycore-c>, inside KinHook. MIT licence, text at the end.

```text
Copyright (c) 2014-2024 Florian Bernd
Copyright (c) 2014-2024 Joel Höner
Copyright (c) 2018-2024 Florian Bernd
Copyright (c) 2018-2024 Joel Höner
```

### Vulkan headers

<https://github.com/KhronosGroup/Vulkan-Headers>, in `third_party/vulkan`. Apache 2.0 or MIT; used here under the MIT licence, text at the end.

```text
Copyright 2014-2026 The Khronos Group Inc.
Copyright (c) 2015-2023 The Khronos Group Inc.
```

## MIT licence

The text that goes with every copyright line above that says so.

```text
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
