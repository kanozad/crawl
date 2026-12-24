/**
 * @file
 * @brief Command line export and editing of saved characters.
 *
 * The save is loaded and written by the normal game code, so this never needs
 * to know the save format. Importing only changes the fields that are present
 * in the input file.
**/

#include "AppHdr.h"

#include "save-edit.h"

#include <cmath>

#include "end.h"
#include "env.h"
#include "files.h"
#include "god-abil.h"
#include "item-name.h"
#include "item-prop.h"
#include "invent.h"
#include "items.h"
#include "json.h"
#include "json-wrapper.h"
#include "known-items.h"
#include "libutil.h"
#include "makeitem.h"
#include "mutation.h"
#include "player.h"
#include "player-equip.h"
#include "player-save-info.h"
#include "player-stats.h"
#include "prompt.h"
#include "religion.h"
#include "skills.h"
#include "species.h"
#include "spl-book.h"
#include "spl-util.h"
#include "state.h"
#include "stringutil.h"
#include "syscalls.h"
#include "version.h"
#include "wiz-you.h"

static string edit_name, edit_command, edit_file;

void set_character_edit(const string &name, const string &command,
                        const string &file)
{
    edit_name = name;
    edit_command = command;
    edit_file = file;
}

bool character_edit_requested()
{
    return !edit_name.empty();
}

string character_edit_filename()
{
    return get_save_filename(edit_name);
}

NORETURN static void _die(const string &message)
{
    // Drop any uncommitted changes, leaving the save as it was.
    if (you.save)
    {
        you.save->abort();
        delete you.save;
        you.save = nullptr;
    }
    crawl_state.need_save = false;
    // end() doesn't show messages in headless mode, so print it ourselves.
    fprintf(stderr, "Error: %s\n", message.c_str());
    end(1);
}

/**
 * Refuse anything the normal load would ask the player about: with nobody to
 * answer, we must not risk upgrading or deleting a save.
 */
void check_character_edit_save()
{
    for (const player_save_info &p : find_all_saved_characters())
    {
        if (get_save_filename(p.name) != get_save_filename(edit_name))
            continue;
        if (!p.save_loadable)
            _die("That save is from an incompatible version of the game.");
        if (p.prev_save_version != Version::Long)
        {
            fprintf(stderr, "Warning: this save was written by version %s; "
                            "editing it upgrades it to %s.\n",
                    p.prev_save_version.c_str(), Version::Long);
        }
        crawl_state.type = p.saved_game_type;
        return;
    }
    _die("No saved character named '" + edit_name + "' (or it is in use).");
}

// Gear and consumables are lettered separately.
static const char *_category(int index)
{
    return index < MAX_GEAR ? "gear" : "consumable";
}

static string _letter(int index)
{
    return string(1, index_to_letter(index % MAX_GEAR));
}

static JsonNode *_string_array(const vector<string> &strings)
{
    JsonNode *array = json_mkarray();
    for (const string &s : strings)
        json_append_element(array, json_mkstring(s));
    return array;
}

// Names the editor can offer for each kind of field.
static JsonNode *_options()
{
    vector<string> gods, muts, spells, runes;

    for (int i = 0; i < NUM_GODS; ++i)
    {
        const god_type god = static_cast<god_type>(i);
        if (god == GOD_NO_GOD || !god_name(god).empty())
            gods.push_back(god_name(god));
    }
    for (int i = 0; i < NUM_MUTATIONS; ++i)
        if (const char *name = mutation_name(static_cast<mutation_type>(i)))
            muts.push_back(name);
    for (int i = 0; i < NUM_SPELLS; ++i)
    {
        const spell_type spell = static_cast<spell_type>(i);
        if (is_valid_spell(spell) && is_player_spell(spell))
            spells.push_back(spell_title(spell));
    }
    for (int i = 0; i < NUM_RUNE_TYPES; ++i)
        runes.push_back(rune_type_name(i));

    JsonNode *options = json_mkobject();
    json_append_member(options, "gods", _string_array(gods));
    json_append_member(options, "mutations", _string_array(muts));
    json_append_member(options, "spells", _string_array(spells));
    json_append_member(options, "runes", _string_array(runes));
    return options;
}

