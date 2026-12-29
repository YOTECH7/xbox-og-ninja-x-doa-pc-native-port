// Dead or Alive 3's costume select: a COS row a disc costume, and more rows than the panel holds (Japan 3.1).
//
// The select keeps a character's disc costumes in rows of 1 to 3 variants: a row is drawn once, and the variant is the
// button that confirms (A, X, Y; colour swaps). This splits them, so each variant is a row of its own. It is a data
// patch made before the game's code runs: the tables rewritten are the game's own, and its row, pick and lookup code
// needs no change, as the rows it is given are all of one variant.
//
// The panel holds nine rows, so more than nine scrolls: the game's own draw is wrapped at its calls, and each player's
// row is moved into the page that holds it before the draw runs and put back after it. Up and Down then walk the whole
// list as they always did, and the page follows the cursor. The row's number is the row's place in the whole list, one
// digit or two: the game's code that works the digit out (0x000D1A99) is replaced, and the number is drawn with the
// game's own sprite at the row's own origin.
//
// The tables (kDoa3CostumesJp, games/patch_sites.h; addresses of the Japan 3.1 disc, from the DOA3 port's notes on its
// select screen, project/docs of NoRain211/Shizzo3 - no code of theirs is used here):
//   0x0029C70C  u8 per select index (25): the disc's rows for that character
//   0x0029C790  u32 per select index: pointer to the u8 size of each of those rows (1-4 in Japan 3.1)
//   0x0029C728  u32 per select index: pointer to the u8 costume ids, a row's variants one after another
//   0x0029C660  u8 per select index: the character's entries in the disc costume table (0x00301640), which this does not
//               touch: it is not the row table's length
//   0x0059FB16  u8 per character prefix (19): the rows the player has earned
//   0x002FF868  u8 per select index: its character prefix's index
//   0x005B3174  u8 per character prefix (19): its save costumes, as the scan counts them
//   0x000CD7C0  the select's row total: min(earned, rows) + min(save costumes, 9 - rows), rows in AL, select in AL
//   0x000D18A0  the costume list's draw: the select's context in EDX, two stack arguments its caller removes
//
// Each select that has a row of more than one variant gets a table of its own (one variant a row, the ids in the same
// order), its new row count, and the row total counted from the rows earned and the save costumes as the game's is.
// Anything that does not look as described - another build, a table moved - is left as it is, and the log says what was
// found: the game then runs exactly as it did.
//
// Switches (--game-option): doa3_costume_split=1 gives every variant a row of its own (the game's own rows by default);
// doa3_costume_pages=0 keeps the nine (no scrolling); doa3_costume_max=N caps the rows offered (24 by default, the
// disc's five and the save costumes' nineteen); doa3_costume_unlock=1 offers every row, a test's.
#include "games/modules.h"

#include "build_profile.h"
#include "code_patch.h"
#include "common.h"
#include "games/games.h"
#include "games/patch_sites.h"
#include "image.h"

#include <windows.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

constexpr unsigned kSelects = 25;   // the character grid's slots (the select index)
constexpr unsigned kPrefixes = 19;  // the characters the costume scan looks for
constexpr unsigned kPageRows = 9;   // the COS rows the panel holds
constexpr unsigned kVariants = 8;   // the most variants a row of the game's may have (Japan 3.1's most is 4)
constexpr unsigned kMostRows = 127; // the game's row count is a signed byte's
constexpr unsigned kRowsOffered = 24; // rows a character's select offers at most (5 of the disc's and 19 save costumes)

constexpr unsigned kSides = 4; // the select's player records, one a column

const Doa3CostumeSites *g_sites;

uint8_t g_sizes[kSelects][kMostRows];    // a select's rows as they are now: one variant each
uint8_t g_ids[kSelects][kMostRows];      // ... their costume ids
uint8_t g_row_tier[kSelects][kMostRows]; // the game's own row each of them came from
uint8_t g_tiers[kSelects];               // the rows the game's own table has
uint8_t g_split[kSelects];               // the rows the select has now
unsigned g_cap = kPageRows;              // rows the select offers at most: the panel's nine, or more with the pages
bool g_show_all;                         // every row, whatever the save has earned (--game-option doa3_costume_unlock=1)

uint8_t u8(uint32_t at) { return *(const uint8_t *)(uintptr_t)at; }

uint32_t u32(uint32_t at)
{
    uint32_t v;
    memcpy(&v, (const void *)(uintptr_t)at, sizeof v);
    return v;
}

uint16_t u16(uint32_t at)
{
    uint16_t v;
    memcpy(&v, (const void *)(uintptr_t)at, sizeof v);
    return v;
}

void put_u8(uint32_t at, uint8_t v) { codepatch::put(at, &v, sizeof v); }

