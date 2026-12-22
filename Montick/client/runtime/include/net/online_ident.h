#pragma once
// Per-PC online ident: a random 256-bit secret kept next to the game ($PSPRECOMP_ONLINE_IDENT_FILE, default
// psprecomp_online_ident.txt), bound to the machine like the ad hoc MAC file so a copied folder gets its own.
// Game and chat logins send it; the server keeps only a hash of it (chat names, room chat, bans), so knowing
// someone's console id or name is not enough to speak or be banned as them. Never log it.
#include <string>

struct OnlineIdent {
    std::string ident;  // 64 lowercase hex
    std::string write;  // the file's new text, "" = keep the file as it is
};

// Pure. file_text = "<64 lowercase hex> <machine_hash>\n"; kept when well-formed and made on this machine,
// otherwise fresh_hex (with the text to write).
OnlineIdent online_ident_resolve(const std::string& file_text, const std::string& machine_hash,
                                 const std::string& fresh_hex);

// Process-wide, cached once made (any thread); machine_hash = psp_net_config().machine_hash.
// Empty when the OS gives no randomness (tried again on the next call).
std::string psp_online_ident(const std::string& machine_hash);

// What a login sends as "ident": BLAKE2b-256 keyed with the secret over the server's address (infra::to_string),
// as 64 lowercase hex. Each server sees its own value, so a lab or community server's operator (or anyone on a
// plain-text link) cannot replay it on the official one. "" when ident is empty.
std::string online_ident_for(const std::string& ident, const std::string& server);
