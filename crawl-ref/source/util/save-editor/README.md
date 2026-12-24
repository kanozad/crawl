# Save editor

Edit a saved character's level, HP/MP, stats, gold, god and piety, skills,
mutations, spells, runes and inventory.

## Use

Build the console version of the game (`make` in `crawl-ref/source`), save and
exit your character, then from `crawl-ref/source`:

    python3 util/save-editor/save_editor.py

This opens a page in your browser. Python 3.8 or later, no extra packages.

If your saves aren't in `crawl-ref/source/saves`, pass the same `-dir` and `-rc`
you give the game (for an installed Linux copy, usually `--dir ~/.crawl`), and
use `--crawl` to point at another binary.

The binary has to be built from this source: it must understand
`--edit-character`, and be able to load your save.

## Without the web page

    ./crawl --edit-character NAME export character.json
    ./crawl --edit-character NAME import changes.json

`import` changes only the fields present in the file, for example:

    {"gold": 5000, "str": 25, "god": "Trog", "piety": 150,
     "skills": {"Fighting": 15}, "mutations": {"claws": 2},
     "inventory_changes": [{"slot": "a", "plus": 9},
                           {"category": "consumable", "slot": "a", "quantity": 7}],
     "add_items": ["war axe plus:5 ego:flaming", "potion of curing q:10"]}

Gear and consumables each have their own slot letters; `category` is `gear`
unless you say otherwise.

`spells` and `runes` are complete lists and replace what the character has.
`add_items` takes the item descriptions used by vault definitions. If anything
in the file is rejected, nothing is saved.

## Notes

* Each import first copies the save to `NAME.cs.<time>.bak`. To undo, rename
  that file back to `NAME.cs`.
* Species, background and name can't be changed. Items' brands can't be changed
  in place; delete the item and add a new one.
* Editing doesn't mark the character as a wizard-mode game, so its score is
  recorded as usual.
* The command is disabled in public server (`DGAMELAUNCH`) builds.