void set_u16(uint32_t at, uint16_t v) { codepatch::put(at, &v, sizeof v); }

void set_u32(uint32_t at, uint32_t v) { codepatch::put(at, &v, sizeof v); }

void put_u32(uint32_t at, uint32_t v) { codepatch::put(at, &v, sizeof v); }

// The rows the select offers now: those of the rows earned, then the save costumes, as many as fit the panel.
unsigned rows_now(unsigned select)
{
    if (g_sites == nullptr || select >= kSelects) return 0;
    const unsigned tiers = g_tiers[select];
    const unsigned prefix = u8(g_sites->select_to_prefix + select);
    if (prefix >= kPrefixes) return g_split[select];
    unsigned earned = u8(g_sites->unlocked + prefix);
    if (g_show_all) earned = tiers; // a test's: every row the disc has, whatever the save has earned
    if (earned > tiers) earned = tiers;
    unsigned split = 0;
    for (unsigned row = 0; row < g_split[select]; row++)
        if (g_row_tier[select][row] < earned) split++;
    const unsigned save = u8(g_sites->save_counts + prefix);
    const unsigned room = split < g_cap ? g_cap - split : 0;
    return split + (save < room ? save : room);
}

} // namespace

// ---- More save costumes a character ---------------------------------------------------------------------------------
// The game's own scan keeps a character's first seven save costumes: its slot table is 19 rows of seven. Our scan reads
// the same folder (the title's TDATA folder) and keeps up to kMostSave a character, and the model loader is wrapped: a
// save costume's two files are lent to the name table, two slots a player, and the game's own load does the rest.
constexpr uint32_t kPrefixesTable = 0x00302C58; // the 19 character prefixes the scan looks for, a pointer each
constexpr uint32_t kSlotTable = 0x005B1E58;     // 19 x 7 dwords: a costume's .cat (low word) and .xpr (high), 0x8000 | name
constexpr uint32_t kNameTable = 0x005B2140;     // 256 names, 16 bytes each
constexpr uint32_t kSaveCounts = 0x005B3174;    // 19 bytes: the save costumes found, a character
constexpr uint32_t kScan = 0x00086AD0;          // the game's scan of the folder (no arguments)
constexpr uint32_t kScanCall = 0x000874DE;      // its only call
constexpr uint32_t kModelLoad = 0x00086060;     // the model loader: id in AL, select in CL, player on the stack
constexpr uint32_t kModelLoadCall = 0x0008558C; // its only call
constexpr unsigned kLoanBase = 0xF8;            // name slots lent to the players: two each
constexpr unsigned kMostSave = 24;              // the most save costumes a character keeps (ids 0x40 to 0x57)

struct Doa3SaveCostume {
    char cat[16];
    char xpr[16];
};
Doa3SaveCostume g_doa3_save[kPrefixes][kMostSave];
uint8_t g_doa3_save_count[kPrefixes];
uint32_t g_doa3_scan = kScan;
uint32_t g_doa3_model_load = kModelLoad;
uint32_t g_doa3_model_id;

// ---- The row numbers -----------------------------------------------------------------------------------------------
// The game draws a row's number with one digit sprite: "COS." and (row + 1) % 10. Past nine rows a page needs two, so
// the code that draws that one digit is replaced: the number is the row's place in the whole list, one or two digits,
// drawn with the game's own sprite (the record at kDigit, its sprite index + the digit) at the row's own origin.
constexpr uint32_t kDigit = 0x0029BC0C;     // the sprite record slot the digits are drawn from (its first dword + digit)
constexpr uint32_t kOriginX = 0x005B12E8;   // the draw's x (u16), the row's own before the number is drawn
constexpr uint32_t kSpriteDraw = 0x0006DF00; // a sprite record drawn: its address in EAX, 0 pushed
constexpr uint32_t kDigitsSite = 0x000D1A99; // mov eax, edi; cdq; mov ebx, 10 - where the row's number is worked out
const uint8_t kDigitsSiteBytes[5] = {0x8B, 0xC7, 0x99, 0xBB, 0x0A};
// The game's own code from there, which the thunk does itself: idiv ebx (the digit in edx), the sprite record's base
// saved in esi, its index set to base + digit and drawn, the loop's row count and side read back, cmp edi, eax. The
// thunk draws the number with the sprite itself, so it takes up where the game's own draw has finished: esi restored.
constexpr uint32_t kDigitsBack = 0x000D1AD2; // mov esi, [esp+0x10]: the loop's own next step, its check's flags kept
constexpr uint32_t kDrawRowsSite = 0x000D1903; // the draw's own call of the row total: the rows it draws
uint32_t g_doa3_rows_result;
uint32_t g_doa3_sprite_draw = kSpriteDraw;
uint32_t g_doa3_digits_back = kDigitsBack;

