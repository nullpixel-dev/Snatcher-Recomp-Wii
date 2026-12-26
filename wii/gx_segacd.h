// SPDX-License-Identifier: GPL-3.0-only
// The Wii's GX drawing Snatcher's picture (wii/gx_segacd.cpp)
#pragma once

#include "../machine/segacd_scene.h"

bool GxSegaCdInit();
// From SegaCd::shown: the scene made, before the game's work in the blank. The GPU must be done with the one before
void GxSegaCdMake(spelunk::SegaCd &m);
// That scene drawn at the EFB's top left (RGBA6_Z24, cleared: alpha 0, depth far) and copied to texbuf (width x 224 RGB565)
void GxSegaCdRender(void *texbuf, int width);
const spelunk::SegaCdScene &GxSegaCdScene();
