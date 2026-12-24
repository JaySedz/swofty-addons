// Written by tools/build_all.py: the released screens and their marker textures (2.1.1). The plugin looks
// for each marker to know which screen the launcher installed.
#pragma once

struct ScreenMarker {
    const char *id, *kind, *uri;
};
inline constexpr ScreenMarker kScreens[] = {
    {"ferrari", "grid", "eaid://ui_package/art/textures/rd_scr_ferr.tif"},
    {"classic", "classic", "eaid://ui_package/art/textures/rd_scr_clas.tif"},
    {"mclaren", "grid", "eaid://ui_package/art/textures/rd_scr_mcla.tif"},
    {"mercedes", "grid", "eaid://ui_package/art/textures/rd_scr_merc.tif"},
    {"red_bull", "grid", "eaid://ui_package/art/textures/rd_scr_red_.tif"},
    {"custom", "grid", "eaid://ui_package/art/textures/rd_scr_cust.tif"},
};
