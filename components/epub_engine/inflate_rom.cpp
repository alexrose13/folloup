#include <cstdlib>

#include "inflate.h"
#include "miniz.h"

namespace epub_engine {

bool Inflate(const uint8_t* in, size_t in_size, uint8_t* out, size_t out_size)
{
    // About 11 KB, too big for a task stack.
    auto* state = static_cast<tinfl_decompressor*>(std::malloc(sizeof(tinfl_decompressor)));
    if (state == nullptr) {
        return false;
    }
    tinfl_init(state);
    size_t consumed = in_size;
    size_t produced = out_size;
    const tinfl_status status = tinfl_decompress(state, in, &consumed, out, out, &produced,
                                                 TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    std::free(state);
    return status == TINFL_STATUS_DONE && produced == out_size;
}

}  // namespace epub_engine
