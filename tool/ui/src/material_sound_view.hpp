// The material table screen's sound parts (inside tool/ui/src only, material_view.cpp uses them):
// the modal properties of the selected material (D-253) and the contact preview dialog (D-255).
#ifndef SND_TOOL_UI_SRC_MATERIAL_SOUND_VIEW_HPP
#define SND_TOOL_UI_SRC_MATERIAL_SOUND_VIEW_HPP

#include <string>

#include "snd/tool/ui/kit.hpp"

namespace snd::tool::ui {

// The "sound" tab of the selected material: its modal properties (modes or an analyzed WAV, the
// strike's hardness, the reference mass ...) in the props panel at (x, y, w, h).
void MaterialSound(Kit& kit, const std::string& table, float x, float y, float w, float h);
// The modal template of the table (one row at (x, y, w)).
void ModalTemplateRow(Kit& kit, const std::string& table, float x, float y, float w);
// Opens the contact preview dialog with materials a and b.
void OpenContactPreview(App& app, std::uint32_t a, std::uint32_t b);
// The dialog over the screen (width x height) while open: materials, masses, impulse, kind -> Play
// through the audition router (the preview engine computes the sound as a game's physics does).
void ContactPreviewDialog(Kit& kit, const std::string& table, float width, float height);

}  // namespace snd::tool::ui

#endif  // SND_TOOL_UI_SRC_MATERIAL_SOUND_VIEW_HPP
