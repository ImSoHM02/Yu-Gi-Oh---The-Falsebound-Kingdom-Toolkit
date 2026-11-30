/*
 * The Falsebound Kingdom Toolkit: "Test in game…" (MANUAL.md "Test in game"). The New arenas and Stages tabs put their place into the
 * Patch tab's list, write the whole list as a mod folder into a test folder of the user folder and start the game program the user chose
 * there, straight in the place: a stage on its map (through its "Try it with" mission), an arena in a battle. The program runs on its
 * own: the toolkit never waits for it and never stops it.
 *
 * Settings (fk_toolkit.ini): test_game_program (the program, chosen once with the native dialog, changed under Tools), test_game_own_saves
 * ("1": the program's own save folder instead of the test folder's).
 */
#ifndef TK_TESTGAME_H
#define TK_TESTGAME_H

#include <functional>
#include <string>
#include <vector>

#include "tk_tab.h"

namespace tk {

struct GameTest {
    std::string place;       /* "stage 27", "arena 20" (status lines) */
    std::string start_opt;   /* the program's start option ("--start-mission", "--start-battle") */
    std::string start_value; /* its value ("y01,map=1", "20,time=night"); empty: refused with `refusal` */
    std::string refusal;     /* why there is no start value ("the stage has no Try it with mission") */
    int errors = 0;          /* errors of the tab's Checks: refused while > 0 */
    std::function<bool(Context&)> add_to_patch; /* the tab's Add to patch (logs its own refusal) */
};

/* The toolbar's secondary button (draw it in the right cluster, before the primary slot). True when pressed. */
bool test_game_button(Context& ctx, const char* tooltip);

/* Runs the test (main thread; the mod folder is written by a job, the program started when it is done). */
void test_game_start(Context& ctx, const GameTest& t);

/* The Tools menu's entries: the program in use, "Choose the game program…", "Test with my own saves". */
void test_game_menu(Context& ctx);

/* The folders the test uses: <user dir>/test/mods (the mods folder the program gets: only this mod and the mods it requires) and
 * <user dir>/test/card (the save folder, unless test_game_own_saves). */
std::string test_game_mods_dir(Context& ctx);
std::string test_game_card_dir(Context& ctx);

} // namespace tk

#endif
