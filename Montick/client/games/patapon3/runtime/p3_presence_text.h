#pragma once
// Discord activity text for Patapon 3 (Spanish / English), built from the presence facts.
#include "p3_presence.h"
#include "psp_presence_run.h"

#include "json.hpp"

// Activity object for Discord, or null while the place is unknown. Never contains the hero name. In VS with
// incognito it says only "In VS" and the arena: no class, level or hero image.
nlohmann::json p3_presence_activity(const P3Presence&, const char* lang, int64_t start_unix, bool incognito = false);
// The same from guest RAM (what the runner registers).
nlohmann::json p3_presence_activity_from_ram(const uint8_t* rdram, const char* lang, int64_t start_unix,
                                             PspPresenceFlags flags);
// Hero class and level and mission name for the online lobby page, leaving out what is unknown; null when nothing is
// known. Never contains the hero name.
nlohmann::json p3_online_status(const P3Presence&);
nlohmann::json p3_online_status_from_ram(const uint8_t* rdram, bool versus);
