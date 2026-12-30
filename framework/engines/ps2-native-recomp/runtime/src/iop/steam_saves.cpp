// The saves of a game's Steam version: finds their folder, reads and writes them. What becomes of each save is decided in steam_format.hpp,
// and the memory card is changed in sio2.cpp (edit_card), so both sides are always whole files: a file is written beside the old one and
// then takes its place, and what is written over was copied before (Steam's files to "<card>.steam-backups/<date>/", the card to its own
// backups folder). Steam's files are only ever written by an export.
#include "ps2/steam_saves.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <system_error>

#include "../live_build.hpp"
#include "ps2/os.hpp"
#include "ps2/system.hpp"
#include "sio2.hpp"
#include "steam_format.hpp"

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#endif

namespace ps2::steam {

namespace {

namespace fs = std::filesystem;
namespace saves = iop::saves;
namespace format = iop::saves::steam;

// The one entry of `dir` with that name, capitals or not (Windows does not tell them apart, and the game's two programs spell theirs
// differently: "SQUARE ENIX", "Square Enix")
fs::path child(const fs::path &dir, const std::string &name) {
    const auto lower = [](std::string s) { for (char &c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32); return s; };
    std::error_code error;
    if (fs::exists(dir / os::path(name), error)) return dir / os::path(name);
    for (fs::directory_iterator it(dir, error), end; !error && it != end; it.increment(error))
        if (lower(os::utf8(it->path().filename())) == lower(name)) return it->path();
    return {};
}
fs::path below(fs::path dir, const std::string &names) {  // "a/b/c", empty when one of them is not there
    for (std::size_t at = 0; at <= names.size() && !dir.empty();) {
        const std::size_t end = std::min(names.find('/', at), names.size());
        dir = child(dir, names.substr(at, end - at)), at = end + 1;
    }
    return dir;
}

std::time_t to_time(fs::file_time_type t) {  // (the clocks of files and of the system start at different times: by how long ago it was)
    const auto ago = std::chrono::duration_cast<std::chrono::milliseconds>(fs::file_time_type::clock::now() - t);
    return std::chrono::system_clock::to_time_t(std::chrono::round<std::chrono::seconds>(std::chrono::system_clock::now() - ago));
}
void set_time(const fs::path &file, std::time_t t) {
    if (t <= 946684800 || t > std::time(nullptr)) return;  // (before 2000 or yet to come: the console's clock was not set)
    const auto ago = std::chrono::system_clock::now() - std::chrono::system_clock::from_time_t(t);
    std::error_code error;
    fs::last_write_time(file, fs::file_time_type::clock::now() - std::chrono::duration_cast<fs::file_time_type::duration>(ago), error);
}

std::vector<format::File> read_folder(const format::Rules &r, const fs::path &dir) {
    std::vector<format::File> out;
    for (int n = 0; n <= r.last; ++n) {
        const fs::path file = dir / format::steam_name(r, n);
        std::error_code error;
        const fs::file_status status = fs::status(file, error);
        if (status.type() == fs::file_type::not_found) continue;
        format::File f;
        f.number = n;
        const std::uintmax_t size = fs::is_regular_file(status) ? fs::file_size(file, error) : 0;
        if (size != r.size) {
            f.wrong = "it has " + std::to_string(error ? 0 : size) + " bytes, a save has " + std::to_string(r.size);
        } else {
            f.data.resize(r.size);
            std::ifstream in(file, std::ios::binary);
            in.read(reinterpret_cast<char *>(f.data.data()), static_cast<std::streamsize>(r.size));
            f.wrong = in.gcount() == static_cast<std::streamsize>(r.size) ? format::wrong_with(r, f.data, true) : "it cannot be read";
            f.changed = to_time(fs::last_write_time(file, error));
        }
        out.push_back(std::move(f));
    }
    return out;
}

// The folder itself, or one above it that the player chose
fs::path folder_in(const format::Rules &r, const fs::path &chosen) {
    std::string rest = r.home;
    if (const fs::path all = below(chosen, rest); !all.empty()) return all;
    for (std::size_t at; (at = rest.find('/')) != std::string::npos;) {
        rest = rest.substr(at + 1);
        if (const fs::path found = below(chosen, rest); !found.empty()) return found;
    }
    std::error_code error;
    return fs::is_directory(chosen, error) ? chosen : fs::path{};
}

std::vector<fs::path> documents(const format::Rules &r) {
    std::vector<fs::path> out, steam;
    std::string home = os::env("HOME");
#ifdef _WIN32
    wchar_t path[MAX_PATH] = {};
    if (SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, SHGFP_TYPE_CURRENT, path) == S_OK) out.emplace_back(path);  // as the game asks for it
    // this program under Wine or Proton: the game has a Windows of its own, in the Linux folders (Wine has them all on the drive Z:)
    if (home.empty() || home[0] != '/') return out;
    home = "Z:" + home;
#endif
    if (home.empty()) return out;
    std::error_code error;
    for (const char *place : {".local/share/Steam", ".steam/steam", ".steam/root", ".steam/debian-installation", ".var/app/com.valvesoftware.Steam/.local/share/Steam", ".var/app/com.valvesoftware.Steam/data/Steam",
                              "snap/steam/common/.local/share/Steam"})
        if (const fs::path p = os::path(home) / place; fs::is_directory(p, error)) steam.push_back(p);
    // Steam's other libraries: the lines  "path"  "<folder>"  of its list
    for (std::size_t i = 0, n = steam.size(); i < n; ++i) {
        std::ifstream in(steam[i] / "steamapps/libraryfolders.vdf");
        for (std::string line; std::getline(in, line);) {
            std::vector<std::string> words;
            for (std::size_t at = 0; (at = line.find('"', at)) != std::string::npos;) {
                std::string word;
                for (++at; at < line.size() && line[at] != '"'; ++at) word += line[at] == '\\' && at + 1 < line.size() ? line[++at] : line[at];
                words.push_back(word), at += at < line.size();
            }
            if (words.size() == 2 && words[0] == "path") {
#ifdef _WIN32
                if (words[1][0] == '/') words[1] = "Z:" + words[1];
#endif
                steam.push_back(os::path(words[1]));
            }
        }
    }
    for (const fs::path &s : steam)
        for (const char *name : {"Documents", "My Documents"})
            if (const fs::path p = s / "steamapps/compatdata" / r.app / "pfx/drive_c/users/steamuser" / name; fs::is_directory(p, error)) out.push_back(p);
    return out;
}

// The two lists: from the variables, else beside the program (assets/saves of the game's folder), for a command line of the player's own
std::string lists(format::Rules &r) {
    if (os::env("PS2_STEAM_SAVES").empty()) {
        std::error_code error;
        fs::path dir = live::exe_directory();
        for (int i = 0; i < 8 && !dir.empty(); ++i, dir = dir.parent_path()) {
            const fs::path at = dir / "assets/saves";
            if (!fs::exists(at / "steam.txt", error)) continue;
            os::set_env("PS2_STEAM_SAVES", os::utf8(at / "steam.txt"));
            if (os::env("PS2_SAVE_NAMES").empty()) os::set_env("PS2_SAVE_NAMES", os::utf8(at / "saves.txt"));
            break;
        }
    }
    const std::string file = os::env("PS2_STEAM_SAVES");
    if (file.empty()) return "this game has no list for it (PS2_STEAM_SAVES)";
    const std::string wrong = format::read_rules(file, r);
    return wrong.empty() ? wrong : "the list " + file + ": " + wrong;
}

std::vector<fs::path> found(const format::Rules &r) {
    std::vector<std::pair<std::time_t, fs::path>> all;
    std::error_code error;
    for (const fs::path &d : documents(r)) {
        const fs::path dir = below(d, r.home);
        if (dir.empty() || !fs::is_directory(dir, error)) continue;
        if (std::any_of(all.begin(), all.end(), [&](const auto &a) { return fs::equivalent(a.second, dir, error); })) continue;
        std::time_t newest = 0;
        for (const format::File &f : read_folder(r, dir)) newest = std::max(newest, f.changed);
        all.emplace_back(newest, dir);
    }
    std::stable_sort(all.begin(), all.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
    std::vector<fs::path> out;
    for (auto &a : all) out.push_back(std::move(a.second));
    return out;
}

std::string find_folder(const format::Rules &r, const std::string &given, fs::path &out, Result &result) {
    const std::string chosen = given.empty() ? os::env("PS2_STEAM_FOLDER") : given;
    if (!chosen.empty()) {
        out = folder_in(r, os::path(chosen));
        if (out.empty()) return result.no_folder = true, "there is no folder " + chosen;
        return {};
    }
    const std::vector<fs::path> all = found(r);
    if (all.empty()) return result.no_folder = true, "the Steam version's saves were not found on this PC (start it once, or say where they are)";
    out = all.front();
    if (all.size() > 1) std::fprintf(stderr, "[steam] %zu folders of saves on this PC; the one saved in last is used\n", all.size());
    return {};
}

std::string stamp() {
    const std::time_t t = std::time(nullptr);
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &t);
#else
    localtime_r(&t, &local);
#endif
    char text[32];
    std::strftime(text, sizeof text, "%Y-%m-%d_%H-%M-%S", &local);
    return text;
}

// Copies the files that are about to be written over; false: then nothing is written
bool back_up(const format::Rules &r, const fs::path &dir, const std::vector<format::File> &writes, Result &result, std::string &why) {
    const fs::path card = os::path(g_options.memcard_path);
    fs::path folder = card.parent_path() / card.stem();
    folder += ".steam-backups";
    folder /= stamp();
    std::error_code error;
    const fs::path first = folder;
    for (int n = 2; fs::exists(folder, error) && n < 100; ++n) folder = first, folder += "_" + std::to_string(n);
    for (const format::File &w : writes) {
        const std::string name = format::steam_name(r, w.number);
        const fs::path file = dir / name;
        if (!fs::exists(file, error)) continue;
        fs::create_directories(folder, error);
        if (!fs::copy_file(file, folder / name, error)) return why = "no backup of " + name + " could be made in " + os::utf8(folder), false;
        const fs::file_time_type changed = fs::last_write_time(file, error);
        if (!error) fs::last_write_time(folder / name, changed, error);
        result.backup = os::utf8(folder);
    }
    return true;
}

}

