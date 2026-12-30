#pragma once
// The saves of a game's Steam version, and the same saves on this program's memory card: what is in both, how one becomes the other, and
// which one goes where. No files and no folders here (steam_saves.cpp has those), so tests can try all of it with saves they make up.
//
// The Steam version of Final Fantasy X writes the PlayStation 2 save (a header of 0x40 bytes, the game's state, a check), filled up with
// zeros. So a save goes over by its bytes. The list (PS2_STEAM_SAVES, games/<game>/assets/saves/steam.txt, one thing a line, # for a note)
// says where the few things are that the two do not do the same way:
//   app      359870                 the game's number in Steam (Linux: where its Documents folder is)
//   home     SQUARE ENIX/...        its folder of saves, below Documents
//   file     ffx_###                the name of a save, ### its number
//   slots    0 199                  the number of the save the game makes by itself, and the last number
//   size     0x6900                 how long a file is there
//   save     0x64F8                 and how long on the card: what is after it is the Steam version's alone
//   check    0x40 0x64B8 0x1A       the check: from where, how much (its own place is the last 4 of these), and where it stands once more
//   slot     4 1                    the byte with the slot's number on the card, and what it always is in Steam's files
//   time     0x10                   the time played, in seconds
//   language 0x0C                   the language of the game that wrote it (the PlayStation 2 one leaves it 0)
//   names    0x638C 18 20           the characters' names: from where, how many, how long each. The last two bytes of each are the Steam
//                                   version's: the language of its letters, and 1 while it is the game's own name (it then writes that
//                                   name over it, in the language in use, on every load)
//   letters  9 10                   languages with their letters somewhere else in the font than language 1 has them
//   played   0xE8 0x0000FFFF        4 bytes only the Steam version uses, about the moment of the save, and what they are when there is
//                                   nothing to say: a save the player went on from on the card gets that
//   maps     0xFA 393               the map a load goes to (2 bytes), and how many maps the card's game knows: a save somewhere else stays out
//   disc     BESCES-50490 1         a disc and its language in Steam's numbers: a save goes on the card under the name of its language's disc
//   link     steam.dat              a small file in the save's folder on the card: which of Steam's files it is, and what that had that
//                                   the card's save has no place for
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "card_files.hpp"

