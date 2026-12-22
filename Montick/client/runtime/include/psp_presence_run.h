#pragma once
// Discord Rich Presence in a running game. The game module registers where to read the facts and its
// Discord application id; main() starts the runner after the module's hooks and stops it at shutdown.
// The runner thread wakes every second, builds the activity from guest RAM, and sends it when it
// changed and at least 15 s passed since the last send. A missing or closed Discord is retried every
// 30 s, silently. Off with PSPRECOMP_DISCORD=0 or without a registered client id.
#include <cstdint>
#include <string>

#include "json.hpp"
#include "net/np2_rooms.h"

// What the runtime knows that guest RAM does not: VS from the server's room kind (np2::Party::vs), and the player's
// F2 VS-incognito choice.
struct PspPresenceFlags {
    bool versus = false;
    bool incognito = false;
};

struct PspPresenceSource {
    const char* client_id;  // Discord application id; null or empty keeps the module off
    // Activity object for the current guest state, or null when there is nothing to show yet.
    nlohmann::json (*activity)(const uint8_t* rdram, const char* lang, int64_t start_unix, PspPresenceFlags);
    bool (*party)(np2::Party* out) = nullptr;  // online party, or null when the game has none
    // What the online server shows about the player on its public lobby page; independent of the Discord switch.
    nlohmann::json (*online_status)(const uint8_t* rdram, bool versus) = nullptr;
};

// The activity with "party" {id "room-<id>", size [size, max]} and, when it has no "state", the generic one.
// Unchanged when `activity` is null.
nlohmann::json psp_presence_with_party(nlohmann::json activity, const np2::Party& party, const char* lang);

void psp_presence_register(const PspPresenceSource&);
// The registered online_status for the current guest state (VS from the party), plus "incognito": true when the
// player chose it (the server hides that player's hero while in VS); null with nothing to say.
nlohmann::json psp_presence_online_status(const uint8_t* rdram, bool incognito);
// lang: "en" or "es"; incognito: the player's VS-incognito choice, read every pass (null = off). Returns false (one
// [DISCORD] line) when presence stays off.
bool psp_presence_start(const uint8_t* rdram, const std::string& lang, bool (*incognito)() = nullptr);
// Clears the activity, closes the pipe and joins the thread (bounded by the IPC timeouts). Safe when not started.
void psp_presence_stop();
// Discord allows one update per 15 s: send only a changed activity, and only after kPresenceMinSendGapMs.
constexpr int64_t kPresenceMinSendGapMs = 15000;
bool psp_presence_should_send(const nlohmann::json& last, const nlohmann::json& now, int64_t ms_since_last);
