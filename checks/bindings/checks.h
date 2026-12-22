#pragma once

#include <filesystem>

// The checks of the editor (editor.cpp), which keeps what it binds in `file`.
void checks_editor(const std::filesystem::path& file);