// ---- The pages -----------------------------------------------------------------------------------------------------
// A player's record keeps its active selection in +0x16 and each selection's row in [+0x16], a signed byte: the draw
// reads the row the cursor stands on the same way. These are named by the thunks' inline assembly, which takes C names:
// the game's own draw, what it returned, and the rows moved for it.
uint32_t g_doa3_draw;
uint32_t g_doa3_draw_result;

struct Doa3Shifted {
    uint32_t at;
    uint8_t row;
};
Doa3Shifted g_doa3_shift[kSides];
unsigned g_doa3_shifted;
uint8_t g_doa3_logged_page[kSides] = {0xFF, 0xFF, 0xFF, 0xFF}; // the page each player's list was last logged on
unsigned g_doa3_page_logs; // the page starts logged so far (four at most)

// The row a player's cursor stands on in the whole list: the one this draw moved out of its page. The draw itself sees
// the page's row, so both the number and the page's length are worked out from here. record: the draw's own pointer,
// the player's record + 0x16, its active selection's offset at the record and the row at the player's base + that.
unsigned absolute_row(uint32_t record)
{
    const uint32_t base = record - 0x16;
    const uint32_t at = (uint32_t)((int32_t)base + (int32_t)(int8_t)u8(record));
    for (unsigned i = 0; i < g_doa3_shifted; i++)
        if (g_doa3_shift[i].at == at) return g_doa3_shift[i].row;
    return u8(at);
}

extern "C" void __cdecl doa3_shift_rows(uint32_t context)
{
    g_doa3_shifted = 0;
    for (unsigned side = 0; side < kSides; side++) {
        const uint32_t player = context + 0x10 + side * 0x38;
        if (u8(player + 0x13) == 0 || u32(player + 0x34) != 1) continue; // a record this screen does not draw
        const uint32_t at = (uint32_t)((int32_t)player + (int32_t)(int8_t)u8(player + 0x16));
        const uint8_t row = u8(at);
        if (row < kPageRows) continue; // the first page: as it is
        g_doa3_shift[g_doa3_shifted].at = at;
        g_doa3_shift[g_doa3_shifted].row = row;
        g_doa3_shifted++;
        put_u8(at, (uint8_t)(row - row / kPageRows * kPageRows));
        const uint8_t page = (uint8_t)(row / kPageRows);
        if (g_doa3_logged_page[side] != page) { // once a page, so the log says the pages are reached at all
            g_doa3_logged_page[side] = page;
            logf("doa3 costumes: player %u's cursor stands on row %u: page %u, rows %u to %u", side, row + 1, page + 1,
                 page * kPageRows + 1, page * kPageRows + kPageRows);
        }
    }
}

extern "C" void __cdecl doa3_unshift_rows()
{
    for (unsigned i = 0; i < g_doa3_shifted; i++) put_u8(g_doa3_shift[i].at, g_doa3_shift[i].row);
    g_doa3_shifted = 0;
}

// The rows a select asks for, logged the first time it asks: what the select counts, and where the number came from.
uint8_t g_doa3_asked[kSelects];

// ---- Ein in the roster -----------------------------------------------------------------------------------------------
// The roster the select draws (0x009B76B0) is built at 0x000CCA14: the game walks the characters' table at 0x0029CA60,
// ten bytes a character, nine a column, and skips one whose first byte is 3 or 0xFF. Ein's is 3 (id 8), so he is left
// out; every other character's is a portrait id. The roster holds 16 (edi at 0x000CCA14, cmp eax, 0x10 in each of the
// nine columns), so Ein's place is made by widening both by one: the skip is taken out and 16 becomes 17.
constexpr uint32_t kGrid = 0x000CE8E0;             // the character grid's draw: the roster, count / 2 rows of two
constexpr uint32_t kGridCall = 0x000CE5D0;         // its only call
constexpr uint32_t kRosterSkipSite = 0x000CCB19;   // the ninth column's cmp cl, 3; je: Ein's own
const uint8_t kRosterSkipBytes[5] = {0x80, 0xF9, 0x03, 0x74, 0x16};
constexpr uint32_t kRosterCountSite = 0x000CCA14;  // mov edi, 16: the characters the roster holds
const uint8_t kRosterCountBytes[5] = {0xBF, 0x10, 0x00, 0x00, 0x00};
constexpr uint32_t kRosterColumnsFrom = 0x000CCA30; // the nine columns' own cmp eax, 16
constexpr uint32_t kRosterColumnsTo = 0x000CCB60;
constexpr unsigned kRosterCharacters = 16;          // the places the grid lays out