static void _export()
{
    JsonWrapper json(json_mkobject());

    const auto add_string = [&](const char *key, const string &value)
    {
        json_append_member(json.node, key, json_mkstring(value));
    };
    const auto add_number = [&](const char *key, int value)
    {
        json_append_member(json.node, key, json_mknumber(value));
    };

    add_string("name", you.your_name);
    add_string("species", species::name(you.species));
    add_string("background", you.chr_class_name);

    add_number("xl", you.experience_level);
    add_number("max_xl", you.get_max_xl());
    add_number("hp", you.hp);
    add_number("hp_max", you.hp_max);
    add_number("hp_max_bonus", you.hp_max_adj_perm);
    add_number("mp", you.magic_points);
    add_number("mp_max", you.max_magic_points);
    add_number("mp_max_bonus", you.mp_max_adj);
    add_number("str", you.base_stats[STAT_STR]);
    add_number("int", you.base_stats[STAT_INT]);
    add_number("dex", you.base_stats[STAT_DEX]);
    add_number("gold", you.gold);
    add_string("god", god_name(you.religion));
    add_number("piety", you.raw_piety);

    JsonNode *skills = json_mkobject();
    for (skill_type sk = SK_FIRST_SKILL; sk < NUM_SKILLS; ++sk)
    {
        if (is_removed_skill(sk) || is_useless_skill(sk))
            continue;
        json_append_member(skills, skill_name(sk),
                           json_mknumber(you.skill(sk, 10, true) * 0.1));
    }
    json_append_member(json.node, "skills", skills);

    JsonNode *mutations = json_mkobject();
    for (int i = 0; i < NUM_MUTATIONS; ++i)
    {
        const mutation_type mut = static_cast<mutation_type>(i);
        const char *name = mutation_name(mut);
        if (name && you.mutation[i])
            json_append_member(mutations, name, json_mknumber(you.mutation[i]));
    }
    json_append_member(json.node, "mutations", mutations);

    vector<string> spells, runes;
    for (spell_type spell : you.spells)
        if (spell != SPELL_NO_SPELL)
            spells.push_back(spell_title(spell));
    for (int i = 0; i < NUM_RUNE_TYPES; ++i)
        if (you.runes[i])
            runes.push_back(rune_type_name(i));
    json_append_member(json.node, "spells", _string_array(spells));
    json_append_member(json.node, "runes", _string_array(runes));

    JsonNode *inventory = json_mkarray();
    for (const item_def &item : you.inv)
    {
        if (!item.defined())
            continue;
        JsonNode *entry = json_mkobject();
        json_append_member(entry, "category",
                           json_mkstring(_category(item.link)));
        json_append_member(entry, "slot", json_mkstring(_letter(item.link)));
        json_append_member(entry, "name",
                           json_mkstring(item.name(DESC_PLAIN, false, true)));
        json_append_member(entry, "quantity", json_mknumber(item.quantity));
        json_append_member(entry, "plus", json_mknumber(item.plus));
        json_append_member(entry, "inscription",
                           json_mkstring(item.inscription));
        json_append_member(entry, "equipped",
                           json_mkbool(item_is_equipped(item)));
        json_append_element(inventory, entry);
    }
    json_append_member(json.node, "inventory", inventory);
    json_append_member(json.node, "options", _options());

    FILE *f = fopen_u(edit_file.c_str(), "w");
    if (!f)
        _die("Can't open '" + edit_file + "' for writing.");
    const string out = json.to_string();
    const bool written = fwrite(out.data(), 1, out.size(), f) == out.size();
    if (fclose(f) || !written)
        _die("Error writing '" + edit_file + "'.");
}

static int _int_value(const JsonNode *node, const string &what,
                      int low, int high)
{
    if (node->tag != JSON_NUMBER || node->number_ != floor(node->number_)
        || node->number_ < low || node->number_ > high)
    {
        _die(make_stringf("%s must be a whole number from %d to %d.",
                          what.c_str(), low, high));
    }
    return static_cast<int>(node->number_);
}

static string _string_value(const JsonNode *node, const string &what)
{
    if (node->tag != JSON_STRING)
        _die(what + " must be a string.");
    return node->string_;
}

static void _require(const JsonNode *node, JsonTag tag, const string &what)
{
    if (node->tag != tag)
        _die(what + " has the wrong JSON type.");
}