bool available() { return !os::env("PS2_STEAM_SAVES").empty(); }

std::vector<std::string> folders() {
    format::Rules r;
    std::vector<std::string> out;
    if (lists(r).empty())
        for (const fs::path &p : found(r)) out.push_back(os::utf8(p));
    return out;
}

Result exchange(Way way, const Options &options) {
    Result result;
    format::Rules r;
    fs::path dir;
    if (result.error = lists(r); !result.error.empty()) return result;
    if (result.error = find_folder(r, options.folder, dir, result); !result.error.empty()) return result;
    result.folder = os::utf8(dir);
    std::fprintf(stderr, "[steam] %s %s\n", way == Way::import ? "saves from" : "saves to", result.folder.c_str());
    std::vector<format::File> files = read_folder(r, dir);
    format::Report report;
    const auto edit = [&](saves::Bytes &card, std::string &why) {
        const saves::Names &names = saves::all();
        if (names.names.empty()) return why = "the list of the game's saves (PS2_SAVE_NAMES) is missing", false;
        saves::CardFiles c;
        if (!c.open_card(card.data(), card.size())) {
            // a new card: the game would format it when it first saves. One with something else on it is left alone
            if (std::any_of(card.begin(), card.end(), [](std::uint8_t v) { return v != 0xFF; })) return why = "the memory card is not formatted", false;
            if (way == Way::export_) return why = "the memory card is empty", false;
            saves::CardFiles::format(card, format::date_of(std::time(nullptr)));
        }
        if (way == Way::import) {
            if (!options.numbers.empty()) std::erase_if(files, [&](const format::File &f) { return std::find(options.numbers.begin(), options.numbers.end(), f.number) == options.numbers.end(); });
            if (!format::import(r, names, card, files, options.newest, report)) return why = "the memory card could not be changed", false;
            return report.moved() > 0 && !options.dry;
        }
        const saves::Bytes before = card;
        std::vector<format::File> writes;
        if (!format::export_(r, names, card, files, options.newest, writes, report)) return why = "the memory card could not be changed", false;
        if (options.dry) return false;
        if (!back_up(r, dir, writes, result, why)) return false;
        for (const format::File &w : writes) {
            const std::string file = os::utf8(dir / format::steam_name(r, w.number));
            if (!os::replace_file(file, w.data.data(), w.data.size(), &why)) return false;
            set_time(os::path(file), w.changed);  // (the Steam version lists its saves by it, the newest first)
        }
        return card != before;
    };
    result.error = iop::sio2::edit_card(edit);
    for (const std::string &line : report.lines) std::fprintf(stderr, "[steam] %s\n", line.c_str());
    result.added = report.added, result.updated = report.updated, result.same = report.same, result.kept_both = report.kept_both;
    result.older = report.older, result.damaged = report.damaged, result.full = report.full;
    if (!result.error.empty()) std::fprintf(stderr, "[steam] the %s failed: %s\n", way == Way::import ? "import" : "export", result.error.c_str());
    if (!result.backup.empty()) std::fprintf(stderr, "[steam] what was written over is in %s\n", result.backup.c_str());
    return result;
}

