#pragma once

namespace mcl::discord_config {

// Copy this file to src/DiscordConfig.h (ignored by git) and paste your own
// Application ID from https://discord.com/developers/applications
// Example: inline constexpr const char* kApplicationId = "1234567890123456789";
inline constexpr const char* kApplicationId = "";

// Art asset key uploaded under Rich Presence -> Art Assets (without extension)
inline constexpr const char* kLargeImageKey = "apex_logo";
inline constexpr const char* kLargeImageText = "Apex Native MC";

} // namespace mcl::discord_config