static skill_type _skill_by_name(const string &name)
{
    for (skill_type sk = SK_FIRST_SKILL; sk < NUM_SKILLS; ++sk)
        if (!is_removed_skill(sk) && name == skill_name(sk))
            return sk;
    _die("Unknown skill: " + name);
}

static mutation_type _mutation_by_name(const string &name)
{
    for (int i = 0; i < NUM_MUTATIONS; ++i)
    {
        const mutation_type mut = static_cast<mutation_type>(i);
        const char *mut_name = mutation_name(mut);
        if (mut_name && name == mut_name)
            return mut;
    }
    _die("Unknown mutation: " + name);
}

static spell_type _spell_by_title(const string &name)
{
    const spell_type spell = spell_by_name(name);
    if (spell == SPELL_NO_SPELL || !is_player_spell(spell))
        _die("Unknown spell: " + name);
    return spell;
}

static void _set_skills(const JsonNode *skills)
{
    _require(skills, JSON_OBJECT, "skills");
    JsonNode *node;
    json_foreach(node, skills)
    {
        const skill_type sk = _skill_by_name(node->key);
        if (is_useless_skill(sk))
            _die(string("This character can't use ") + node->key + ".");
        if (node->tag != JSON_NUMBER || node->number_ < 0
            || node->number_ > 27)
        {
            _die(string(node->key) + " must be from 0 to 27.");
        }
        set_skill_level(sk, node->number_);
    }
}

static void _set_god(const string &name)
{
    god_type god = NUM_GODS;
    for (int i = 0; i < NUM_GODS; ++i)
        if (name == god_name(static_cast<god_type>(i)))
            god = static_cast<god_type>(i);
    if (god == NUM_GODS)
        _die("Unknown god: " + name);

    if (god == you.religion)
        return;

    const god_type old_god = you.religion;
    if (god == GOD_NO_GOD)
        excommunication();
    else
    {
        if (you.has_mutation(MUT_FORLORN))
            _die("This species can't worship a god.");
        if (god == GOD_GOZAG)
            you.set_gold(max(you.gold, gozag_service_fee()));
        join_religion(god);
    }
    // Editing shouldn't bring the wrath of the god left behind.
    if (old_god != GOD_NO_GOD)
        you.penance[old_god] = 0;
}

// Levels are targets: add or remove mutations until the character has them.
static void _set_mutations(const JsonNode *mutations)
{
    _require(mutations, JSON_OBJECT, "mutations");
    JsonNode *node;
    json_foreach(node, mutations)
    {
        const mutation_type mut = _mutation_by_name(node->key);
        const int target = _int_value(node, node->key, 0,
                                      mutation_max_levels(mut));
        while (you.mutation[mut] != target)
        {
            const int before = you.mutation[mut];
            if (before < target)
                mutate(mut, "save editor", false, true, true);
            else
                delete_mutation(mut, "save editor", false, true, true);
            if (you.mutation[mut] == before)
            {
                _die(string("Couldn't change mutation: ") + node->key
                     + " (innate and conflicting mutations can't be edited).");
            }
        }
    }
}

// The list replaces the memorised spells.
static void _set_spells(const JsonNode *spells)
{
    _require(spells, JSON_ARRAY, "spells");
    set<spell_type> wanted;
    JsonNode *node;
    json_foreach(node, spells)
        wanted.insert(_spell_by_title(_string_value(node, "A spell")));
    if (wanted.size() > MAX_KNOWN_SPELLS)
        _die(make_stringf("At most %d spells.", MAX_KNOWN_SPELLS));

    for (int i = 0; i < MAX_KNOWN_SPELLS; ++i)
        if (you.spells[i] != SPELL_NO_SPELL && !wanted.count(you.spells[i]))
            del_spell_from_memory_by_slot(i);
    for (spell_type spell : wanted)
        if (!you.has_spell(spell))
        {
            you.spell_library.set(spell, true);
            add_spell_to_memory(spell);
        }
}