// Ein's own place in the roster (0x009B76B0): the eighth, where the game would put him, taken from the last place so the
// count the grid lays itself out by does not change. Written before the grid is drawn, and again whenever the select
// asks, for a roster built before the patch above was in place.
uint32_t g_doa3_grid = kGrid;

void doa3_put_ein()
{
    const uint32_t roster = 0x009B76B0, count_at = 0x0029CB14;
    const unsigned count = u32(count_at);
    if (count < 2 || count > 24) return;
    for (unsigned i = 0; i < count; i++)
        if (u8(roster + i) == 8) return; // he is there already
    const unsigned last = u8(roster + count - 1), prefix = u8(0x002FF868 + last);
    const char *name = (const char *)(uintptr_t)u32(kPrefixesTable + 4 * prefix);
    logf("doa3 costumes: the roster's last place is character %u (its files %s): Ein takes it", last,
         name != nullptr && name[0] != '\0' ? name : "unknown");
    for (unsigned i = count - 1; i > 8; i--) put_u8(roster + i, u8(roster + i - 1));
    put_u8(roster + 8, 8);
    logf("doa3 costumes: Ein is put in the roster's eighth place; it still holds %u characters", count);
}

extern "C" __declspec(naked) void doa3_grid_thunk()
{
    __asm {
        pushad
        call doa3_put_ein
        popad
        jmp dword ptr [g_doa3_grid]
    }
}

// The tables the select reads, once, so a character's place in the roster can be found: 25 bytes each, a select's own.
void doa3_log_roster()
{
    static const uint32_t tables[] = {0x009B7688, 0x009B76A4, 0x009B76B0, 0x009B76C4};
    for (uint32_t at : tables) {
        char bytes[25 * 3 + 1] = "";
        for (unsigned i = 0, n = 0; i < 25; i++)
            n += (unsigned)snprintf(bytes + n, sizeof bytes - n, i == 0 ? "%02x" : " %02x", u8(at + i));
        logf("doa3 costumes: the roster at 0x%08x: %s", at, bytes);
    }
    char counts[19 * 3 + 1] = "";
    for (unsigned i = 0, n = 0; i < 19; i++)
        n += (unsigned)snprintf(counts + n, sizeof counts - n, i == 0 ? "%02x" : " %02x", u8(0x0059FB16 + i));
    logf("doa3 costumes: the rows the save has earned, a character: %s", counts);
}

extern "C" unsigned __cdecl doa3_menu_rows(unsigned select)
{
    doa3_put_ein();
    const unsigned rows = rows_now(select);
    static bool roster_logged;
    if (!roster_logged) {
        roster_logged = true;
        doa3_log_roster();
    }
    if (g_sites != nullptr && select < kSelects && g_doa3_asked[select] == 0) {
        g_doa3_asked[select] = 1;
        const unsigned prefix = u8(g_sites->select_to_prefix + select);
        const bool known = prefix < kPrefixes;
        logf("doa3 costumes: select %u asks for %u rows (its disc rows %u earned, its save costumes %u)", select, rows,
             known ? (unsigned)u8(g_sites->unlocked + prefix) : 0, known ? (unsigned)u8(g_sites->save_counts + prefix) : 0);
    }
    return rows;
}

// The select's row total (0x000CD7C0): select in AL, the rows in AL, the rest of EAX as it was (the port's own
// replacement of it keeps those bytes; a caller that reads them sees no change).
extern "C" __declspec(naked) void doa3_menu_total()
{
    __asm {
        movzx edx, al
        mov ecx, eax
        and ecx, 0xFFFFFF00
        push ecx
        push edx
        call doa3_menu_rows
        add esp, 4
        pop ecx
        movzx eax, al
        or eax, ecx
        ret
    }
}

// One digit sprite, at the draw's origin: the game's own call (its record's address in EAX, 0 pushed, the caller's
// stack cleaned).
extern "C" __declspec(naked) void doa3_draw_digit()
{
    __asm {
        push 0
        mov eax, 0x0029BC0C
        call dword ptr [g_doa3_sprite_draw]
        add esp, 4
        ret
    }
}

