#pragma once

namespace simcheck {

// A kind is asked about an object again only when a value that it read has changed.
bool check_answers();

} // namespace simcheck
