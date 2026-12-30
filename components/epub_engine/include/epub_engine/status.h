#ifndef EPUB_ENGINE_STATUS_H_
#define EPUB_ENGINE_STATUS_H_

#include <cstdint>

namespace epub_engine {

enum class Status : uint8_t {
    kOk = 0,
    kIoError,      // the file could not be read, e.g. the card was removed
    kNotFound,     // the archive has no such entry
    kDamaged,      // not a valid EPUB, or corrupt
    kTooLarge,     // more memory than this device has for it
    kCopyProtected,
};

}  // namespace epub_engine

#endif  // EPUB_ENGINE_STATUS_H_
