# Third-party notices

LangSwitch.exe statically links the following third-party code. No other
third-party code, font or icon is distributed.

## CUI

- Source: https://github.com/yappologistic/CUI
- Version: v1.5.0, commit `f9597a30d3bba4f7ef3e0f918e31c28bdcd4d2a3` (pinned and verified at configure time)
- Parts linked: the core library and the software renderer (built with `CUI_WITH_APP=OFF`,
  `CUI_DEFAULT_FONTS=OFF`, `CUI_STB_IMAGE=OFF`, text shaping off). CUI's embedded fonts
  (Inter, Geist), Lucide icons and Unicode data tables are **not** compiled in.
- Modification: one line in `src/render/cui_render_sw.c` so the software renderer keeps the
  clear color's alpha (see `third_party/patches/cui-sw-clear-alpha.patch`).
- License: MIT

```
MIT License

Copyright (c) 2026 The CUI authors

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

## stb_truetype, stb_rect_pack, stb_image_write (Sean Barrett)

Included inside CUI (`third_party/`), used for font rasterization and glyph packing.
Public domain (Unlicense) or MIT, at the user's choice:

```
This software is available under 2 licenses -- choose whichever you prefer.
ALTERNATIVE A - MIT License
Copyright (c) 2017 Sean Barrett
Permission is hereby granted, free of charge, to any person obtaining a copy of
this software and associated documentation files (the "Software"), to deal in
the Software without restriction, including without limitation the rights to
use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies
of the Software, and to permit persons to whom the Software is furnished to do
so, subject to the following conditions:
The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.
THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
ALTERNATIVE B - Public Domain (www.unlicense.org)
This is free and unencumbered software released into the public domain.
Anyone is free to copy, modify, publish, use, compile, sell, or distribute this
software, either in source code form or as a compiled binary, for any purpose,
commercial or non-commercial, and by any means.
```

## Fonts and icons

- **Segoe UI** is not distributed. LangSwitch loads it at run time from the Windows fonts
  folder (`%WINDIR%\Fonts\seguisb.ttf`) under the user's Windows license.
- The application icon (`resources/langswitch.ico`) was drawn for this project and is covered
  by the LangSwitch MIT license.