static void _set_runes(const JsonNode *runes)
{
    _require(runes, JSON_ARRAY, "runes");
    FixedBitVector<NUM_RUNE_TYPES> wanted;
    JsonNode *node;
    json_foreach(node, runes)
    {
        const string name = _string_value(node, "A rune");
        int i = 0;
        while (i < NUM_RUNE_TYPES && name != rune_type_name(i))
            ++i;
        if (i == NUM_RUNE_TYPES)
            _die("Unknown rune: " + name);
        wanted.set(i);
    }
    you.runes = wanted;
}

static void _remove_item(int slot)
{
    item_def &item = you.inv[slot];
    if (item_is_equipped(item))
    {
        if (item.base_type == OBJ_TALISMANS)
            _die("Leave your talisman's form before deleting it.");
        // Take it off normally, but don't let that destroy it first.
        unequip_item(item, false, false, false);
    }
    dec_inv_item_quantity(slot, you.inv[slot].quantity);
}

static void _change_item(const JsonNode *change)
{
    _require(change, JSON_OBJECT, "An inventory change");
    const JsonNode *slot_node = json_find_member(change, "slot");
    if (!slot_node)
        _die("An inventory change needs a slot.");
    const string letter = _string_value(slot_node, "slot");

    string category = "gear";
    if (const JsonNode *n = json_find_member(change, "category"))
        category = _string_value(n, "category");
    if (category != "gear" && category != "consumable")
        _die("category must be \"gear\" or \"consumable\".");

    int slot = 0;
    while (slot < ENDOFPACK
           && !(you.inv[slot].defined() && category == _category(slot)
                && letter == _letter(slot)))
    {
        ++slot;
    }
    if (slot == ENDOFPACK)
        _die("No " + category + " item in slot " + letter + ".");
    item_def &item = you.inv[slot];

    if (const JsonNode *remove = json_find_member(change, "remove"))
        if (remove->tag == JSON_BOOL && remove->bool_)
        {
            _remove_item(slot);
            return;
        }

    if (const JsonNode *quantity = json_find_member(change, "quantity"))
    {
        item.quantity = _int_value(quantity, "quantity", 1,
                                   is_stackable_item(item) ? 9999 : 1);
    }
    if (const JsonNode *plus = json_find_member(change, "plus"))
    {
        if (item.base_type != OBJ_WEAPONS && item.base_type != OBJ_ARMOUR
            && item.base_type != OBJ_WANDS && item.base_type != OBJ_JEWELLERY)
        {
            _die("The plus of the item in slot " + letter
                 + " can't be edited.");
        }
        item.plus = _int_value(plus, "plus", -100, 100);
    }
    if (const JsonNode *inscription = json_find_member(change, "inscription"))
        item.inscription = _string_value(inscription, "inscription");
}

// Item specs are the same as in wizard mode and vault definitions.
static void _add_item(const string &spec)
{
    string error;
    const int index = create_item_named(spec, you.pos(), &error);
    if (index == NON_ITEM || !error.empty())
        _die("Couldn't create '" + spec + "': " + error);
    item_def &item = env.item[index];
    identify_item(item);
    const int quantity = item.quantity;
    if (!move_item_to_inv(index, quantity, true))
        _die("No room in the inventory for '" + spec + "'.");
}

