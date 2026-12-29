#pragma once

#include <string_view>

/// Texts that must come with the program. The build makes them from files of the repository.
namespace tracker::app {

[[nodiscard]] std::string_view licence_text() noexcept;
/// The notices of other people's work in the program.
[[nodiscard]] std::string_view third_party_text() noexcept;

} // namespace tracker::app
