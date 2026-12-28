// Samurai Warriors saves from PCSX2 and from real PlayStation 2 memory cards, copied onto the game's own card. The page is in options_page.cpp (IMPORT on the
// title menu), the game code that goes there and reads the saves again after it in tools/graphics_code.py (import_section).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ps2::card_import {

using Bytes = std::vector<std::uint8_t>;

enum class Game { none, original, legends };  // Samurai Warriors, Samurai Warriors: Xtreme Legends (both the American ones)

struct File {
    std::string name;
    Bytes data;
    std::uint16_t mode = 0x8497;
    std::uint8_t made[8] = {}, changed[8] = {};  // as a card has it: 0, second, minute, hour, day, month, year (2); the hour is Japan's
};
struct Save {
    std::string folder;
    std::uint16_t mode = 0x8427;
    std::uint8_t made[8] = {}, changed[8] = {};
    std::vector<File> files;
    const File *main() const;  // the file that has the folder's name
};
Game game_of(const std::string &folder);

// Every whole Samurai Warriors save in it. A card as one file (PCSX2, mcdump, MemCard PRO, SD2PSX: with or without its check bytes), a card as a folder
// (PCSX2), a save copied as a folder, .psu, .max, .xps/.sps, .psv. `why` says in a line for the player why there is none.
std::vector<Save> read_saves(const std::string &path, std::string &why);

// Puts a save onto the card (the whole 8 MB image, formatted first when it is new). Nothing on it is replaced except an older copy of the first game's save, of
// which a card has only one. `place`: 1 to 5, or 0 for the first game's. False: `why` says it, and the card is as it was.
bool put_on_card(Bytes &card, const Save &save, int &place, std::string &why);

// ---- for the page
struct Row {
    Game game;
    std::string date, file, where;  // short enough for a row; where: "from PCSX2"
    bool taken = false;             // copied since the page was opened
};
void open_page();   // looks for saves from now on, on a thread of its own
void stay_open();   // every picture the page is shown: without it the search ends
std::vector<Row> rows();
bool first_look_done();
std::string take(std::size_t row);  // copies it; what to tell the player
bool copied();                      // something was, since the page was opened
int reload();                       // 0 nothing was copied, 1 a save of Xtreme Legends, 2 one of the first game (the last one counts); asked once
void browse();                      // Windows' window to choose a file
bool browsing();
bool news(std::string &text, std::size_t &row);  // once after a file was chosen: what to tell the player, and the row it is on

}  // namespace ps2::card_import
