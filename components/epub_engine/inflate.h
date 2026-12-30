#ifndef EPUB_ENGINE_INFLATE_H_
#define EPUB_ENGINE_INFLATE_H_

#include <cstddef>
#include <cstdint>

namespace epub_engine {

// Unpacks a raw deflate stream that must produce exactly out_size bytes. The device build uses
// the decompressor in the chip's ROM (inflate_rom.cpp); host tests link their own version.
bool Inflate(const uint8_t* in, size_t in_size, uint8_t* out, size_t out_size);

}  // namespace epub_engine

#endif  // EPUB_ENGINE_INFLATE_H_
