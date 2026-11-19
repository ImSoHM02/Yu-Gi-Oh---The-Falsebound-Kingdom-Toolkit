/* The Falsebound Kingdom Toolkit: areas (tk_areas.h). */
#include "tk_areas.h"

#include <cstring>
#include <initializer_list>

namespace tk {

namespace {

struct AreaDef {
    Area area;
    const char* id;
    const char* title;
    const char* blurb;
    const char* tabs[6];       /* tab ids, null-terminated; unused for All */
    const char* categories[4]; /* Text & Data groups, null-terminated; unused for All */
};

const AreaDef k_areas[kAreaCount] = {
    { Area::Monsters, "monsters", "Monsters", "New monsters, Import, Effect skins, Text & Data",
      { "monsters", "import", "skins", "data", "patch", nullptr }, { "Monsters and marshals", nullptr } },
    { Area::Maps, "maps", "Battles & maps", "New arenas, Stages, Text & Data",
      { "arenas", "stages", "data", "patch", nullptr }, { "Arenas", "Stages", nullptr } },
    { Area::Story, "story", "Story", "Scripts, Cut-scenes, Text & Data",
      { "scripts", "events", "data", "patch", nullptr }, { "Missions", "Text", nullptr } },
    { Area::Explore, "explore", "Explore the game", "Model Viewer, Scene",
      { "viewer", "scene", "patch", nullptr }, { nullptr } },
    { Area::All, "all", "All tools", "Every tab", { nullptr }, { nullptr } },
};

const AreaDef& def(Area a)
{
    int i = (int)a;
    return k_areas[i >= 0 && i < kAreaCount ? i : kAreaCount - 1];
}

bool listed(const char* const* list, const char* s)
{
    for (; *list != nullptr; list++) {
        if (std::strcmp(*list, s) == 0) {
            return true;
        }
    }
    return false;
}

} // namespace

const char* area_id(Area a) { return def(a).id; }
const char* area_title(Area a) { return def(a).title; }
const char* area_blurb(Area a) { return def(a).blurb; }

bool area_from_id(const char* s, Area* out)
{
    for (const AreaDef& d : k_areas) {
        if (s != nullptr && std::strcmp(d.id, s) == 0) {
            *out = d.area;
            return true;
        }
    }
    return false;
}

bool area_has_tab(Area a, const char* tab_id)
{
    return a == Area::All || (tab_id != nullptr && listed(def(a).tabs, tab_id));
}

bool area_has_data_category(Area a, const char* category)
{
    return a == Area::All || (category != nullptr && listed(def(a).categories, category));
}

Area area_for_tab(const char* tab_id, Area current)
{
    if (area_has_tab(current, tab_id)) {
        return current;
    }
    for (Area a : { Area::Monsters, Area::Maps, Area::Story, Area::Explore }) {
        if (area_has_tab(a, tab_id)) {
            return a;
        }
    }
    return Area::All;
}

} // namespace tk