bool command_line(int argc, char **argv, int &exit_code) {
    int what = 0;  // 1 import, 2 export, 3 list
    Options o;
    bool good = true;
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        const auto value = [&]() -> std::string { return i + 1 < argc ? argv[++i] : (good = false, std::string()); };
        if (a == "--steam-import") what = 1;
        else if (a == "--steam-export") what = 2;
        else if (a == "--steam-list") what = 3;
        else if (!what) return false;  // (it is the first one)
        else if (a == "--memcard") g_options.memcard_path = value();
        else if (a == "--steam-folder") o.folder = value();
        else if (a == "--newest") o.newest = true;
        else if (a == "--dry-run") o.dry = true;
        else if (a == "--steam-numbers") {
            const std::string numbers = value();
            for (std::size_t at = 0; at < numbers.size(); at = std::min(numbers.find(',', at), numbers.size() - 1) + 1) o.numbers.push_back(std::atoi(numbers.c_str() + at));
        } else good = false;
    }
    if (!what) return false;
    exit_code = 1;
    if (!good || (what != 3 && g_options.memcard_path.empty())) {
        std::fprintf(stderr, "usage: ps2run --steam-import|--steam-export --memcard <file> [--steam-folder <folder>] [--steam-numbers 1,2,5] [--newest] [--dry-run]\n"
                             "       ps2run --steam-list [--steam-folder <folder>]\n");
        return true;
    }
    if (what == 3) {
        format::Rules r;
        std::vector<fs::path> all;
        Result result;
        std::string why = lists(r);
        if (why.empty() && !o.folder.empty()) {
            all.emplace_back();
            why = find_folder(r, o.folder, all.back(), result);
        } else if (why.empty()) {
            all = found(r);
            if (all.empty()) why = "the Steam version's saves were not found on this PC";
        }
        if (!why.empty()) return std::fprintf(stderr, "[steam] %s\n", why.c_str()), true;
        for (const fs::path &p : all) {
            std::printf("%s\n", os::utf8(p).c_str());
            for (const format::File &f : read_folder(r, p)) {
                const std::uint32_t t = f.wrong.empty() ? format::time_played(r, f.data) : 0;
                if (f.wrong.empty()) std::printf("  %s  played %u:%02u:%02u%s\n", format::steam_name(r, f.number).c_str(), t / 3600, t / 60 % 60, t % 60, f.number == r.automatic ? "  (the game's own)" : "");
                else std::printf("  %s  %s\n", format::steam_name(r, f.number).c_str(), f.wrong.c_str());
            }
        }
        return exit_code = 0, true;
    }
    const Result result = exchange(what == 1 ? Way::import : Way::export_, o);
    // one line for a program that started this one (the launcher), in numbers: it has the words in its own languages
    std::printf("steam %s added %d updated %d same %d kept_both %d older %d damaged %d full %d no_folder %d\n", result.error.empty() ? "done" : "failed", result.added, result.updated, result.same,
                result.kept_both, result.older, result.damaged, result.full, result.no_folder);
    if (!result.error.empty()) std::printf("error %s\n", result.error.c_str());
    std::fflush(stdout);
    exit_code = result.error.empty() ? 0 : 1;
    return true;
}

}
