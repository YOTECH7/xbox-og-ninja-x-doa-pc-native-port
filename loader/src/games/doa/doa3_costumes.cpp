// Dead or Alive 3's costume select: every disc costume in a COS row of its own (Japan 3.1).
//
// The select keeps a character's disc costumes in rows of 1 to 3 variants: a row is drawn once, and the variant is the
// button that confirms (A, X, Y; colour swaps). This splits them, so each variant is a row of its own, as many as the
// panel holds (nine). It is a data patch made before the game's code runs: the tables rewritten are the game's own,
// and its row, pick and lookup code needs no change, as the rows it is given are all of one variant.
//
// The tables (kDoa3CostumesJp, games/patch_sites.h; addresses of the Japan 3.1 disc, from the DOA3 port's notes on its
// select screen, project/docs of NoRain211/Shizzo3 - no code of theirs is used here):
//   0x0029C70C  u8 per select index (25): the disc's rows for that character
//   0x0029C790  u32 per select index: pointer to the u8 size of each of those rows (1-3 variants)
//   0x0029C728  u32 per select index: pointer to the u8 costume ids, a row's variants one after another
//   0x0029C660  u32 per select index: how many ids that table holds (the sizes' sum: checked before anything changes)
//   0x0059FB16  u8 per character prefix (19): the rows the player has earned
//   0x002FF868  u8 per select index: its character prefix's index
//   0x005B3174  u8 per character prefix (19): its save costumes, as the scan counts them
//   0x000CD7C0  the select's row total: min(earned, rows) + min(save costumes, 9 - rows), rows in AL, select in AL
//
// Each select that has a row of more than one variant gets a table of its own (one variant a row, the ids in the same
// order), its new row count, and the row total counted from the rows earned and the save costumes as the game's is.
// Anything that does not look as described - another build, a table moved - is left as it is, and the log says what was
// found: the game then runs exactly as it did. --game-option doa3_costume_split=0 keeps the game's rows too.
#include "games/modules.h"

#include "build_profile.h"
#include "code_patch.h"
#include "common.h"
#include "games/games.h"
#include "games/patch_sites.h"
#include "image.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

namespace {

constexpr unsigned kSelects = 25;   // the character grid's slots (the select index)
constexpr unsigned kPrefixes = 19;  // the characters the costume scan looks for
constexpr unsigned kRows = 9;       // the COS rows the panel holds
constexpr unsigned kVariants = 3;   // the most variants a row of the game's has

const Doa3CostumeSites *g_sites;

uint8_t g_sizes[kSelects][kRows];    // a select's rows as they are now: one variant each
uint8_t g_ids[kSelects][kRows];      // ... their costume ids
uint8_t g_row_tier[kSelects][kRows]; // the game's own row each of them came from
uint8_t g_tiers[kSelects];           // the rows the game's own table has
uint8_t g_split[kSelects];           // the rows the select has now

uint8_t u8(uint32_t at) { return *(const uint8_t *)(uintptr_t)at; }

uint32_t u32(uint32_t at)
{
    uint32_t v;
    memcpy(&v, (const void *)(uintptr_t)at, sizeof v);
    return v;
}

void put_u8(uint32_t at, uint8_t v) { codepatch::put(at, &v, sizeof v); }

void put_u32(uint32_t at, uint32_t v) { codepatch::put(at, &v, sizeof v); }

// The rows the select offers now: those of the rows earned, then the save costumes, as many as fit the panel.
unsigned rows_now(unsigned select)
{
    if (g_sites == nullptr || select >= kSelects) return 0;
    const unsigned tiers = g_tiers[select];
    const unsigned prefix = u8(g_sites->select_to_prefix + select);
    if (prefix >= kPrefixes) return g_split[select];
    unsigned earned = u8(g_sites->unlocked + prefix);
    if (earned > tiers) earned = tiers;
    unsigned split = 0;
    for (unsigned row = 0; row < g_split[select]; row++)
        if (g_row_tier[select][row] < earned) split++;
    const unsigned save = u8(g_sites->save_counts + prefix);
    const unsigned room = split < kRows ? kRows - split : 0;
    return split + (save < room ? save : room);
}

} // namespace

