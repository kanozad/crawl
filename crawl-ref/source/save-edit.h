/**
 * @file
 * @brief Command line export and editing of saved characters.
**/

#pragma once

#include <string>

// Arguments of --edit-character. An empty name means the option wasn't given.
void set_character_edit(const std::string &name, const std::string &command,
                        const std::string &file);
bool character_edit_requested();
std::string character_edit_filename();
void check_character_edit_save();
NORETURN void run_character_edit();