namespace ps2::iop::saves::steam {

struct Rules {
    std::string app, home, link;
    Pattern file;
    int automatic = 0, last = 0;
    std::uint32_t size = 0, save = 0, start = 0, length = 0, again = 0, slot = 0, slot_is = 0, time = 0, language = 0, names = 0, name_count = 0, name_size = 0, played = 0, played_none = 0, map = 0, maps = 0;
    std::vector<int> letters;
    struct Disc {
        std::string name;
        int language;
    };
    std::vector<Disc> discs;
};

// Returns what is wrong with the list, empty when it is good
inline std::string read_rules(const std::string &file, Rules &r) {
    r = {};
    std::ifstream in(os::path(file));
    if (!in) return "it cannot be read";
    for (std::string line; std::getline(in, line);) {
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
        std::istringstream words(line);
        std::string what, word;
        if (!(words >> what) || what[0] == '#') continue;
        const auto number = [&](auto &out) { return static_cast<bool>(words >> word) && (out = static_cast<std::remove_reference_t<decltype(out)>>(std::strtoul(word.c_str(), nullptr, 0)), true); };
        bool good = true;
        if (what == "app") good = static_cast<bool>(words >> r.app);
        else if (what == "link") good = words >> r.link && r.link.size() < kName;
        else if (what == "home") std::getline(words >> std::ws, r.home), good = !r.home.empty();
        else if (what == "file") {
            good = static_cast<bool>(words >> word);
            const std::size_t at = word.find("###");
            good = good && at != std::string::npos && word.size() < kName;
            if (good) r.file = {}, std::memcpy(r.file.text, word.data(), word.size()), r.file.at = at;
        } else if (what == "slots") good = number(r.automatic) && number(r.last) && r.last < 1000 && r.last > 0;
        else if (what == "size") good = number(r.size) && r.size <= 0x100000;
        else if (what == "save") good = number(r.save);
        else if (what == "check") good = number(r.start) && number(r.length) && number(r.again);
        else if (what == "slot") good = number(r.slot) && number(r.slot_is);
        else if (what == "time") good = number(r.time);
        else if (what == "language") good = number(r.language);
        else if (what == "names") good = number(r.names) && number(r.name_count) && number(r.name_size) && r.name_size > 2 && r.name_size <= 64 && r.name_count <= 64;
        else if (what == "played") good = number(r.played) && number(r.played_none);
        else if (what == "maps") good = number(r.map) && number(r.maps);
        else if (what == "letters") for (int n; words >> n;) r.letters.push_back(n);
        else if (what == "disc") {
            Rules::Disc d;
            good = words >> d.name >> d.language && d.name.size() <= 12;
            r.discs.push_back(d);
        } else return "the line \"" + what + "\" is not known";
        if (!good) return "the line \"" + what + "\" is not right";
    }
    if (!r.file.text[0] || r.home.empty() || r.link.empty() || r.discs.empty()) return "it has no \"file\", \"home\", \"link\" or \"disc\"";
    const std::uint32_t end = r.start + r.length;
    if (r.save > r.size || r.length < 8 || end > r.save || r.again + 2 > r.start || r.slot >= r.start || r.language >= r.start || r.time + 4 > r.start || r.names < r.start ||
        r.names + r.name_count * r.name_size > end - 4 || r.played < r.start || r.played + 4 > end - 4 || r.map + 2 > end)
        return "its numbers do not fit together";
    return {};
}

inline std::uint32_t crc_of(const Rules &r, const Bytes &b) {  // (its own place counts as 0)
    std::uint32_t crc = 0xFFFF;
    for (std::uint32_t i = r.start; i < r.start + r.length; ++i) crc = crc_step(crc, i + 4 < r.start + r.length ? b[i] : 0);
    return crc ^ 0xFFFFu;
}
inline std::uint32_t crc_in(const Rules &r, const Bytes &b) { return u32(b.data() + r.start + r.length - 4); }
inline void put_crc(const Rules &r, Bytes &b) {
    const std::uint32_t crc = crc_of(r, b);
    for (int i = 0; i < 4; ++i) b[r.start + r.length - 4 + static_cast<std::uint32_t>(i)] = static_cast<std::uint8_t>(crc >> i * 8);
    b[r.again] = static_cast<std::uint8_t>(crc), b[r.again + 1] = static_cast<std::uint8_t>(crc >> 8);
}
inline std::uint32_t time_played(const Rules &r, const Bytes &b) { return u32(b.data() + r.time); }

// What is wrong with a save, empty when nothing is. from_steam: a file of the Steam version, else one of the card
inline std::string wrong_with(const Rules &r, const Bytes &b, bool from_steam) {
    if (from_steam ? b.size() != r.size : b.size() < r.save)
        return "it has " + std::to_string(b.size()) + " bytes, a save has " + std::to_string(from_steam ? r.size : r.save);
    if (crc_of(r, b) != crc_in(r, b) || static_cast<std::uint32_t>(b[r.again] | b[r.again + 1] << 8) != crc_in(r, b)) return "it is damaged (its check does not fit)";
    return {};
}

// The letters of language 1 in the font of the languages of the line "letters", and back
inline std::uint8_t letter(std::uint8_t c, bool to_language_1) {
    static constexpr std::uint8_t kPairs[3][2] = {{0x3C, 0x3E}, {0x6A, 0x52}, {0x6C, 0x53}};
    if (to_language_1) {
        if (c >= 0x5A && c < 0x74) return static_cast<std::uint8_t>(c - 10);
        if (c >= 0x74 && c < 0x8E) return static_cast<std::uint8_t>(c - 4);
        for (const auto &p : kPairs) if (c == p[1]) return p[0];
    } else {
        if (c >= 0x50 && c < 0x6A) return static_cast<std::uint8_t>(c + 10);
        if (c >= 0x70 && c < 0x8A) return static_cast<std::uint8_t>(c + 4);
        for (const auto &p : kPairs) if (c == p[0]) return p[1];
    }
    return c;
}
inline void turn_letters(std::uint8_t *text, std::size_t size, bool to_language_1) {
    for (std::size_t i = 0; i < size && text[i]; ++i) text[i] = letter(text[i], to_language_1);
}
inline bool has_letters(const Rules &r, int language) { return std::find(r.letters.begin(), r.letters.end(), language) != r.letters.end(); }

// The small file beside a save on the card
struct Link {
    static constexpr std::uint32_t kNoFile = 0xFFFF;
    std::uint32_t number = kNoFile;             // which file of the Steam version this save is (kNoFile: none any more)
    std::uint32_t steam_crc = 0, card_crc = 0;  // the check of each when they were last the same save
    Bytes header, names, played, tail;          // as Steam's file had them; the tail (all of it after the save) empty when it is all zeros

