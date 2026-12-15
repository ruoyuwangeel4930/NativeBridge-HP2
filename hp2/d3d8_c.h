/*
 * d3d8_c.h - DXVK's Direct3D 8 header, usable from C.
 *
 * DXVK uses it from C++ and leaves THIS_ empty, so the C vtables it declares
 * have no `this`. The interfaces are plain COM either way.
 */
#ifndef HP2_D3D8_C_H
#define HP2_D3D8_C_H
#include <objbase.h>
#include <windows.h>
#undef THIS_
#undef THIS
#define THIS_ INTERFACE *This,
#define THIS  INTERFACE *This
#include <d3d8.h>
#endif
