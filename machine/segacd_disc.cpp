// SPDX-License-Identifier: GPL-3.0-only
#include "segacd.h"

#include <cstdio>
#include <cstring>

namespace spelunk {
bool ReadCue(const char *cue, CdSource &disc, std::string *bin, std::string *problem) {
    FILE *c = fopen(cue, "r");
    if (!c) return *problem = std::string("could not open ") + cue, false;
    std::string dir(cue);
    dir = dir.find('/') == std::string::npos ? "" : dir.substr(0, dir.rfind('/') + 1);
    char l[512];
    int track = 0, files = 0;
    bool audio = false, whole = true;
    disc.tracks.clear();
    while (fgets(l, sizeof l, c)) {
        int i, m, s, r;
        if (const char *q = strstr(l, "FILE") ? strchr(l, '"') : nullptr) {
            if (const char *e = strchr(q + 1, '"')) *bin = dir + std::string(q + 1, e);
            files++;
        } else if (sscanf(l, " TRACK %d", &track) == 1) {
            audio = strstr(l, "AUDIO") != nullptr;
            if (!audio && !strstr(l, "/2352")) whole = false;
        } else if (sscanf(l, " INDEX %d %d:%d:%d", &i, &m, &s, &r) == 4) {
            const uint32_t at = static_cast<uint32_t>((m * 60 + s) * 75 + r);
            if (!disc.tracks.empty() && !disc.tracks.back().end) disc.tracks.back().end = at;
            if (i == 1) disc.tracks.push_back({at, 0, audio});
        }
    }
    fclose(c);
    if (files != 1 || disc.tracks.empty()) return *problem = files > 1 ? "the .cue has a file for each track: one .bin for the whole disc is needed" : "the .cue names no disc", false;
    if (!whole) return *problem = "the .bin must have whole sectors (2,352 bytes)", false;
    FILE *b = fopen(bin->c_str(), "rb");
    if (!b) return *problem = "could not open " + *bin, false;
    fseek(b, 0, SEEK_END);
    disc.tracks.back().end = static_cast<uint32_t>(ftell(b) / 2352);
    fclose(b);
    return true;
}
} // namespace spelunk
