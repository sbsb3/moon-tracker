#pragma once

#include "core/pattern_edit.h"
#include "core/project.h"

#include <cstdint>
#include <string>

/// How pattern events look and how they are typed.
namespace tracker::editor {

using core::Field;
using core::field_count;

/// "C-5" for note 61, "===" for a note off and "---" for none. Other commands are "SP" for "set
/// pitch", "<<" for "previous track" and "XX" for "stop module", or else hexadecimal.
[[nodiscard]] std::string note_name(std::uint8_t note);

/// The text of a field. Empty fields are dashes. `wide` gives the module four digits.
[[nodiscard]] std::string field_text(const core::NoteEvent& event, Field field, bool wide);

/// Appends a hexadecimal digit to a field, which drops its first digit. Does nothing to the note.
void type_digit(core::NoteEvent& event, Field field, std::uint32_t digit, bool wide);
void clear_field(core::NoteEvent& event, Field field);

} // namespace tracker::editor