    Bytes bytes() const {
        Bytes out{'S', 'T', 'E', 'A', 'M', 'S', 'V', '1'};
        const auto put = [&](std::uint32_t v) { for (int i = 0; i < 4; ++i) out.push_back(static_cast<std::uint8_t>(v >> i * 8)); };
        put(number), put(steam_crc), put(card_crc);
        for (const Bytes *b : {&header, &names, &played, &tail}) put(static_cast<std::uint32_t>(b->size())), out.insert(out.end(), b->begin(), b->end());
        return out;
    }
    bool read(const Rules &r, const Bytes &in) {
        if (in.size() < 32 || std::memcmp(in.data(), "STEAMSV1", 8) != 0) return false;
        number = u32(in.data() + 8), steam_crc = u32(in.data() + 12), card_crc = u32(in.data() + 16);
        std::size_t at = 20;
        for (Bytes *b : {&header, &names, &played, &tail}) {
            if (at + 4 > in.size()) return false;
            const std::uint32_t n = u32(in.data() + at);
            if (n > in.size() - at - 4) return false;
            b->assign(in.begin() + static_cast<std::ptrdiff_t>(at + 4), in.begin() + static_cast<std::ptrdiff_t>(at + 4 + n)), at += 4 + n;
        }
        return header.size() == r.start && names.size() == r.name_count * r.name_size && played.size() == 4 && (tail.empty() || tail.size() == r.size - r.save);
    }
};

// A name of the Steam version as the card's save has it
inline void name_for_card(const Rules &r, std::uint8_t *name) {
    std::uint8_t &language = name[r.name_size - 2];
    if (has_letters(r, language)) turn_letters(name, r.name_size - 2, true), language = 1;
}

// Steam's file -> the save of the card. `b` is whole (wrong_with)
inline Bytes to_card(const Rules &r, const Bytes &b, std::uint32_t number, int slot, Link &link) {
    link = {};
    link.number = number, link.steam_crc = crc_in(r, b);
    link.header.assign(b.begin(), b.begin() + r.start);
    link.names.assign(b.begin() + r.names, b.begin() + r.names + r.name_count * r.name_size);
    link.played.assign(b.begin() + r.played, b.begin() + r.played + 4);
    link.tail.assign(b.begin() + r.save, b.end());
    if (std::all_of(link.tail.begin(), link.tail.end(), [](std::uint8_t v) { return !v; })) link.tail.clear();
    Bytes out(b.begin(), b.begin() + r.save);
    out[r.slot] = static_cast<std::uint8_t>(slot);
    // (the name in the header is the first character's, once more, up to the header's end)
    if (has_letters(r, b[r.language])) turn_letters(out.data() + 0x20, r.start > 0x20 ? r.start - 0x20 : 0, true);
    for (std::uint32_t i = 0; i < r.name_count; ++i) name_for_card(r, out.data() + r.names + i * r.name_size);
    put_crc(r, out);
    link.card_crc = crc_in(r, out);
    return out;
}

// The save of the card -> Steam's file. `link`: the one beside it, if there is one. `language`: of the disc that made the save.
// A save that is as it came from Steam becomes the very same file again
inline Bytes to_steam(const Rules &r, const Bytes &b, const Link *link, int language) {
    Bytes out(b.begin(), b.begin() + r.save);
    out.resize(r.size, 0);
    const bool as_it_came = link && link->card_crc == crc_in(r, b);
    if (link && !link->tail.empty()) std::copy(link->tail.begin(), link->tail.end(), out.begin() + r.save);
    if (as_it_came) {
        std::copy(link->header.begin(), link->header.end(), out.begin());
        std::copy(link->names.begin(), link->names.end(), out.begin() + r.names);
        std::copy(link->played.begin(), link->played.end(), out.begin() + r.played);
        put_crc(r, out);
        return out;
    }
    if (link) language = link->header[r.language];
    out[r.slot] = static_cast<std::uint8_t>(r.slot_is), out[r.language] = static_cast<std::uint8_t>(language);
    if (has_letters(r, language)) turn_letters(out.data() + 0x20, r.start > 0x20 ? r.start - 0x20 : 0, false);
    for (int i = 0; i < 4; ++i) out[r.played + static_cast<std::uint32_t>(i)] = static_cast<std::uint8_t>(r.played_none >> i * 8);
    for (std::uint32_t i = 0; i < r.name_count; ++i) {
        std::uint8_t *name = out.data() + r.names + i * r.name_size;
        if (link) {  // a name nobody changed keeps what the Steam version noted about it
            const std::uint8_t *was = link->names.data() + i * r.name_size;
            Bytes came(was, was + r.name_size);
            name_for_card(r, came.data());
            if (std::strncmp(reinterpret_cast<const char *>(name), reinterpret_cast<const char *>(came.data()), r.name_size - 2) == 0) {
                std::memcpy(name, was, r.name_size);
                continue;
            }
        }
        name[r.name_size - 2] = language == 0 ? 0 : 1, name[r.name_size - 1] = 0;  // the player's own: left as it is
    }
    put_crc(r, out);
    return out;
}

// ---- which goes where ----

inline Date date_of(std::time_t t) {  // days since 1970 to a date: https://howardhinnant.github.io/date_algorithms.html (public domain)
    t += 9 * 3600;
    const std::int64_t days = t / 86400 + 719468, era = days / 146097, seconds = t % 86400;
    const unsigned doe = static_cast<unsigned>(days - era * 146097), yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365, doy = doe - (365 * yoe + yoe / 4 - yoe / 100), mp = (5 * doy + 2) / 153;
    const unsigned day = doy - (153 * mp + 2) / 5 + 1, month = mp < 10 ? mp + 3 : mp - 9, year = yoe + static_cast<unsigned>(era) * 400 + (month <= 2);
    Date d;
    d.raw[1] = static_cast<std::uint8_t>(seconds % 60), d.raw[2] = static_cast<std::uint8_t>(seconds / 60 % 60), d.raw[3] = static_cast<std::uint8_t>(seconds / 3600);
    d.raw[4] = static_cast<std::uint8_t>(day), d.raw[5] = static_cast<std::uint8_t>(month), d.raw[6] = static_cast<std::uint8_t>(year), d.raw[7] = static_cast<std::uint8_t>(year >> 8);
    return d;
}
inline std::time_t time_of(const Date &d) {  // 0: not a date
    const int year = d.raw[6] | d.raw[7] << 8, month = d.raw[5], day = d.raw[4];
    if (year < 1970 || year > 2999 || month < 1 || month > 12 || day < 1 || day > 31 || d.raw[3] > 23 || d.raw[2] > 59 || d.raw[1] > 59) return 0;
    const std::int64_t y = month <= 2 ? year - 1 : year, era = y / 400, yoe = y - era * 400, doy = (153 * (month > 2 ? month - 3 : month + 9) + 2) / 5 + day - 1;
    return static_cast<std::time_t>((era * 146097 + yoe * 365 + yoe / 4 - yoe / 100 + doy - 719468) * 86400 + d.raw[3] * 3600 + d.raw[2] * 60 + d.raw[1] - 9 * 3600);
}

struct File {  // one of Steam's
    int number = 0;
    Bytes data;
    std::time_t changed = 0;
    std::string wrong;  // why it cannot be used
};

struct Report {
    int added = 0, updated = 0, same = 0, kept_both = 0, older = 0, damaged = 0, full = 0;
    std::vector<std::string> lines;  // what happened to each save, in English, for the log
    int moved() const { return added + updated; }
};

struct CardSave {
    std::string name, disc;
    int slot = 0, language = 0;
    Bytes data;
    std::time_t changed = 0;
    std::string wrong;
    bool linked = false;
    Link link;
    bool as_it_came(const Rules &r) const { return linked && wrong.empty() && link.card_crc == crc_in(r, data); }
};

// The game's saves on the card (as it is in its file: every save under the name of the disc that made it)
inline std::vector<CardSave> card_saves(const Rules &r, const Names &n, const CardFiles &card) {
    std::vector<CardSave> out;
    for (const SaveFolder &f : card.folders())
        for (const std::string &disc : n.names) {
            CardSave s;
            for (s.slot = 0; s.slot < n.slots; ++s.slot) {
                char folder[kName];
                with_slot(n.folder, s.slot, folder);
                if (f.name == disc + folder) break;
            }
            if (s.slot == n.slots) continue;
            s.name = f.name, s.disc = disc, s.changed = time_of(f.changed);
            for (const Rules::Disc &d : r.discs) if (d.name == disc) s.language = d.language;
            if (!card.read(f.entry, s.name, s.data)) s.wrong = "its file cannot be read";
            else s.wrong = wrong_with(r, s.data, false);
            // a disc with its texts in two languages: the bit in the save says which (save_names.hpp)
            if (s.wrong.empty() && s.language == 0 && n.language_at && s.data[n.language_at] & n.language_mask) s.language = 1;
            if (Bytes link; card.read(f.entry, r.link, link)) s.linked = s.link.read(r, link);
            out.push_back(std::move(s));
            break;
        }
    return out;
}

inline std::string steam_name(const Rules &r, int number) {
    std::string name = r.file.text;
    for (int i = 2; i >= 0; --i, number /= 10) name[r.file.at + static_cast<std::size_t>(i)] = static_cast<char>('0' + number % 10);
    return name;
}
// Whether a save of the card and one of Steam's files are the same game at the same moment, whatever each side noted for itself
inline bool same_game(const Rules &r, const Bytes &card, const Bytes &file) {
    Link link;
    const Bytes other = to_card(r, file, 0, 0, link);
    for (std::uint32_t i = r.start; i < r.start + r.length - 4; ++i) {
        if (card[i] == other[i] || (i >= r.played && i < r.played + 4)) continue;
        if (i < r.names || i >= r.names + r.name_count * r.name_size || (i - r.names) % r.name_size < r.name_size - 2) return false;
    }
    return true;
}

// Steam's files -> the card. Nothing on the card is lost: a save is only written over when it is still as it came from the same file of
// Steam's, and that file has gone on since. newest: when both have gone on, the one saved last takes the place of the other; without it
// both are kept. Returns false when something could not be written (the card as it was is then in the caller's hands).
inline bool import(const Rules &r, const Names &n, Bytes &image, const std::vector<File> &files, bool newest, Report &out) {
    CardFiles card;
    if (!card.open_card(image.data(), image.size())) return false;
    std::vector<CardSave> have = card_saves(r, n, card);
    std::vector<const File *> order;
    for (const File &f : files) order.push_back(&f);
    // the save the game made by itself comes last: the others get the place in the list that goes with their number
    std::stable_sort(order.begin(), order.end(), [&](const File *a, const File *b) { return (a->number == r.automatic) < (b->number == r.automatic); });
    for (const File *f : order) {
        const std::string name = steam_name(r, f->number);
        if (!f->wrong.empty()) {
            ++out.damaged, out.lines.push_back(name + ": left out, " + f->wrong);
            continue;
        }
        if (r.maps && static_cast<std::uint32_t>(f->data[r.map] | f->data[r.map + 1] << 8) >= r.maps) {
            ++out.damaged, out.lines.push_back(name + ": left out, it was made in a place only the Steam version has");
            continue;
        }
        CardSave *mine = nullptr, *equal = nullptr;
        for (CardSave &s : have) {
            if (s.linked && s.link.number == static_cast<std::uint32_t>(f->number)) mine = &s;
            if (s.wrong.empty() && same_game(r, s.data, f->data)) equal = &s;
        }
        if (equal || (mine && mine->link.steam_crc == crc_in(r, f->data))) {
            ++out.same, out.lines.push_back(name + ": already on the card");
            continue;
        }
        bool over = false;
        if (mine && mine->wrong.empty()) {
            const bool untouched = mine->as_it_came(r), goes_on = time_played(r, f->data) >= time_played(r, mine->data);
            if (untouched && goes_on) over = true;
            else if (newest && !untouched && f->changed <= mine->changed) {
                ++out.older, out.lines.push_back(name + ": left out, " + mine->name + " on the card is newer");
                continue;
            } else over = newest;
        }
        CardSave now;
        if (over) {
            now = *mine;
        } else {
            std::vector<bool> used(static_cast<std::size_t>(n.slots));
            for (const CardSave &s : have) used[static_cast<std::size_t>(s.slot)] = true;
            now.slot = f->number > r.automatic && f->number - r.automatic - 1 < n.slots ? f->number - r.automatic - 1 : 0;
            if (used[static_cast<std::size_t>(now.slot)]) now.slot = static_cast<int>(std::find(used.begin(), used.end(), false) - used.begin());
            if (now.slot >= n.slots) {
                ++out.full, out.lines.push_back(name + ": left out, the game's list of saves is full");
                continue;
            }
            now.disc = r.discs.front().name;
            for (const Rules::Disc &d : r.discs) if (d.language == f->data[r.language]) now.disc = d.name;
            char folder[kName];
            with_slot(n.folder, now.slot, folder);
            now.name = now.disc + folder;
        }
        for (const Rules::Disc &d : r.discs) if (d.name == now.disc) now.language = d.language;
        now.data = to_card(r, f->data, static_cast<std::uint32_t>(f->number), now.slot, now.link), now.linked = true, now.changed = f->changed;
        const Date when = date_of(f->changed);
        // (the clusters: the save, the small file, a new folder's and one more in the card's own; what is written over is given back first)
        if (card.free_clusters() < (r.save + 1023) / 1024 + (static_cast<std::uint32_t>(now.link.bytes().size()) + 1023) / 1024 + 4) {
            ++out.full, out.lines.push_back(name + ": left out, the memory card is full");
            continue;
        }
        if (mine && !over) {  // two saves now: the older one is no file of Steam's any more, and gets a new one when it goes there
            ++out.kept_both, mine->link.number = Link::kNoFile;
            std::uint8_t *folder = card.folder(mine->name);
            if (!folder || !card.write(folder, r.link, mine->link.bytes(), date_of(mine->changed))) return false;
        }
        std::uint8_t *folder = over ? card.folder(now.name) : card.make_folder(now.name, when);
        if (!folder || !card.write(folder, now.name, now.data, when) || !card.write(folder, r.link, now.link.bytes(), when)) return false;
        out.lines.push_back(name + (over ? ": brought up to date in " : ": new on the card as ") + now.name);
        ++(over ? out.updated : out.added);
        if (over) *mine = std::move(now);
        else have.push_back(std::move(now));
    }
    return true;
}

// The card's saves -> Steam's files: `writes` are the files to write. The same rules the other way round; the save the Steam version makes
// by itself is never written over (it does that itself as soon as it is played). The card changes too: its small files.
inline bool export_(const Rules &r, const Names &n, Bytes &image, const std::vector<File> &files, bool newest, std::vector<File> &writes, Report &out) {
    CardFiles card;
    if (!card.open_card(image.data(), image.size())) return false;
    std::vector<File> have = files;
    const auto numbered = [&](std::uint32_t number) -> File * {
        for (File &f : have) if (static_cast<std::uint32_t>(f.number) == number) return &f;
        return nullptr;
    };
    for (CardSave &s : card_saves(r, n, card)) {
        if (!s.wrong.empty()) {
            ++out.damaged, out.lines.push_back(s.name + ": left out, " + s.wrong);
            continue;
        }
        File now;
        now.data = to_steam(r, s.data, s.linked ? &s.link : nullptr, s.language), now.changed = s.changed;
        const File *equal = nullptr;
        for (const File &f : have) if (f.wrong.empty() && same_game(r, s.data, f.data)) equal = &f;
        File *mine = s.linked && s.link.number != static_cast<std::uint32_t>(r.automatic) ? numbered(s.link.number) : nullptr;
        const bool untouched = s.as_it_came(r);
        if (equal || (untouched && mine)) {
            ++out.same, out.lines.push_back(s.name + ": already there");
            if (!s.linked) {  // the same game on both sides, not known until now
                now.number = equal->number;
                now.data = equal->data;
            } else continue;
        } else {
            now.number = -1;
            if (mine) {
                const bool as_left = mine->wrong.empty() && crc_in(r, mine->data) == s.link.steam_crc;
                if (as_left && time_played(r, now.data) >= time_played(r, mine->data)) now.number = mine->number;
                else if (newest && mine->wrong.empty()) {
                    if (!as_left && s.changed <= mine->changed) {
                        ++out.older, out.lines.push_back(s.name + ": left out, " + steam_name(r, mine->number) + " is newer");
                        continue;
                    }
                    now.number = mine->number;
                } else ++out.kept_both;
            } else if (s.linked && s.link.number != static_cast<std::uint32_t>(r.automatic) && s.link.number <= static_cast<std::uint32_t>(r.last)) {
                now.number = static_cast<int>(s.link.number);  // its file is not there (another PC): the same number again
            }
            if (now.number < 0)
                for (int i = 0; i <= r.last && now.number < 0; ++i) if (i != r.automatic && !numbered(static_cast<std::uint32_t>(i))) now.number = i;
            if (now.number < 0) {
                ++out.full, out.lines.push_back(s.name + ": left out, the Steam version has no free place");
                continue;
            }
            const std::string name = steam_name(r, now.number);
            out.lines.push_back(s.name + (mine && mine->number == now.number ? ": brought up to date in " : ": new as ") + name);
            ++(mine && mine->number == now.number ? out.updated : out.added);
            if (File *f = numbered(static_cast<std::uint32_t>(now.number))) *f = now;
            else have.push_back(now);
            writes.push_back(now);
        }
        // the small file: from now on this save is that file
        to_card(r, now.data, static_cast<std::uint32_t>(now.number), s.slot, s.link);
        s.link.card_crc = crc_in(r, s.data);
        std::uint8_t *folder = card.folder(s.name);
        if (card.free_clusters() < 8) continue;  // (no room for it: the save is there all the same)
        if (!folder || !card.write(folder, r.link, s.link.bytes(), date_of(s.changed))) return false;
    }
    return true;
}

}
