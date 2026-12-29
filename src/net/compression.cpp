#include "net/compression.h"

// Raw dictionaries and packets without a header need the unstable API. That is
// fine, because the library is built in.
#define ZSTD_STATIC_LINKING_ONLY
#include "zstd.h"

namespace net {

namespace {

// Higher levels gain little on so few bytes.
constexpr int kLevel = 3;
constexpr unsigned long long kTypicalSize = 1200;

struct FreeCCtx {
    void operator()(ZSTD_CCtx* context) const {
        ZSTD_freeCCtx(context);
    }
};
struct FreeDCtx {
    void operator()(ZSTD_DCtx* context) const {
        ZSTD_freeDCtx(context);
    }
};
struct FreeCDict {
    void operator()(ZSTD_CDict* dictionary) const {
        ZSTD_freeCDict(dictionary);
    }
};
struct FreeDDict {
    void operator()(ZSTD_DDict* dictionary) const {
        ZSTD_freeDDict(dictionary);
    }
};

} // namespace

struct Compressor::State {
    std::unique_ptr<ZSTD_CDict, FreeCDict> compress_dictionary;
    std::unique_ptr<ZSTD_DDict, FreeDDict> decompress_dictionary;
    std::unique_ptr<ZSTD_CCtx, FreeCCtx> compress_context;
    std::unique_ptr<ZSTD_DCtx, FreeDCtx> decompress_context;
};

Compressor::Compressor(std::string_view dictionary) : state_(std::make_unique<State>()) {
    state_->compress_dictionary.reset(ZSTD_createCDict_advanced(
        dictionary.data(), dictionary.size(), ZSTD_dlm_byCopy, ZSTD_dct_rawContent,
        ZSTD_getCParams(kLevel, kTypicalSize, dictionary.size()), ZSTD_defaultCMem));
    state_->decompress_dictionary.reset(
        ZSTD_createDDict_advanced(dictionary.data(), dictionary.size(), ZSTD_dlm_byCopy,
                                  ZSTD_dct_rawContent, ZSTD_defaultCMem));
    state_->compress_context.reset(ZSTD_createCCtx());
    state_->decompress_context.reset(ZSTD_createDCtx());
    ZSTD_CCtx* compress_context = state_->compress_context.get();
    // Leave out everything that the other end already knows.
    ZSTD_CCtx_setParameter(compress_context, ZSTD_c_format, ZSTD_f_zstd1_magicless);
    ZSTD_CCtx_setParameter(compress_context, ZSTD_c_contentSizeFlag, 0);
    ZSTD_CCtx_setParameter(compress_context, ZSTD_c_checksumFlag, 0);
    ZSTD_CCtx_setParameter(compress_context, ZSTD_c_dictIDFlag, 0);
    ZSTD_CCtx_refCDict(compress_context, state_->compress_dictionary.get());
    ZSTD_DCtx* decompress_context = state_->decompress_context.get();
    ZSTD_DCtx_setParameter(decompress_context, ZSTD_d_format, ZSTD_f_zstd1_magicless);
    ZSTD_DCtx_refDDict(decompress_context, state_->decompress_dictionary.get());
}

Compressor::~Compressor() = default;

std::optional<std::string> Compressor::compress(std::string_view plain) {
    std::string compressed(ZSTD_compressBound(plain.size()), '\0');
    const std::size_t size = ZSTD_compress2(state_->compress_context.get(), compressed.data(),
                                            compressed.size(), plain.data(), plain.size());
    if (ZSTD_isError(size) != 0 || size >= plain.size()) {
        return std::nullopt;
    }
    compressed.resize(size);
    return compressed;
}

std::optional<std::string> Compressor::decompress(std::string_view compressed,
                                                  std::size_t max_size) {
    std::string plain(max_size, '\0');
    const std::size_t size =
        ZSTD_decompressDCtx(state_->decompress_context.get(), plain.data(), plain.size(),
                            compressed.data(), compressed.size());
    if (ZSTD_isError(size) != 0) {
        return std::nullopt;
    }
    plain.resize(size);
    return plain;
}

std::optional<std::string> compress_whole(std::string_view plain) {
    std::string compressed(ZSTD_compressBound(plain.size()), '\0');
    const std::size_t size =
        ZSTD_compress(compressed.data(), compressed.size(), plain.data(), plain.size(), kLevel);
    if (ZSTD_isError(size) != 0 || size >= plain.size()) {
        return std::nullopt;
    }
    compressed.resize(size);
    return compressed;
}

std::optional<std::string> decompress_whole(std::string_view compressed, std::size_t max_size) {
    // Two of the highest values stand for errors.
    const unsigned long long told = ZSTD_getFrameContentSize(compressed.data(), compressed.size());
    if (told > max_size) {
        return std::nullopt;
    }
    std::string plain(static_cast<std::size_t>(told), '\0');
    const std::size_t size =
        ZSTD_decompress(plain.data(), plain.size(), compressed.data(), compressed.size());
    if (ZSTD_isError(size) != 0 || size != plain.size()) {
        return std::nullopt;
    }
    return plain;
}

} // namespace net