static void _import()
{
    FILE *f = fopen_u(edit_file.c_str(), "r");
    if (!f)
        _die("Can't read '" + edit_file + "'.");
    string text;
    char buf[4096];
    while (size_t s = fread(buf, 1, sizeof(buf), f))
        text.append(buf, s);
    fclose(f);

    JsonWrapper json(json_decode(text.c_str()));
    if (!json.node || json.node->tag != JSON_OBJECT)
        _die("'" + edit_file + "' is not a JSON object.");

    static const set<string> known =
    {
        "xl", "hp", "hp_max_bonus", "mp", "mp_max_bonus", "str", "int", "dex",
        "gold", "god", "piety", "skills", "mutations",
        "spells", "runes", "inventory_changes", "add_items",
    };
    JsonNode *node;
    json_foreach(node, json.node)
        if (!known.count(node->key))
            _die(string("Field can't be edited: ") + node->key);

    const auto find = [&](const char *key)
    {
        return json_find_member(json.node, key);
    };

    // Order matters: each step can affect what the later ones set.
#ifdef WIZARD
    if (const JsonNode *n = find("xl"))
    {
        const int xl = _int_value(n, "xl", 1, you.get_max_xl());
        if (xl != you.experience_level)
            set_xl(xl, false, true);
    }
#else
    if (find("xl"))
        _die("This build can't edit the experience level.");
#endif
    if (const JsonNode *n = find("skills"))
        _set_skills(n);
    if (const JsonNode *n = find("gold"))
        you.set_gold(_int_value(n, "gold", 0, 100000000));
    if (const JsonNode *n = find("god"))
        _set_god(_string_value(n, "god"));
#ifdef WIZARD
    if (const JsonNode *n = find("piety"))
    {
        if (you_worship(GOD_NO_GOD))
            _die("A character with no god has no piety.");
        // At 0 piety the god would throw the character out.
        const int piety = _int_value(n, "piety",
                                     you_worship(GOD_XOM) ? 0 : 1, MAX_PIETY);
        // Xom's mood isn't earned, so the normal piety functions skip it.
        if (you_worship(GOD_XOM))
            you.raw_piety = piety;
        else
            wizard_set_piety_to(piety, true);
        if (you.raw_piety != piety)
            _die("This god doesn't allow that much piety.");
    }
#else
    if (find("piety"))
        _die("This build can't edit piety.");
#endif
    if (const JsonNode *n = find("mutations"))
        _set_mutations(n);

    const char *stat_keys[] = { "str", "int", "dex" };
    const stat_type stats[] = { STAT_STR, STAT_INT, STAT_DEX };
    for (int i = 0; i < 3; ++i)
        if (const JsonNode *n = find(stat_keys[i]))
        {
            you.base_stats[stats[i]] = _int_value(n, stat_keys[i], 1, 100);
            notify_stat_change();
        }

    if (const JsonNode *n = find("spells"))
        _set_spells(n);
    if (const JsonNode *n = find("runes"))
        _set_runes(n);
    if (const JsonNode *n = find("inventory_changes"))
    {
        _require(n, JSON_ARRAY, "inventory_changes");
        json_foreach(node, n)
            _change_item(node);
    }
    if (const JsonNode *n = find("add_items"))
    {
        _require(n, JSON_ARRAY, "add_items");
        json_foreach(node, n)
            _add_item(_string_value(node, "An item"));
    }

    // Maximums first, so that the current values are checked against them.
    if (const JsonNode *n = find("hp_max_bonus"))
        you.hp_max_adj_perm = _int_value(n, "hp_max_bonus", -1000, 10000);
    if (const JsonNode *n = find("mp_max_bonus"))
        you.mp_max_adj = _int_value(n, "mp_max_bonus", -100, 100);
    calc_hp();
    calc_mp();
    if (you.hp_max < 1)
        _die("That would leave no maximum HP.");
    if (const JsonNode *n = find("hp"))
        set_hp(_int_value(n, "hp", 1, you.hp_max));
    if (const JsonNode *n = find("mp"))
        you.magic_points = _int_value(n, "mp", 0, you.max_magic_points);
}

static void _backup_save()
{
    const string path = you.save->get_filename();
    const string backup = make_stringf("%s.%ld.bak", path.c_str(),
                                       static_cast<long>(time(nullptr)));
    FILE *in = fopen_u(path.c_str(), "rb");
    FILE *out = in ? fopen_u(backup.c_str(), "wb") : nullptr;
    bool ok = out;
    char buf[16384];
    while (ok)
    {
        const size_t s = fread(buf, 1, sizeof(buf), in);
        if (!s)
            break;
        ok = fwrite(buf, 1, s, out) == s;
    }
    ok = ok && !ferror(in);
    if (out && fclose(out))
        ok = false;
    if (in)
        fclose(in);
    if (!ok)
        _die("Couldn't back up the save to " + backup);
    fprintf(stderr, "Backup written to %s\n", backup.c_str());
}

/**
 * Carry out the requested command on the loaded character, then exit.
 */
void run_character_edit()
{
    crawl_state.show_more_prompt = false;

    if (edit_command == "export")
        _export();
    else
    {
        _backup_save();
        _import();
        save_level(level_id::current());
        save_game(false);
    }

    you.save->abort(); // nothing further to write
    delete you.save;
    you.save = nullptr;
    crawl_state.need_save = false;
    end(0);
}
