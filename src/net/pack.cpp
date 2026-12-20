#include "net/pack.h"

// The dictionary is taken as it is, and a packet has no need of what says
// that it is Zstandard's: both are only in the part of the library that is
// not promised to stay as it is, which does not matter to a library that
// is built in.
#define ZSTD_STATIC_LINKING_ONLY
#include "zstd.h"

namespace net {

namespace {

// How hard it is tried: more gains little on so few bytes.
constexpr int kLevel = 3;
// About how long what is packed is: what the tables are sized for.
constexpr unsigned long long kUsual = 1200;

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

struct Packer::State {
    std::unique_ptr<ZSTD_CDict, FreeCDict> packing_with;
    std::unique_ptr<ZSTD_DDict, FreeDDict> unpacking_with;
    std::unique_ptr<ZSTD_CCtx, FreeCCtx> packing;
    std::unique_ptr<ZSTD_DCtx, FreeDCtx> unpacking;
};

Packer::Packer(std::string_view dictionary) : state_(std::make_unique<State>()) {
    // The dictionary is whatever bytes it is given, with nothing of
    // Zstandard's own before them.
    state_->packing_with.reset(ZSTD_createCDict_advanced(
        dictionary.data(), dictionary.size(), ZSTD_dlm_byCopy, ZSTD_dct_rawContent,
        ZSTD_getCParams(kLevel, kUsual, dictionary.size()), ZSTD_defaultCMem));
    state_->unpacking_with.reset(ZSTD_createDDict_advanced(dictionary.data(), dictionary.size(),
                                                           ZSTD_dlm_byCopy, ZSTD_dct_rawContent,
                                                           ZSTD_defaultCMem));
    state_->packing.reset(ZSTD_createCCtx());
    state_->unpacking.reset(ZSTD_createDCtx());
    // Nothing goes with what is packed but itself: not that it is
    // Zstandard's, how long it was, which dictionary, or a sum to check it
    // by. A packet is sealed, and whoever unpacks it knows the rest.
    ZSTD_CCtx* packing = state_->packing.get();
    ZSTD_CCtx_setParameter(packing, ZSTD_c_format, ZSTD_f_zstd1_magicless);
    ZSTD_CCtx_setParameter(packing, ZSTD_c_contentSizeFlag, 0);
    ZSTD_CCtx_setParameter(packing, ZSTD_c_checksumFlag, 0);
    ZSTD_CCtx_setParameter(packing, ZSTD_c_dictIDFlag, 0);
    ZSTD_CCtx_refCDict(packing, state_->packing_with.get());
    ZSTD_DCtx* unpacking = state_->unpacking.get();
    ZSTD_DCtx_setParameter(unpacking, ZSTD_d_format, ZSTD_f_zstd1_magicless);
    ZSTD_DCtx_refDDict(unpacking, state_->unpacking_with.get());
}

Packer::~Packer() = default;

std::optional<std::string> Packer::pack(std::string_view plain) {
    std::string packed(ZSTD_compressBound(plain.size()), '\0');
    const std::size_t size = ZSTD_compress2(state_->packing.get(), packed.data(), packed.size(),
                                            plain.data(), plain.size());
    if (ZSTD_isError(size) != 0 || size >= plain.size()) {
        return std::nullopt;
    }
    packed.resize(size);
    return packed;
}

std::optional<std::string> Packer::unpack(std::string_view packed, std::size_t most) {
    // Into no more room than it may come to: what would not fit is
    // refused, and nothing is made bigger than that on its way.
    std::string plain(most, '\0');
    const std::size_t size = ZSTD_decompressDCtx(state_->unpacking.get(), plain.data(),
                                                 plain.size(), packed.data(), packed.size());
    if (ZSTD_isError(size) != 0) {
        return std::nullopt;
    }
    plain.resize(size);
    return plain;
}

} // namespace net