extern "C" unsigned __cdecl doa3_menu_rows(unsigned select) { return rows_now(select); }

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

void install_doa3_costumes(const Doa3CostumeSites &sites)
{
    std::wstring given;
    if (game_option("doa3_costume_split", given) && given == L"0") {
        logf("doa3 costumes: the select's rows are the game's own (--game-option doa3_costume_split=0)");
        return;
    }

    // Every select's tables as described, before any of them is changed: a build whose tables differ is left alone.
    unsigned looked = 0, wrong = 0, ambiguous = 0;
    for (unsigned select = 0; select < kSelects; select++) {
        const unsigned rows = u8(sites.disc_rows + select);
        if (rows == 0) continue; // no disc costumes of its own (a slot the game does not fill)
        looked++;
        const uint32_t sizes_at = u32(sites.group_sizes + 4 * select);
        const uint32_t ids_at = u32(sites.disc_ids + 4 * select);
        const uint32_t count = u32(sites.id_counts + 4 * select);
        bool shape = rows <= kRows && in_xbe_image(sizes_at) && in_xbe_image(ids_at);
        unsigned sum = 0, three = 0;
        for (unsigned row = 0; shape && row < rows; row++) {
            const unsigned variants = u8(sizes_at + row);
            if (variants < 1 || variants > kVariants) shape = false;
            sum += variants;
            three += (variants == kVariants) ? 1u : 0u;
        }
        if (!shape || count != sum) {
            if (wrong++ == 0)
                logf("doa3 costumes: select %u's table is not as expected (rows %u, sizes 0x%08x, ids 0x%08x, ids counted %u, "
                     "sizes' sum %u): nothing changed",
                     select, rows, sizes_at, ids_at, count, sum);
            continue;
        }
        // Three variants a row and no other: the ids' count is the same whether a row's ids are kept together or three
        // a row, so where they sit cannot be told, and this select is left as it is rather than guessed at.
        if (three == rows) ambiguous++;
    }
    if (wrong != 0 || looked == 0) {
        logf("doa3 costumes: the tables are not this build's (%u of %u selects read as described): the select is left as it is",
             looked - wrong, looked);
        return;
    }
    if (ambiguous == looked) {
        logf("doa3 costumes: every row of every select has three variants: where a row's ids sit cannot be told from the "
             "tables, so nothing is changed");
        return;
    }

    // Each row of more than one variant becomes a row a variant, up to the nine the panel holds.
    unsigned changed = 0, dropped = 0;
    for (unsigned select = 0; select < kSelects; select++) {
        const unsigned rows = u8(sites.disc_rows + select);
        g_tiers[select] = (uint8_t)rows;
        g_split[select] = 0;
        if (rows == 0) continue;
        const uint32_t sizes_at = u32(sites.group_sizes + 4 * select);
        const uint32_t ids_at = u32(sites.disc_ids + 4 * select);
        unsigned split = 0, base = 0;
        for (unsigned row = 0; row < rows; row++) {
            const unsigned variants = u8(sizes_at + row);
            for (unsigned variant = 0; variant < variants; variant++) {
                if (split == kRows) {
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
        put_u32(sites.id_counts + 4 * select, split);
        changed++;
        char sizes[4 * kRows + 1] = "";
        for (unsigned row = 0, at = 0; row < rows && at + 4 < sizeof sizes; row++)
            at += (unsigned)snprintf(sizes + at, sizeof sizes - at, row == 0 ? "%u" : " %u", u8(sizes_at + row));
        logf("doa3 costumes: select %u: %u rows [%s] are %u rows, a costume each", select, rows, sizes, split);
    }
    if (changed == 0) {
        logf("doa3 costumes: no row of the select has a variant to split: nothing changed");
        return;
    }
    if (dropped != 0)
        logf("doa3 costumes: %u costumes past the panel's nine rows are not offered", dropped);

    g_sites = &sites;
    codepatch::branch(sites.menu_total, 0xE9, (const void *)&doa3_menu_total);
    logf("doa3 costumes: %u of %u characters list a row a costume, and the select counts them as it counted its own "
         "(0x%08x)",
         changed, looked, sites.menu_total);
}
