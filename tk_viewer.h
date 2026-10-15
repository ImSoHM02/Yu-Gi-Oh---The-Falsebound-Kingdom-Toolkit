/*
 * The Falsebound Kingdom Toolkit: what other tabs may ask of the Model Viewer tab (tk_tab_viewer.cpp).
 */
#ifndef TK_VIEWER_H
#define TK_VIEWER_H

#include "tk_tab.h"

namespace tk {

/* Shows catalogue entry `index` in the Model Viewer (reloads it, so a changed override shows) and makes the viewer the current tab. */
void viewer_show_entry(Context& ctx, int index);

/* Writes a file name stem for an entry: monster_042, scene_07, battle06_03, local12_00. */
void entry_base(const MvEntry& e, char* base, size_t n);

} // namespace tk

#endif
