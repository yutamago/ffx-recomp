#pragma once
// The saves of a game's Steam version on this program's memory card, and the other way round (runtime/src/iop/steam_saves.cpp).
#include <string>
#include <vector>

namespace ps2::steam {

enum class Way { import, export_ };  // from Steam to the card; from the card to Steam

struct Options {
    std::string folder;         // where Steam's files are; empty: PS2_STEAM_FOLDER, else it is looked for
    std::vector<int> numbers;   // only these of Steam's files (import); empty: all of them
    bool newest = false;        // a save played on both sides since: the one saved last takes the other's place (else both are kept)
    bool dry = false;           // only say what would be done
};

struct Result {
    std::string error;    // empty: it worked, also when there was nothing to do
    bool no_folder = false;  // ... and that is what went wrong
    int added = 0, updated = 0, same = 0, kept_both = 0, older = 0, damaged = 0, full = 0;
    std::string folder;      // of Steam's files
    std::string backup;      // where what was there went, when something was written over
};

bool available();  // PS2_STEAM_SAVES names a list: the game has a Steam version
// Every folder of the Steam version's saves on this PC, the one saved in last first
std::vector<std::string> folders();
// Any thread, while the game runs or without one. What is done to each save goes to stderr, a line each
Result exchange(Way way, const Options &options);
// The program's command line for it: "--steam-import", "--steam-export" or "--steam-list" with --memcard <file> and [--steam-folder
// <folder>] [--steam-numbers 1,2,5] [--newest] [--dry-run]. False: the command line is about something else
bool command_line(int argc, char **argv, int &exit_code);

}
