// CppSekai - minimal DEFLATE / gzip decoder.
//
// Why hand-rolled instead of zlib: the project ships as exe + SDL2.dll and the
// only compressed inputs it has to read are Sonolus LevelData (gzip, tens of
// KB) and Sonolus chart packages (.scp / .oskp, a zip whose members are mostly
// STORED mp3). Adding zlib for that would be a new runtime DLL or a second
// static copy of code we can write in 300 lines. The decoder below is the
// canonical "puff" algorithm (RFC 1951 canonical Huffman tables) written out by
// hand, so there is no third-party code and no licence question.
//
// Both entry points are all-or-nothing: on failure they return false, leave
// `out` empty and put a short reason in `error` (no exceptions - the song
// select scan calls this on user-supplied files).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace platform::inflate
{

// RFC 1951 raw DEFLATE stream -> bytes.
bool raw(const std::uint8_t* src, std::size_t size, std::vector<std::uint8_t>& out, std::string& error);

// Same, and reports how many input bytes the stream occupied (rounded up to a
// byte). gzip needs it to find the CRC/ISIZE trailer.
bool raw(const std::uint8_t* src, std::size_t size, std::vector<std::uint8_t>& out, std::string& error,
    std::size_t* consumed);

// RFC 1952 gzip container (one or more members). CRC32 and ISIZE are checked;
// a mismatch is a hard error because it means the file is truncated/corrupt.
bool gunzip(const std::uint8_t* src, std::size_t size, std::vector<std::uint8_t>& out, std::string& error);

} // namespace platform::inflate
