// Pure parser for vim-style `:command` strings entered in the bottom bar.
// Extracted from main.cpp so command routing can be tested without hardware.
#pragma once

enum class ExCmd {
  Empty,
  Maps,
  MapsReset,
  Wifi,
  Wigle,
  Gpx,
  Gps,       // takes arguments: the rest of the trimmed string
  Log,
  Ss,
  Vmap,
  Intro,
  VtClear,
  Lang,      // takes arguments
  Tz,        // takes arguments
  Style,     // takes arguments
  Unknown,
};

// Leading spaces are ignored; anything unrecognized returns ExCmd::Unknown.
// `argOut` (optional) receives the trimmed command string (for error messages).
ExCmd parseExCmd(const char *raw, const char **trimmedOut = nullptr);
