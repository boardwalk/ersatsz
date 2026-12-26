#pragma once

namespace simcheck {

// An object is never lost and never there twice: when it changes hands, leaves with
// its holder, is put down, or goes to rest with its column.
bool check_objects();

} // namespace simcheck