// A row's number: its place in the whole list, "1" to "9" one digit and "10" on two, the game's sprite either way.
// player: the record the draw is working on (+0x16 is its active selection's offset, its row at [+0x16]); drawn: the
// row as the draw counts it, 1 for the page's first. The cursor's row is the one doa3_shift_rows moved for this draw,
// so its place in the whole list is kept there: on the second page the number is 10, not 1.
extern "C" void __cdecl doa3_draw_number(uint32_t record, uint32_t drawn)
{
    const uint32_t base = u32(kDigit);
    const uint16_t x = u16(kOriginX);
    const unsigned selected = absolute_row(record);
    const unsigned number = selected / kPageRows * kPageRows + drawn;
    if (drawn == 1 && g_doa3_page_logs < 4) { // the page's first row: what the page starts at, and the number it draws
        g_doa3_page_logs++;
        logf("doa3 costumes: a page starts at row %u, its first row numbered %u", selected + 1, number);
    }
    if (number < 10) {
        set_u32(kDigit, base + number);
        doa3_draw_digit();
    } else {
        set_u16(kOriginX, (uint16_t)(x - 1)); // the two digits squeeze into the one digit's box
        set_u32(kDigit, base + number / 10);
        doa3_draw_digit();
        set_u16(kOriginX, (uint16_t)(x - 1 + 7));
        set_u32(kDigit, base + number % 10);
        doa3_draw_digit();
    }
    set_u16(kOriginX, x);
    set_u32(kDigit, base);
}

// The rows the draw itself is given (its call of the row total at 0x000D1903): the page's, from the row the cursor
// stands on. The list's own total, which the row cycle reads, is the whole of it.
extern "C" unsigned __cdecl doa3_page_rows(uint32_t record, uint32_t select)
{
    const unsigned rows = rows_now(select);
    if (rows <= kPageRows || record == 0) return rows;
    const unsigned selected = absolute_row(record);
    const unsigned first = selected / kPageRows * kPageRows;
    if (first >= rows) return rows < kPageRows ? rows : kPageRows;
    const unsigned left = rows - first;
    return left < kPageRows ? left : kPageRows;
}

// That call, wrapped: the select in AL, the player record the draw is on in ESI.
extern "C" __declspec(naked) void doa3_draw_rows_thunk()
{
    __asm {
        pushad
        push eax
        push esi
        call doa3_page_rows
        add esp, 8
        mov dword ptr [g_doa3_rows_result], eax
        popad
        mov eax, dword ptr [g_doa3_rows_result]
        ret
    }
}

// Where the game works the row's number out (0x000D1A99): the number drawn as this list counts it, then the loop's own
// step. The game's frame is untouched: at the site two dwords are on the stack, the sprite's own argument below them,
// which its code leaves there for the add esp, 8 after the draw.
extern "C" __declspec(naked) void doa3_digits_thunk()
{
    __asm {
        pushad
        push edi
        push dword ptr [esp + 0x38]
        call doa3_draw_number
        add esp, 8
        popad
        sub esp, 4
        mov eax, dword ptr [esp + 0x24]
        mov ebp, dword ptr [esp + 0x1c]
        add esp, 8
        cmp edi, eax
        jmp dword ptr [g_doa3_digits_back]
    }
}

// The title's save folder on the host: \Device\Harddisk0\Partition1\TDATA\<title>.
std::wstring doa3_save_folder(uint32_t title)
{
    wchar_t name[9];
    swprintf(name, 9, L"%08X", title);
    return host_full_path(g_cfg.hdd_dir) + L"\\Partition1\\TDATA\\" + name;
}

// A save costume's file name, 15 letters at most, into a name table slot the model loader lends it.
void doa3_loan_name(unsigned slot, const char *name)
{
    char buf[16] = {};
    strncpy(buf, name, sizeof buf - 1);
    codepatch::put(kNameTable + slot * 16, buf, sizeof buf);
}

