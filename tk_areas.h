/*
 * The Falsebound Kingdom Toolkit: areas. The start screen asks what the user wants to work on, and the window then shows only that
 * area's tabs (and Patch, the output, in every area); "All tools" shows every tab. This one table says which tabs and which Text & Data
 * groups belong to each area, so the grouping is visible in one place. A tab id that is not listed (a new tab) shows only in All tools.
 */
#ifndef TK_AREAS_H
#define TK_AREAS_H

namespace tk {

enum class Area { Monsters, Maps, Story, Explore, All };
constexpr int kAreaCount = 5;

const char* area_id(Area a);    /* "monsters", "maps", "story", "explore", "all" (settings, --area, test actions) */
const char* area_title(Area a); /* "Monsters", "Battles & maps", ... */
const char* area_blurb(Area a); /* one line naming its tabs (the start screen) */
/* false for an unknown id (callers fall back to All and log it) */
bool area_from_id(const char* s, Area* out);

bool area_has_tab(Area a, const char* tab_id);
/* Text & Data's table groups ("Monsters and marshals", "Arenas", "Stages", "Missions", "Text") */
bool area_has_data_category(Area a, const char* category);
/* `current` when it has the tab, else the first of Monsters, Maps, Story, Explore that has it, else All */
Area area_for_tab(const char* tab_id, Area current);

} // namespace tk

#endif
