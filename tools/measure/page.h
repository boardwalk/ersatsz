#pragma once

#include "results.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Makes a web page with pictures of the dungeons and their measures.
namespace measure {

// The page has the data that it shows. With the data of an older page, it compares
// the two.
[[nodiscard]] std::string make_page(const std::vector<Results>& all, std::string_view before);

// Returns the data in a page that make_page() made, or nothing if it is another file.
[[nodiscard]] std::optional<std::string> find_page_data(std::string_view page);

} // namespace measure