// The folder's costumes for every character the scan looks for, the first kMostSave of each in name order; then the
// counts the select reads. The game's own scan keeps the seven its table holds, and has already run.
void doa3_scan_saves(uint32_t title)
{
    const std::wstring folder = doa3_save_folder(title);
    unsigned total = 0, characters = 0;
    for (unsigned prefix = 0; prefix < kPrefixes; prefix++) {
        g_doa3_save_count[prefix] = 0;
        if (prefix == 12 || prefix == 16) continue; // the two the scan skips (no character of their own)
        const char *name = (const char *)(uintptr_t)u32(kPrefixesTable + 4 * prefix);
        if (name == nullptr || name[0] == '\0') continue;
        WIN32_FIND_DATAW find;
        const std::wstring pattern = folder + L"\\" + widen(name) + L"??.xpr";
        HANDLE h = FindFirstFileW(pattern.c_str(), &find);
        if (h == INVALID_HANDLE_VALUE) continue;
        std::vector<std::string> found;
        do {
            if (find.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            char narrow[64] = {};
            if (WideCharToMultiByte(CP_ACP, 0, find.cFileName, -1, narrow, sizeof narrow - 1, nullptr, nullptr) == 0)
                continue;
            for (char &c : narrow)
                if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            const size_t len = strlen(narrow), base = strlen(name);
            if (len != base + 6 || strncmp(narrow, name, base) != 0 || strcmp(narrow + len - 4, ".xpr") != 0) continue;
            std::string stem(narrow, len - 4);
            if (GetFileAttributesW((folder + L"\\" + widen(stem + ".cat")).c_str()) == INVALID_FILE_ATTRIBUTES) continue;
            found.push_back(stem);
        } while (FindNextFileW(h, &find));
        FindClose(h);
        std::sort(found.begin(), found.end());
        for (const std::string &stem : found) {
            if (g_doa3_save_count[prefix] == kMostSave) break;
            Doa3SaveCostume &c = g_doa3_save[prefix][g_doa3_save_count[prefix]++];
            strncpy(c.cat, (stem + ".cat").c_str(), sizeof c.cat - 1);
            strncpy(c.xpr, (stem + ".xpr").c_str(), sizeof c.xpr - 1);
            total++;
        }
        if (g_doa3_save_count[prefix] != 0) characters++;
    }
    for (unsigned prefix = 0; prefix < kPrefixes; prefix++) put_u8(kSaveCounts + prefix, g_doa3_save_count[prefix]);
    logf("doa3 costumes: the save folder has %u costumes for %u characters (the game's own scan keeps seven)", total,
         characters);
}

// After the game's own scan: ours, for the title whose folder it reads.
extern "C" void __cdecl doa3_scan_after()
{
    if (g_sites != nullptr) doa3_scan_saves(g_sites->title_id);
    doa3_put_ein();
}

// The game's scan, then ours: the counts it writes are the seven its table holds.
extern "C" __declspec(naked) void doa3_scan_thunk()
{
    __asm {
        pushad
        call dword ptr [g_doa3_scan]
        call doa3_scan_after
        popad
        ret
    }
}

// A save costume's id, for the model loader: the costume is lent name slots of the player's, the game's slot table is
// pointed at them, and the id the game's own load is given is that table's entry for the player. A disc costume, or one
// our scan did not find, is left as it is.
extern "C" unsigned __cdecl doa3_save_id(unsigned id, unsigned select, unsigned player)
{
    if (id < 0x40 || select >= kSelects) return id;
    const unsigned prefix = u8(0x002FF868 + select);
    const unsigned slot = id - 0x40;
    if (prefix >= kPrefixes || slot >= g_doa3_save_count[prefix]) return id;
    const unsigned p = player & 3;
    const unsigned cat_slot = kLoanBase + p * 2, xpr_slot = cat_slot + 1;
    doa3_loan_name(cat_slot, g_doa3_save[prefix][slot].cat);
    doa3_loan_name(xpr_slot, g_doa3_save[prefix][slot].xpr);
    set_u32(kSlotTable + 4 * (prefix * 7 + p), (0x8000u | xpr_slot) << 16 | (0x8000u | cat_slot));
    return 0x40 + p;
}

extern "C" __declspec(naked) void doa3_model_thunk()
{
    __asm {
        pushad
        movzx eax, al
        movzx ecx, cl
        push dword ptr [esp + 0x24]
        push ecx
        push eax
        call doa3_save_id
        add esp, 0xc
        mov dword ptr [g_doa3_model_id], eax
        popad
        movzx eax, byte ptr [g_doa3_model_id]
        jmp dword ptr [g_doa3_model_load]
    }
}

// The costume list's draw, wrapped: the rows of the page the cursor is on, then put back as they were.
extern "C" __declspec(naked) void doa3_draw_thunk()
{
    __asm {
        mov eax, dword ptr [esp + 4]
        mov ecx, dword ptr [esp + 8]
        pushad
        push edx
        call doa3_shift_rows
        add esp, 4
        popad
        push ecx
        push eax
        call dword ptr [g_doa3_draw]
        add esp, 8
        mov dword ptr [g_doa3_draw_result], eax
        pushad
        call doa3_unshift_rows
        popad
        mov eax, dword ptr [g_doa3_draw_result]
        ret
    }
}

void install_doa3_costumes(const Doa3CostumeSites &sites, uint32_t text_va, uint32_t text_size)
{
    std::wstring given;
    const bool split_on = game_option("doa3_costume_split", given) && given == L"1";
    logf("doa3 costumes: the variants stay in their rows (%s)",
         split_on ? "one row a costume: --game-option doa3_costume_split=1" : "--game-option doa3_costume_split=1 splits them");

    // Every select's tables as described, before any of them is changed: a build whose tables differ is left alone.
    unsigned looked = 0, wrong = 0;
    for (unsigned select = 0; select < kSelects; select++) {
        const unsigned rows = u8(sites.disc_rows + select);
        if (rows == 0) continue; // no disc costumes of its own (a slot the game does not fill)
        looked++;
        const uint32_t sizes_at = u32(sites.group_sizes + 4 * select);
        const uint32_t ids_at = u32(sites.disc_ids + 4 * select);
        bool shape = rows <= kMostRows && in_xbe_image(sizes_at) && in_xbe_image(ids_at);
        unsigned sum = 0;
        for (unsigned row = 0; shape && row < rows; row++) {
            const unsigned variants = u8(sizes_at + row);
            if (variants < 1 || variants > kVariants) shape = false;
            sum += variants;
        }
        if (!shape) {
            logf("doa3 costumes: select %u's rows are not as expected (rows %u, sizes 0x%08x, ids 0x%08x): nothing changed",
                 select, rows, sizes_at, ids_at);
            wrong++;
            continue;
        }
        char sizes[4 * kMostRows + 1] = "";
        for (unsigned row = 0, at = 0; row < rows && at + 4 < sizeof sizes; row++)
            at += (unsigned)snprintf(sizes + at, sizeof sizes - at, row == 0 ? "%u" : " %u", u8(sizes_at + row));
        logf("doa3 costumes: select %u: %u rows [%s], %u costumes, at sizes 0x%08x ids 0x%08x", select, rows, sizes, sum,
             sizes_at, ids_at);
    }
    if (wrong != 0 || looked == 0) {
        logf("doa3 costumes: the tables are not this build's (%u of %u selects read as described): the select is left as it is",
             looked - wrong, looked);
        return;
    }

    std::wstring unlock;
    if (game_option("doa3_costume_unlock", unlock) && unlock == L"1") {
        g_show_all = true;
        logf("doa3 costumes: every row is offered, whatever the save has earned (--game-option doa3_costume_unlock=1)");
    }

    // The pages: the game's own draw is wrapped at each of its calls, so the rows shown are those of the page the
    // cursor is on. Without a call found, the select keeps its nine rows.
    unsigned wrapped = 0;
    std::wstring pages;
    const bool want_pages = !game_option("doa3_costume_pages", pages) || pages != L"0";
    if (want_pages && text_va != 0 && text_size != 0) {
        for (uint32_t at = text_va; at + 5 <= text_va + text_size; at++) {
            if (*(const uint8_t *)(uintptr_t)at != 0xE8) continue;
            if (!codepatch::is_call(at, sites.draw)) continue;
            codepatch::branch(at, 0xE8, (const void *)&doa3_draw_thunk);
            wrapped++;
        }
        if (wrapped != 0) {
            if (codepatch::is_call(kDrawRowsSite, sites.menu_total)) {
                codepatch::branch(kDrawRowsSite, 0xE8, (const void *)&doa3_draw_rows_thunk);
                logf("doa3 costumes: the draw is given the page's rows (0x%08x)", kDrawRowsSite);
            } else {
                logf("doa3 costumes: the draw's call of the row total at 0x%08x is not as expected: it draws every row",
                     kDrawRowsSite);
            }
            if (codepatch::is(kDigitsSite, kDigitsSiteBytes, sizeof kDigitsSiteBytes)) {
                codepatch::branch(kDigitsSite, 0xE9, (const void *)&doa3_digits_thunk);
                logf("doa3 costumes: a row's number is its place in the whole list, one or two digits (0x%08x)", kDigitsSite);
            } else {
                const uint8_t *found = (const uint8_t *)(uintptr_t)kDigitsSite;
                logf("doa3 costumes: the number's code at 0x%08x is not as expected (found %02x %02x %02x %02x %02x): the "
                     "rows count 1 to 9 on a page",
                     kDigitsSite, found[0], found[1], found[2], found[3], found[4]);
            }
            g_doa3_draw = sites.draw;
            g_cap = kRowsOffered;
            std::wstring most;
            if (game_option("doa3_costume_max", most)) {
                const int n = _wtoi(most.c_str());
                if (n >= (int)kPageRows && n < (int)kMostRows) g_cap = (unsigned)n;
            }
            logf("doa3 costumes: the select scrolls past its nine rows: %u call(s) of its draw (0x%08x) wrapped, %u rows at "
                 "most",
                 wrapped, sites.draw, g_cap);
        } else {
            logf("doa3 costumes: no call of the select's draw (0x%08x) was found: the select keeps its nine rows", sites.draw);
        }
    } else if (!want_pages) {
        logf("doa3 costumes: the select keeps its nine rows (--game-option doa3_costume_pages=0)");
    }

    // Each row of more than one variant becomes a row a variant.
    unsigned changed = 0, dropped = 0;
    for (unsigned select = 0; select < kSelects; select++) {
        const unsigned rows = u8(sites.disc_rows + select);
        g_tiers[select] = (uint8_t)rows;
        g_split[select] = 0;
        if (rows == 0) continue;
        const uint32_t sizes_at = u32(sites.group_sizes + 4 * select);
        const uint32_t ids_at = u32(sites.disc_ids + 4 * select);
        if (!split_on) { // the game's own rows, a variant group each
            g_split[select] = (uint8_t)rows;
            for (unsigned row = 0; row < rows; row++) g_row_tier[select][row] = (uint8_t)row;
            continue;
        }
        unsigned split = 0, base = 0;
        for (unsigned row = 0; row < rows; row++) {
            const unsigned variants = u8(sizes_at + row);
            for (unsigned variant = 0; variant < variants; variant++) {
                if (split == g_cap) {
                    dropped++;
                    continue;
                }
                g_sizes[select][split] = 1;
                g_ids[select][split] = u8(ids_at + base + variant);
                g_row_tier[select][split] = (uint8_t)row;
                split++;
            }
            base += variants;
        }
        g_split[select] = (uint8_t)split;
        if (split == rows) continue; // no row of its has a variant to split
        put_u8(sites.disc_rows + select, (uint8_t)split);
        put_u32(sites.group_sizes + 4 * select, (uint32_t)(uintptr_t)g_sizes[select]);
        put_u32(sites.disc_ids + 4 * select, (uint32_t)(uintptr_t)g_ids[select]);
        changed++;
        char sizes[4 * kMostRows + 1] = "";
        for (unsigned row = 0, at = 0; row < rows && at + 4 < sizeof sizes; row++)
            at += (unsigned)snprintf(sizes + at, sizeof sizes - at, row == 0 ? "%u" : " %u", u8(sizes_at + row));
        logf("doa3 costumes: select %u: %u rows [%s] are %u rows, a costume each", select, rows, sizes, split);
    }
    if (split_on && changed == 0) logf("doa3 costumes: no row of the select has a variant to split: nothing changed");
    if (dropped != 0)
        logf("doa3 costumes: %u costumes past the %u rows offered are not listed", dropped, g_cap);

    g_sites = &sites;

    // More save costumes a character: the game's scan is followed by ours, and the model loader's id goes through the
    // table ours fills. A build whose calls are not where they are expected keeps the game's seven.
    if (codepatch::is_call(kScanCall, kScan) && codepatch::is_call(kModelLoadCall, kModelLoad)) {
        codepatch::branch(kScanCall, 0xE8, (const void *)&doa3_scan_thunk);
        codepatch::branch(kModelLoadCall, 0xE8, (const void *)&doa3_model_thunk);
        logf("doa3 costumes: a character may list up to %u save costumes (0x%08x, 0x%08x)", kMostSave, kScanCall,
             kModelLoadCall);
    } else {
        logf("doa3 costumes: the scan and the model loader are not where they are expected (0x%08x, 0x%08x): the save "
             "costumes stay the game's seven",
             kScanCall, kModelLoadCall);
    }

    // Ein: the roster's own skip of him taken out. Its places stay as they are - the grid lays out count / 2 rows of
    // two, so a seventeenth character has nowhere to be drawn - and his place is taken from the roster's last one.
    if (codepatch::is(kRosterSkipSite, kRosterSkipBytes, sizeof kRosterSkipBytes)) {
        const uint8_t skip[5] = {0x90, 0x90, 0x90, 0x90, 0x90};
        codepatch::put(kRosterSkipSite, skip, sizeof skip);
        logf("doa3 costumes: the roster no longer skips Ein (0x%08x), and he takes the last of its %u places", kRosterSkipSite,
             kRosterCharacters);
    } else {
        logf("doa3 costumes: the roster's build is not as expected at 0x%08x (found %02x %02x %02x %02x %02x): Ein stays "
             "out",
             kRosterSkipSite, ((const uint8_t *)(uintptr_t)kRosterSkipSite)[0], ((const uint8_t *)(uintptr_t)kRosterSkipSite)[1],
             ((const uint8_t *)(uintptr_t)kRosterSkipSite)[2], ((const uint8_t *)(uintptr_t)kRosterSkipSite)[3],
             ((const uint8_t *)(uintptr_t)kRosterSkipSite)[4]);
    }

    if (codepatch::is_call(kGridCall, kGrid)) {
        codepatch::branch(kGridCall, 0xE8, (const void *)&doa3_grid_thunk);
        logf("doa3 costumes: Ein is put in the roster before the grid is drawn (0x%08x, 0x%08x)", kGridCall, kGrid);
    } else {
        logf("doa3 costumes: the grid's draw is not where it is expected (0x%08x): Ein is put in the roster when the "
             "select asks for its rows instead",
             kGridCall);
    }

    codepatch::branch(sites.menu_total, 0xE9, (const void *)&doa3_menu_total);
    logf("doa3 costumes: %u characters read; %s", looked,
         split_on ? "each variant a row of its own (--game-option doa3_costume_split=1)"
                  : "the disc's rows are kept as they are, a variant group a row");
}
