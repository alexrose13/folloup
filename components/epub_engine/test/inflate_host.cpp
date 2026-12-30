#include <zlib.h>

#include "../inflate.h"

namespace epub_engine {

bool Inflate(const uint8_t* in, size_t in_size, uint8_t* out, size_t out_size)
{
    z_stream stream = {};
    if (inflateInit2(&stream, -MAX_WBITS) != Z_OK) {
        return false;
    }
    stream.next_in = const_cast<Bytef*>(in);
    stream.avail_in = static_cast<uInt>(in_size);
    stream.next_out = out;
    stream.avail_out = static_cast<uInt>(out_size);
    const int status = inflate(&stream, Z_FINISH);
    const bool ok = status == Z_STREAM_END && stream.total_out == out_size;
    inflateEnd(&stream);
    return ok;
}

}  // namespace epub_engine
