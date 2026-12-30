// No game data: checks that saves of a game's Steam version go onto a memory card and back (runtime/src/iop/steam_format.hpp, card_files.hpp,
// steam_saves.cpp). The saves are made up here: a header, a state of made-up bytes, a check that fits. Both ways, what each side adds,
// damaged files, two saves that both went on, full cards, and that nothing is ever written over without a copy. Build: ninja
// ps2steamsavestest, run build/.../ps2steamsavestest [work folder] (prints "steam saves test: all N checks passed", or the ones that failed).
#include "iop/sio2.hpp"
#include "iop/steam_format.hpp"
#include "ps2/os.hpp"
#include "ps2/steam_saves.hpp"
#include "ps2/system.hpp"

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {
namespace fs = std::filesystem;
namespace saves = ps2::iop::saves;
namespace steam = ps2::iop::saves::steam;
using saves::Bytes;
using saves::CardFiles;

int failed = 0, checks = 0;
void check(bool ok, const std::string &message) {
    ++checks;
    if (!ok) ++failed, std::fprintf(stderr, "FAIL: %s\n", message.c_str());
}

const char kNames[] = "names BETEST-00001 BETEST-00002 BITEST-00003\nfolder AB01##\nbyte 4\nslots 9\nbit TEST-00003 0x300 0x01 0x40 0x7C0 0x1A 0x1F\n";
const char kSteam[] = "# a made-up game\napp 1\nhome MAKER/THE GAME & CO/ONE\nfile sav_###\nslots 0 12\nsize 0xC00\nsave 0x800\ncheck 0x40 0x7C0 0x1A\nslot 4 1\ntime 0x10\n"
                      "language 0x0C\nnames 0x400 3 20\nletters 9 10\nplayed 0xE8 0x0000FFFF\nmaps 0xFA 393\ndisc BETEST-00001 1\ndisc BETEST-00002 2\ndisc BITEST-00003 0\nlink steam.dat\n";
constexpr std::uint32_t kName = 0x400, kState = 0x200;
constexpr std::time_t kWhen = 1700000000;

steam::Rules g_rules;
fs::path g_work;

void write_file(const fs::path &p, const std::string &text) { std::ofstream(p, std::ios::binary) << text; }
void write_file(const fs::path &p, const Bytes &b) { std::ofstream(p, std::ios::binary).write(reinterpret_cast<const char *>(b.data()), static_cast<std::streamsize>(b.size())); }
Bytes read_file(const fs::path &p) {
    std::ifstream in(p, std::ios::binary);
    return Bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}
std::string rules_say(const std::string &text, steam::Rules &r) {
    const fs::path p = g_work / "steam-test.txt";
    write_file(p, text);
    return steam::read_rules(ps2::os::utf8(p), r);
}

void set32(Bytes &b, std::size_t at, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) b[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>(v >> i * 8);
}
// a file as the Steam version writes it
steam::File made(int number, unsigned seed, std::uint32_t time, int language = 1, std::time_t when = kWhen) {
    steam::File f;
    f.number = number, f.changed = when, f.data.assign(0xC00, 0);
    for (std::size_t i = 0x40; i < 0x7FC; ++i) f.data[i] = static_cast<std::uint8_t>((i * 37 + seed * 101 + (i >> 5)) & 0xFE);
    f.data[0] = 7, f.data[4] = 1, f.data[0x0C] = static_cast<std::uint8_t>(language), f.data[0x1D] = 1;
    f.data[0xFA] = 7, f.data[0xFB] = 1;
    set32(f.data, 0x10, time), set32(f.data, 0xFC, time), set32(f.data, 0xE8, number ? 0xFFFFu : 0x00007F27u);
    for (std::size_t i = 0; i < 3; ++i) {
        std::uint8_t *name = f.data.data() + kName + i * 20;
        std::memset(name, 0, 20);
        const std::uint8_t text[] = {0x63, 0x78, 0x73, 0x84, static_cast<std::uint8_t>(0x80 + i)};
        std::memcpy(name, text, 5);
        if (language >= 9) saves::steam::turn_letters(name, 18, false);
        name[18] = static_cast<std::uint8_t>(language), name[19] = 1;
    }
    std::memcpy(f.data.data() + 0x20, f.data.data() + kName, 6);
    steam::put_crc(g_rules, f.data);
    return f;
}
Bytes new_card() {
    Bytes card;
    CardFiles::format(card, steam::date_of(kWhen));
    return card;
}
bool whole(const Bytes &card) { return ps2::iop::sio2::card_problem(card.data(), card.size()).empty(); }

struct Seen {  // the saves of a card
    std::vector<steam::CardSave> all;
    explicit Seen(Bytes &card) {
        CardFiles c;
        if (c.open_card(card.data(), card.size())) all = steam::card_saves(g_rules, saves::all(), c);
    }
    const steam::CardSave *of(const std::string &name) const {
        for (const steam::CardSave &s : all) if (s.name == name) return &s;
        return nullptr;
    }
};
steam::Report in(Bytes &card, const std::vector<steam::File> &files, bool newest = false) {
    steam::Report out;
    check(steam::import(g_rules, saves::all(), card, files, newest, out) && whole(card), "an import leaves a whole card");
    return out;
}
steam::Report out(Bytes &card, std::vector<steam::File> &files, bool newest = false, std::vector<int> *numbers = nullptr) {  // `files`: with what is written
    steam::Report report;
    std::vector<steam::File> writes;
    check(steam::export_(g_rules, saves::all(), card, files, newest, writes, report) && whole(card), "an export leaves a whole card");
    for (const steam::File &w : writes) {
        check(steam::wrong_with(g_rules, w.data, true).empty(), "every file that is written is a whole save");
        if (numbers) numbers->push_back(w.number);
        bool there = false;
        for (steam::File &f : files) if (f.number == w.number) f = w, there = true;
        if (!there) files.push_back(w);
    }
    return report;
}
// The game on the card's side goes on from a save, and saves over it: its own header, more time played, something done
void play(Bytes &card, const std::string &name, std::uint32_t time, std::uint8_t done, std::time_t when, const char *renamed = nullptr) {
    CardFiles c;
    c.open_card(card.data(), card.size());
    std::uint8_t *folder = c.folder(name);
    Bytes b;
    if (!folder || !c.read(folder, name, b)) return check(false, "there is no " + name + " to play on");
    b[0x0C] = 0, b[kState] = done, set32(b, 0x10, time), set32(b, 0xFC, time);
    if (renamed) std::memset(b.data() + kName + 20, 0, 18), std::memcpy(b.data() + kName + 20, renamed, std::strlen(renamed));
    steam::put_crc(g_rules, b);
    c.write(folder, name, b, steam::date_of(when));
}
void go_on(steam::File &f, std::uint32_t time, std::uint8_t done, std::time_t when) {  // and the Steam version
    f.data[kState] = done, f.changed = when, set32(f.data, 0x10, time), set32(f.data, 0xFC, time);
    steam::put_crc(g_rules, f.data);
}

void test_rules() {
    steam::Rules r;
    check(rules_say(kSteam, r).empty() && r.home == "MAKER/THE GAME & CO/ONE" && r.last == 12 && r.discs.size() == 3 && r.letters.size() == 2, "the list is read");
    check(!rules_say(std::string(kSteam) + "colour 3\n", r).empty(), "a line nobody knows is refused");
    check(!rules_say(std::string(kSteam) + "file sav_##\n", r).empty(), "a file without ### is refused");
    check(!rules_say(std::string(kSteam) + "save 0xD00\n", r).empty(), "a save longer than its file is refused");
    check(!rules_say(std::string(kSteam) + "names 0x7F0 3 20\n", r).empty(), "names past the check are refused");
    check(!rules_say("app 1\n", r).empty(), "a list with next to nothing is refused");
    check(!steam::read_rules(ps2::os::utf8(g_work / "none.txt"), r).empty(), "a list that is not there");
}

void test_dates() {
    bool good = true;
    for (std::time_t t = 86400; t < 4000000000; t += 86400 * 11 + 12345) good = good && steam::time_of(steam::date_of(t)) == t;
    check(good, "a time becomes a date and the same time again");
    const saves::Date d = steam::date_of(1700000000);  // 2023-11-14 22:13:20 UTC, the 15th at 7:13:20 in Japan
    check(d.raw[1] == 20 && d.raw[2] == 13 && d.raw[3] == 7 && d.raw[4] == 15 && d.raw[5] == 11 && d.raw[6] == (2023 & 255) && d.raw[7] == 2023 >> 8, "and it is Japan's");
    check(steam::time_of(saves::Date{}) == 0, "no date at all");
}

void test_card() {
    Bytes card = new_card();
    CardFiles c;
    check(whole(card) && c.open_card(card.data(), card.size()) && c.folders().empty() && c.free_clusters() == 8134, "an empty card");
    Bytes big(5000), other(1024);
    for (std::size_t i = 0; i < big.size(); ++i) big[i] = static_cast<std::uint8_t>(i * 7);
    bool good = true;
    for (int i = 0; i < 9; ++i) {
        const std::string name = "SAVE" + std::to_string(i);
        std::uint8_t *f = c.make_folder(name, steam::date_of(kWhen + i));
        good = good && f && c.write(f, name, big, steam::date_of(kWhen)) && c.write(f, "small", Bytes(3, 9), steam::date_of(kWhen)) && c.write(f, "third", other, steam::date_of(kWhen));
    }
    Bytes back;
    for (int i = 0; i < 9; ++i) {
        std::uint8_t *f = c.folder("SAVE" + std::to_string(i));
        good = good && f && saves::u32(f + 4) == 5 && c.read(f, "SAVE" + std::to_string(i), back) && back == big && c.read(f, "small", back) && back == Bytes(3, 9) && c.read(f, "third", back) && back == other;
    }
    check(good && whole(card) && c.folders().size() == 9, "nine folders of three files, read back");
    const std::uint32_t free = c.free_clusters();
    check(c.write(c.folder("SAVE4"), "SAVE4", other, steam::date_of(kWhen)) && c.free_clusters() == free + 4, "a shorter file gives its clusters back");
    check(c.write(c.folder("SAVE4"), "SAVE4", big, steam::date_of(kWhen)) && c.free_clusters() == free && c.read(c.folder("SAVE4"), "SAVE4", back) && back == big, "and takes them again");
    check(!c.write(c.folder("SAVE4"), "SAVE4", Bytes(9000000), steam::date_of(kWhen)), "a file bigger than the card is refused");
}

void test_there_and_back() {
    Bytes card = new_card();
    const std::vector<steam::File> files = {made(0, 1, 500), made(1, 2, 100), made(2, 3, 200, 2), made(5, 4, 300, 0)};
    std::vector<steam::File> with_tail = files;
    with_tail[1].data[0xA00] = 0x55;  // (a mod's: after what the check covers)
    steam::Report r = in(card, with_tail);
    check(r.added == 4 && r.moved() == 4, "four saves come in");
    Seen s(card);
    const steam::CardSave *a = s.of("BETEST-00001AB0100");
    check(a && s.of("BETEST-00002AB0101") && s.of("BITEST-00003AB0104") && s.of("BETEST-00001AB0102"), "under the disc of their language, with their number; the game's own in the first gap");
    check(a && a->data.size() == 0x800 && a->data[4] == 0 && a->wrong.empty() && a->changed == kWhen, "as long as the game's, with its slot and its date");
    check(s.of("BETEST-00002AB0101") && s.of("BETEST-00002AB0101")->data[4] == 1, "(the slot of another)");
    const Bytes was = card;
    r = in(card, with_tail);
    check(r.same == 4 && !r.moved() && card == was, "the same again: nothing to do, not a byte of the card changes");
    std::vector<steam::File> empty;
    std::vector<int> numbers;
    r = out(card, empty, false, &numbers);
    check(r.added == 4 && numbers.size() == 4, "all go to an empty folder");
    for (const steam::File &f : empty)
        for (const steam::File &o : with_tail)
            if (f.number == o.number || (o.number == 0 && f.number == 3)) check(f.data == o.data && f.changed == o.changed, "byte for byte the file it was, " + std::to_string(o.number));
    check(std::find(numbers.begin(), numbers.end(), 0) == numbers.end(), "the game's own save is never written");
    std::vector<steam::File> there = with_tail;
    r = out(card, there);
    check(!r.moved() && r.same == 4, "and nothing goes where all of it is already");
}

void test_played_on() {
    Bytes card = new_card();
    std::vector<steam::File> files = {made(0, 9, 50), made(1, 2, 100)};
    files[1].data[0x900] = 0x77;
    const Bytes before = files[1].data;
    in(card, files);
    play(card, "BETEST-00001AB0100", 160, 0x42, kWhen + 1000, "\x5A\x73");
    steam::Report r = out(card, files);
    const Bytes &now = files[1].data;
    check(r.updated == 1 && r.added == 0 && r.same == 1, "played on on the card: Steam's file is brought up to date");
    check(now[kState] == 0x42 && saves::u32(now.data() + 0x10) == 160 && now[4] == 1 && now[0x0C] == 1 && now[0x900] == 0x77 && files[1].changed == kWhen + 1000, "with what was done, Steam's own bytes, and when");
    check(saves::u32(now.data() + 0xE8) == 0xFFFF, "no music left over");
    check(!std::memcmp(now.data() + kName, before.data() + kName, 20) && now[kName + 20] == 0x5A && now[kName + 39] == 0 && now[kName + 38] == 1 && !std::memcmp(now.data() + kName + 40, before.data() + kName + 40, 20),
          "a name the player gave is no more the game's own; the others still are");
    r = out(card, files);
    check(!r.moved() && r.same == 2, "again: nothing to do");
    r = in(card, files);
    check(!r.moved() && r.same == 2, "nor the other way");

    // the Steam version goes on from there, then the card, then both
    go_on(files[1], 200, 0x43, kWhen + 2000);
    r = in(card, files);
    check(r.updated == 1 && !r.added && Seen(card).of("BETEST-00001AB0100")->data[kState] == 0x43 && Seen(card).all.size() == 2, "played on in Steam: the card's save is brought up to date");
    play(card, "BETEST-00001AB0100", 250, 0x44, kWhen + 3000), go_on(files[1], 260, 0x45, kWhen + 4000);
    Bytes one = card, two = card, three = card;
    r = in(card, files);
    check(r.kept_both == 1 && r.added == 1 && Seen(card).all.size() == 3 && Seen(card).of("BETEST-00001AB0100")->data[kState] == 0x44, "both went on: both are kept");
    std::vector<steam::File> more = files;
    r = out(card, more);
    check(r.added == 1 && !r.updated && more.size() == 3 && more[1].data == files[1].data && more[2].number == 2 && more[2].data[kState] == 0x44, "and the card's gets a file of its own");
    r = in(one, files, true);
    check(r.updated == 1 && !r.added && Seen(one).of("BETEST-00001AB0100")->data[kState] == 0x45, "the newest of the two when asked: Steam's");
    play(two, "BETEST-00001AB0100", 251, 0x46, kWhen + 5000);
    r = in(two, files, true);
    check(r.older == 1 && !r.moved() && Seen(two).of("BETEST-00001AB0100")->data[kState] == 0x46, "or the card's");
    more = files;
    r = out(two, more, true);
    check(r.updated == 1 && more.size() == 2 && more[1].data[kState] == 0x46, "which then goes over Steam's");
    more = files;
    r = out(three, more, true);
    check(r.older == 1 && !r.moved() && more[1].data == files[1].data, "an older one does not");
    more = files;
    r = out(three, more);
    check(r.kept_both == 1 && r.added == 1 && more.size() == 3 && more[1].data == files[1].data, "without asking for it, a file of its own");

    // another game in the same place: less time played
    card = new_card(), files = {made(3, 5, 1000)}, in(card, files);
    play(card, "BETEST-00001AB0102", 5, 0x50, kWhen + 100);
    more = files, r = out(card, more);
    check(r.added == 1 && !r.updated && more[0].data == files[0].data && more[1].number == 1, "a new game saved over an old one does not go over the old one's file");
    card = new_card(), in(card, files), go_on(files[0], 7, 0x51, kWhen + 200);
    r = in(card, files);
    check(r.added == 1 && !r.updated && Seen(card).all.size() == 2, "nor the other way");

    // the Steam version's own save
    card = new_card(), files = {made(0, 6, 1000)}, in(card, files), go_on(files[0], 1100, 0x52, kWhen + 300);
    r = in(card, files);
    check(r.updated == 1 && Seen(card).all.size() == 1, "the game's own save is brought up to date on the card");
    play(card, Seen(card).all[0].name, 1200, 0x53, kWhen + 400), more = files, r = out(card, more);
    check(r.added == 1 && more.size() == 2 && more[0].data == files[0].data && more[1].number == 1, "and goes back as one of the player's");
    play(card, Seen(card).all[0].name, 1300, 0x54, kWhen + 500), r = out(card, more);
    check(r.updated == 1 && more.size() == 2 && more[1].data[kState] == 0x54, "that one from then on");
}

void test_from_the_card() {  // saves that were never in the Steam version
    Bytes card = new_card();
    CardFiles c;
    c.open_card(card.data(), card.size());
    int slot = 0;
    for (const char *name : {"BETEST-00002AB0100", "BITEST-00003AB0101", "BITEST-00003AB0102", "BEOTHER-0001AB0103"}) {
        Bytes b = made(1, 20 + static_cast<unsigned>(slot), 100).data;
        b.resize(0x800), b[4] = static_cast<std::uint8_t>(slot), b[0x0C] = 0, set32(b, 0xE8, 0);
        for (std::size_t i = 0; i < 3; ++i) b[kName + i * 20 + 18] = b[kName + i * 20 + 19] = 0;
        if (slot == 2) b[0x300] |= 1;
        steam::put_crc(g_rules, b);
        c.write(c.make_folder(name, steam::date_of(kWhen)), name, b, steam::date_of(kWhen + slot)), ++slot;
    }
    std::vector<steam::File> files = {made(2, 3, 100)};
    steam::Report r = out(card, files);
    check(r.added == 3 && files.size() == 4 && files[1].number == 1 && files[2].number == 3 && files[3].number == 4, "three saves get the free numbers; another game's is left alone");
    check(files[1].data[0x0C] == 2 && files[2].data[0x0C] == 0 && files[3].data[0x0C] == 1, "with the language of their disc, or the one the save says");
    check(files[1].data[kName + 18] == 1 && files[2].data[kName + 18] == 0 && !files[1].data[kName + 19] && saves::u32(files[1].data.data() + 0xE8) == 0xFFFF && files[1].data[4] == 1, "and what the Steam version wants to know");
    r = out(card, files);
    check(!r.moved() && r.same == 3, "once is enough");
    files.erase(files.begin() + 2);
    std::vector<int> numbers;
    r = out(card, files, false, &numbers);
    check(r.added == 1 && numbers == std::vector<int>{3}, "a file that is gone comes back under its number");
    // a card and files that have the same saves without knowing it
    card = new_card(), c.open_card(card.data(), card.size());
    Bytes b = steam::to_card(g_rules, files[0].data, 0, 5, *std::make_unique<steam::Link>());
    c.write(c.make_folder("BETEST-00001AB0105", steam::date_of(kWhen)), "BETEST-00001AB0105", b, steam::date_of(kWhen));
    Bytes copy = card;
    check(in(copy, files).same == 1 && Seen(copy).all.size() == files.size(), "a save that is on the card already is not brought a second time");
}

void test_letters() {
    Bytes card = new_card();
    std::vector<steam::File> files = {made(1, 2, 100, 9)};
    in(card, files);
    const steam::CardSave s = Seen(card).all.at(0);
    check(s.wrong.empty() && s.data[kName] == 0x63 && s.data[kName + 1] == 0x78 && s.data[0x20] == 0x63 && files[0].data[kName] == 0x6D, "letters that stand somewhere else in the font are put right for the card");
    std::vector<steam::File> back;
    out(card, back);
    check(back.size() == 1 && back[0].data == files[0].data, "and back byte for byte");
    play(card, s.name, 150, 0x42, kWhen + 10, "\x63\x3C");
    out(card, files);
    check(files[0].data[kName] == 0x6D && files[0].data[kName + 19] == 1 && files[0].data[kName + 20] == 0x63 && files[0].data[kName + 38] == 1 && files[0].data[0x20] == 0x6D, "a new name says whose letters it has");
    bool good = true;
    for (int c = 1; c < 256; ++c) {
        const bool used = (c >= 0x50 && c < 0x6A) || (c >= 0x70 && c < 0x8A) || c == 0x3C || c == 0x6A || c == 0x6C;
        if (used) good = good && steam::letter(steam::letter(static_cast<std::uint8_t>(c), false), true) == c;
    }
    check(good, "every letter there and back");
}

void test_damage_and_room() {
    Bytes card = new_card();
    std::vector<steam::File> files = {made(1, 1, 100), made(2, 2, 100), made(3, 3, 100)};
    files[0].data[kState] ^= 1, files[0].wrong = steam::wrong_with(g_rules, files[0].data, true);
    files[1].data.resize(700), files[1].wrong = steam::wrong_with(g_rules, files[1].data, true);
    check(!files[0].wrong.empty() && !files[1].wrong.empty() && steam::wrong_with(g_rules, files[2].data, true).empty(), "a wrong bit and a short file are found");
    Bytes half = files[2].data;
    half[0x1A] ^= 1;
    check(!steam::wrong_with(g_rules, half, true).empty() && !steam::wrong_with(g_rules, Bytes(0xC00, 0), true).empty(), "so are the check's second place, and a file of zeros");
    steam::Report r = in(card, files);
    check(r.damaged == 2 && r.added == 1, "they are left out, and the rest goes on");
    {   // a damaged save on the card: not exported, not written over
        CardFiles c;
        c.open_card(card.data(), card.size());
        const std::string name = "BETEST-00001AB0102";
        Bytes b;
        c.read(c.folder(name), name, b), b[kState] ^= 1, c.write(c.folder(name), name, b, steam::date_of(kWhen));
        std::vector<steam::File> none;
        check(out(card, none).damaged == 1 && none.empty(), "a damaged save does not leave the card");
        const steam::File next = [] { steam::File f = made(3, 3, 100); go_on(f, 200, 1, kWhen + 1); return f; }();
        check(in(card, {next}).added == 1 && Seen(card).all.size() == 2, "nor is it written over");
    }
    steam::File far = made(4, 4, 100);
    far.data[0xFA] = 0x89, steam::put_crc(g_rules, far.data);
    check(in(card, {far}).damaged == 1, "nor does a save come in from a place only the Steam version has");
    std::vector<steam::File> many;
    for (int i = 0; i <= 12; ++i) many.push_back(made(i, 40 + static_cast<unsigned>(i), 100));
    card = new_card(), r = in(card, many);
    check(r.added == 9 && r.full == 4 && Seen(card).all.size() == 9, "the game's list is full: the rest is left out");
    std::vector<steam::File> others;
    for (int i = 0; i <= 12; ++i) others.push_back(made(i, 80 + static_cast<unsigned>(i), 100));
    const std::size_t had = others.size();
    r = out(card, others);
    check(r.same == 9 && !r.moved() && others.size() == had, "saves nobody played on since do not go over files that did");
    play(card, "BETEST-00001AB0103", 500, 0x42, kWhen + 9), r = out(card, others);
    check(r.full == 1 && !r.moved() && others.size() == had, "no free number: nothing is written over");
    card = new_card();
    CardFiles c;
    c.open_card(card.data(), card.size());
    c.write(c.make_folder("BIG", steam::date_of(kWhen)), "BIG", Bytes(8128 * 1024), steam::date_of(kWhen));
    const Bytes was = card;
    r = in(card, {made(1, 1, 100)});
    check(r.full == 1 && card == was, "a full card is left as it is");

    // whatever is in a card or in the small file, nothing breaks
    card = new_card(), in(card, many);
    unsigned seed = 1;
    const auto next = [&] { return seed = seed * 1103515245u + 12345u, seed >> 8; };
    for (int round = 0; round < 300; ++round) {
        Bytes bad = card;
        for (int i = 0; i < 40; ++i) bad[next() % (400 * 528)] = static_cast<std::uint8_t>(next());
        steam::Report report;
        std::vector<steam::File> writes, there = {many[1], many[2]};
        steam::import(g_rules, saves::all(), bad, others, round & 1, report);
        steam::export_(g_rules, saves::all(), bad, there, round & 1, writes, report);
        for (const steam::File &w : writes) if (!steam::wrong_with(g_rules, w.data, true).empty()) check(false, "a damaged card gives a damaged file");
    }
    check(true, "300 spoiled cards");
}

void test_files() {  // the whole way, with a folder and a card file
    const fs::path home = g_work / "steam-test", dir = home / "maker/The Game & Co/One";  // (capitals as someone else wrote them)
    fs::remove_all(home);
    fs::create_directories(dir);
    write_file(home / "steam.txt", std::string(kSteam)), write_file(home / "names.txt", std::string(kNames));
    ps2::os::set_env("PS2_STEAM_SAVES", ps2::os::utf8(home / "steam.txt")), ps2::os::set_env("PS2_SAVE_NAMES", ps2::os::utf8(home / "names.txt"));
    ps2::g_options.memcard_path = ps2::os::utf8(home / "card.ps2");
    ps2::g_options.program_path = "TEST_000.02";  // (a run of the second disc: the first one's saves are its own in the game, not in the file)
    using ps2::steam::Way;
    ps2::steam::Options o;
    o.folder = ps2::os::utf8(home / "nowhere");
    check(ps2::steam::exchange(Way::import, o).no_folder && !fs::exists(home / "card.ps2"), "a folder that is not there is said, and nothing is made");
    o.folder = ps2::os::utf8(home);
    const steam::File one = made(1, 1, 100), two = made(2, 2, 200);
    write_file(dir / "sav_001", one.data), write_file(dir / "sav_002", two.data), write_file(dir / "sav_003", Bytes(100, 1)), write_file(dir / "other.txt", std::string("not a save"));
    o.dry = true;
    check(ps2::steam::exchange(Way::import, o).added == 2 && !fs::exists(home / "card.ps2"), "a dry run only says it");
    o.dry = false, o.numbers = {2};
    ps2::steam::Result r = ps2::steam::exchange(Way::import, o);
    check(r.error.empty() && r.added == 1 && fs::path(ps2::os::path(r.folder)) == dir, "one save by its number; the folder is found below the chosen one");
    o.numbers.clear(), r = ps2::steam::exchange(Way::import, o);
    check(r.error.empty() && r.added == 1 && r.same == 1 && r.damaged == 1, "then the rest");
    Bytes card = read_file(home / "card.ps2");
    check(whole(card) && Seen(card).of("BETEST-00001AB0100") && Seen(card).of("BETEST-00001AB0101"), "they are in the card's file, under the disc's own name");
    check(fs::exists(home / "card.backups") && !fs::exists(home / "card.ps2.tmp"), "the card before it has a copy");
    check(read_file(dir / "sav_001") == one.data && read_file(dir / "sav_003") == Bytes(100, 1), "Steam's files are as they were");
    r = ps2::steam::exchange(Way::export_, o);
    check(r.error.empty() && !r.added && !r.updated && r.same == 2 && r.backup.empty(), "nothing to export yet");
    ps2::iop::sio2::edit_card([](Bytes &c, std::string &) { return play(c, "BETEST-00001AB0101", 300, 0x42, kWhen + 9), true; });
    r = ps2::steam::exchange(Way::export_, o);
    const Bytes now = read_file(dir / "sav_002");
    check(r.error.empty() && r.updated == 1 && now.size() == 0xC00 && now[kState] == 0x42 && steam::wrong_with(g_rules, now, true).empty(), "a save played on goes to its file");
    check(!r.backup.empty() && read_file(ps2::os::path(r.backup) / "sav_002") == two.data && !fs::exists(ps2::os::path(r.backup) / "sav_001"), "what was there has a copy");
    check(!fs::exists(dir / "sav_002.tmp") && read_file(dir / "sav_003") == Bytes(100, 1) && read_file(dir / "other.txt").size() == 10, "and nothing else in the folder changed");
    const Bytes before = read_file(home / "card.ps2");
    r = ps2::steam::exchange(Way::export_, o);
    check(r.same == 2 && !r.updated && read_file(home / "card.ps2") == before, "once is enough");
    // no backup can be made (a file stands where its folder would be): nothing is written
    ps2::iop::sio2::edit_card([](Bytes &c, std::string &) { return play(c, "BETEST-00001AB0101", 400, 0x43, kWhen + 19), true; });
    const Bytes card_then = read_file(home / "card.ps2"), two_then = read_file(dir / "sav_002");
    fs::rename(home / "card.steam-backups", home / "kept"), write_file(home / "card.steam-backups", Bytes(1, 0));
    r = ps2::steam::exchange(Way::export_, o);
    check(!r.error.empty() && read_file(dir / "sav_002") == two_then && read_file(home / "card.ps2") == card_then, "without a backup Steam's file is not written over");
    fs::rename(home / "card.backups", home / "kept2"), write_file(home / "card.backups", Bytes(1, 0));
    write_file(dir / "sav_004", made(4, 9, 100).data);
    r = ps2::steam::exchange(Way::import, o);
    check(!r.error.empty() && read_file(home / "card.ps2") == card_then, "nor the card");
    fs::remove_all(home);
}

}

int main(int argc, char **argv) {
    g_work = argc > 1 ? fs::path(argv[1]) : fs::temp_directory_path();
    const fs::path names = g_work / "steam-test-names.txt";
    write_file(names, std::string(kNames));
    check(saves::read_list(ps2::os::utf8(names), "").empty() && rules_say(kSteam, g_rules).empty(), "the two lists");
    if (!failed) test_rules(), test_dates(), test_card(), test_there_and_back(), test_played_on(), test_from_the_card(), test_letters(), test_damage_and_room(), test_files();
    std::error_code error;
    fs::remove(names, error), fs::remove(g_work / "steam-test.txt", error);
    if (failed) std::printf("steam saves test: %d of %d checks failed\n", failed, checks);
    else std::printf("steam saves test: all %d checks passed\n", checks);
    return failed ? 1 : 0;
}
