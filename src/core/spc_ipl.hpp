#pragma once

/*
Source: https://raw.githubusercontent.com/monteslu/romdev/a2f77ddae57b6017f1dee8afaa6843181ec6defa/packages/romdevtools/scripts/spc700-ipl/romdev_iplrom.h

MIT License

Copyright (c) 2026 Luis Montes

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
*/

#include <cstdint>

namespace snes2dhd {
inline constexpr std::uint8_t SpcIpl[] = {
// romdev SPC700 boot ROM, $FFC0-$FFFF: generated from ipl.asm by build-ipl.mjs.
// Copyright (c) 2026 Luis Montes. MIT License. A clean-room reimplementation
// of the boot upload protocol; see spc_ipl.asm for the source and the protocol.
// Do not edit: change upstream ipl.asm and run upstream build-ipl.mjs.
  0xcd, 0xef, 0xbd, 0xe8, 0x00, 0xc6, 0x1d, 0xd0,
  0xfc, 0x8f, 0xaa, 0xf4, 0x8f, 0xbb, 0xf5, 0x78,
  0xcc, 0xf4, 0xd0, 0xfb, 0x2f, 0x03, 0x10, 0x12,
  0x9f, 0xba, 0xf6, 0xda, 0x00, 0xba, 0xf4, 0xc4,
  0xf4, 0xdd, 0xf0, 0x17, 0xfb, 0xf0, 0x7e, 0xf4,
  0xd0, 0xfc, 0x7e, 0xf4, 0xd0, 0xe8, 0xe4, 0xf5,
  0xcb, 0xf4, 0xd7, 0x00, 0xfc, 0xd0, 0xf3, 0xab,
  0x01, 0x2f, 0xef, 0x1f, 0x00, 0x00, 0xc0, 0xff,
};
static_assert(sizeof(SpcIpl) == 64);
}
