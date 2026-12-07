#include "platform/Inflate.hpp"

#include <array>
#include <cstring>

namespace platform::inflate
{
namespace
{

// ---------------------------------------------------------------------------
// Bit reader: DEFLATE packs Huffman codes LSB-first into bytes.
// ---------------------------------------------------------------------------
class BitReader
{
public:
    BitReader(const std::uint8_t* data, std::size_t size)
        : data_(data)
        , size_(size)
    {
    }

    // -1 at end of input.
    int bit()
    {
        if (bitCount_ == 0) {
            if (pos_ >= size_) {
                return -1;
            }
            buffer_ = data_[pos_++];
            bitCount_ = 8;
        }
        const int value = static_cast<int>(buffer_ & 1u);
        buffer_ >>= 1;
        --bitCount_;
        return value;
    }

    // Little-endian bit field; -1 at end of input.
    int bits(int need)
    {
        int value = 0;
        for (int i = 0; i < need; ++i) {
            const int b = bit();
            if (b < 0) {
                return -1;
            }
            value |= b << i;
        }
        return value;
    }

    // Stored blocks start on a byte boundary; drop the remaining bits.
    void alignToByte()
    {
        bitCount_ = 0;
        buffer_ = 0;
    }

    // Offset of the next byte that has not been handed out. Only meaningful
    // right after alignToByte() (the trailer of a gzip member starts there).
    std::size_t bytePosition() const { return pos_; }

    // Absolute seek, used to jump over a stored block.
    void seek(std::size_t pos)
    {
        pos_ = pos;
        bitCount_ = 0;
        buffer_ = 0;
    }

private:
    const std::uint8_t* data_;
    std::size_t size_;
    std::size_t pos_{0};
    unsigned buffer_{0};
    int bitCount_{0};
};

// ---------------------------------------------------------------------------
// Canonical Huffman decoding (RFC 1951 3.2.2). `count` is the number of codes
// per length, `symbol` the symbols ordered by code.
// ---------------------------------------------------------------------------
struct Huffman
{
    std::array<short, 16> count{};
    std::vector<short> symbol;
};

bool buildHuffman(Huffman& h, const short* lengths, int n)
{
    h.count.fill(0);
    for (int i = 0; i < n; ++i) {
        ++h.count[static_cast<std::size_t>(lengths[i])];
    }
    h.symbol.assign(static_cast<std::size_t>(n), 0);
    if (h.count[0] == n) {
        return true; // no codes at all (valid: an empty distance tree)
    }
    int left = 1;
    for (int len = 1; len < 16; ++len) {
        left <<= 1;
        left -= h.count[static_cast<std::size_t>(len)];
        if (left < 0) {
            return false; // over-subscribed
        }
    }
    std::array<short, 16> offsets{};
    for (int len = 1; len < 15; ++len) {
        offsets[static_cast<std::size_t>(len) + 1] = static_cast<short>(
            offsets[static_cast<std::size_t>(len)] + h.count[static_cast<std::size_t>(len)]);
    }
    for (int i = 0; i < n; ++i) {
        if (lengths[i] != 0) {
            h.symbol[static_cast<std::size_t>(offsets[static_cast<std::size_t>(lengths[i])]++)] =
                static_cast<short>(i);
        }
    }
    return true;
}

int decodeSymbol(BitReader& br, const Huffman& h)
{
    int code = 0;
    int first = 0;
    int index = 0;
    for (int len = 1; len < 16; ++len) {
        const int b = br.bit();
        if (b < 0) {
            return -1;
        }
        code |= b;
        const int count = h.count[static_cast<std::size_t>(len)];
        if (code - count < first) {
            const int slot = index + (code - first);
            if (slot < 0 || slot >= static_cast<int>(h.symbol.size())) {
                return -1;
            }
            return h.symbol[static_cast<std::size_t>(slot)];
        }
        index += count;
        first = (first + count) << 1;
        code <<= 1;
    }
    return -1;
}

const short kLengthBase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59,
    67, 83, 99, 115, 131, 163, 195, 227, 258};
const short kLengthExtra[29]
    = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
const short kDistBase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513,
    769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
const short kDistExtra[30]
    = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};

bool inflateBlockData(BitReader& br, const Huffman& lengthTree, const Huffman& distTree,
    std::vector<std::uint8_t>& out, std::string& error)
{
    for (;;) {
        int symbol = decodeSymbol(br, lengthTree);
        if (symbol < 0) {
            error = "deflate: bad length symbol";
            return false;
        }
        if (symbol < 256) {
            out.push_back(static_cast<std::uint8_t>(symbol));
            continue;
        }
        if (symbol == 256) {
            return true; // end of block
        }
        symbol -= 257;
        if (symbol >= 29) {
            error = "deflate: length symbol out of range";
            return false;
        }
        int length = kLengthBase[symbol];
        const int lengthExtra = kLengthExtra[symbol];
        if (lengthExtra > 0) {
            const int extra = br.bits(lengthExtra);
            if (extra < 0) {
                error = "deflate: truncated length";
                return false;
            }
            length += extra;
        }
        const int distSymbol = decodeSymbol(br, distTree);
        if (distSymbol < 0 || distSymbol >= 30) {
            error = "deflate: bad distance symbol";
            return false;
        }
        int distance = kDistBase[distSymbol];
        const int distExtra = kDistExtra[distSymbol];
        if (distExtra > 0) {
            const int extra = br.bits(distExtra);
            if (extra < 0) {
                error = "deflate: truncated distance";
                return false;
            }
            distance += extra;
        }
        if (distance <= 0 || static_cast<std::size_t>(distance) > out.size()) {
            error = "deflate: distance beyond output";
            return false;
        }
        const std::size_t from = out.size() - static_cast<std::size_t>(distance);
        // Byte by byte on purpose: overlapping copies are the RLE case and
        // memcpy would read past what has been produced.
        for (int i = 0; i < length; ++i) {
            out.push_back(out[from + static_cast<std::size_t>(i)]);
        }
    }
}

bool inflateCodes(BitReader& br, std::vector<std::uint8_t>& out, std::string& error)
{
    static const short kCodeLengthOrder[19]
        = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

    const int hlit = br.bits(5);
    const int hdist = br.bits(5);
    const int hclen = br.bits(4);
    if (hlit < 0 || hdist < 0 || hclen < 0) {
        error = "deflate: truncated block header";
        return false;
    }
    const int nlen = hlit + 257;
    const int ndist = hdist + 1;
    const int ncode = hclen + 4;
    if (nlen > 286 || ndist > 30) {
        error = "deflate: bad table sizes";
        return false;
    }

    std::vector<short> codeLengths(19, 0);
    for (int i = 0; i < ncode; ++i) {
        const int value = br.bits(3);
        if (value < 0) {
            error = "deflate: truncated code lengths";
            return false;
        }
        codeLengths[static_cast<std::size_t>(kCodeLengthOrder[i])] = static_cast<short>(value);
    }
    Huffman codeTree;
    if (!buildHuffman(codeTree, codeLengths.data(), 19)) {
        error = "deflate: over-subscribed code-length tree";
        return false;
    }

    std::vector<short> lengths(static_cast<std::size_t>(nlen + ndist), 0);
    int index = 0;
    while (index < nlen + ndist) {
        const int symbol = decodeSymbol(br, codeTree);
        if (symbol < 0) {
            error = "deflate: bad code-length symbol";
            return false;
        }
        if (symbol < 16) {
            lengths[static_cast<std::size_t>(index++)] = static_cast<short>(symbol);
            continue;
        }
        short value = 0;
        int repeat = 0;
        if (symbol == 16) {
            if (index == 0) {
                error = "deflate: repeat with no previous length";
                return false;
            }
            value = lengths[static_cast<std::size_t>(index - 1)];
            const int extra = br.bits(2);
            if (extra < 0) {
                error = "deflate: truncated repeat";
                return false;
            }
            repeat = 3 + extra;
        } else if (symbol == 17) {
            const int extra = br.bits(3);
            if (extra < 0) {
                error = "deflate: truncated repeat";
                return false;
            }
            repeat = 3 + extra;
        } else {
            const int extra = br.bits(7);
            if (extra < 0) {
                error = "deflate: truncated repeat";
                return false;
            }
            repeat = 11 + extra;
        }
        if (index + repeat > nlen + ndist) {
            error = "deflate: repeat overruns table";
            return false;
        }
        for (int i = 0; i < repeat; ++i) {
            lengths[static_cast<std::size_t>(index++)] = value;
        }
    }

    Huffman lengthTree;
    Huffman distTree;
    if (!buildHuffman(lengthTree, lengths.data(), nlen)
        || !buildHuffman(distTree, lengths.data() + nlen, ndist)) {
        error = "deflate: over-subscribed literal/length tree";
        return false;
    }
    return inflateBlockData(br, lengthTree, distTree, out, error);
}

bool inflateFixed(BitReader& br, std::vector<std::uint8_t>& out, std::string& error)
{
    std::vector<short> lengths(288, 8);
    for (int i = 144; i < 256; ++i) {
        lengths[static_cast<std::size_t>(i)] = 9;
    }
    for (int i = 256; i < 280; ++i) {
        lengths[static_cast<std::size_t>(i)] = 7;
    }
    Huffman lengthTree;
    if (!buildHuffman(lengthTree, lengths.data(), 288)) {
        error = "deflate: fixed tree build failed";
        return false;
    }
    std::vector<short> distLengths(30, 5);
    Huffman distTree;
    if (!buildHuffman(distTree, distLengths.data(), 30)) {
        error = "deflate: fixed distance tree build failed";
        return false;
    }
    return inflateBlockData(br, lengthTree, distTree, out, error);
}

} // namespace

bool raw(const std::uint8_t* src, std::size_t size, std::vector<std::uint8_t>& out, std::string& error)
{
    return raw(src, size, out, error, nullptr);
}

bool raw(const std::uint8_t* src, std::size_t size, std::vector<std::uint8_t>& out, std::string& error,
    std::size_t* consumed)
{
    out.clear();
    error.clear();
    if (consumed != nullptr) {
        *consumed = 0;
    }
    if (src == nullptr || size == 0) {
        error = "deflate: empty input";
        return false;
    }
    BitReader br(src, size);
    for (;;) {
        const int last = br.bit();
        const int type = br.bits(2);
        if (last < 0 || type < 0) {
            error = "deflate: truncated block header";
            return false;
        }
        if (type == 0) {
            br.alignToByte();
            const std::size_t pos = br.bytePosition();
            if (pos + 4 > size) {
                error = "deflate: truncated stored block";
                return false;
            }
            const unsigned len = static_cast<unsigned>(src[pos]) | (static_cast<unsigned>(src[pos + 1]) << 8);
            const unsigned nlen
                = static_cast<unsigned>(src[pos + 2]) | (static_cast<unsigned>(src[pos + 3]) << 8);
            if ((len ^ 0xFFFFu) != nlen) {
                error = "deflate: stored block length mismatch";
                return false;
            }
            if (pos + 4 + len > size) {
                error = "deflate: truncated stored block";
                return false;
            }
            out.insert(out.end(), src + pos + 4, src + pos + 4 + len);
            br.seek(pos + 4 + len);
        } else if (type == 1) {
            if (!inflateFixed(br, out, error)) {
                return false;
            }
        } else if (type == 2) {
            if (!inflateCodes(br, out, error)) {
                return false;
            }
        } else {
            error = "deflate: reserved block type";
            return false;
        }
        if (last == 1) {
            if (consumed != nullptr) {
                *consumed = br.bytePosition();
            }
            return true;
        }
    }
}

bool gunzip(const std::uint8_t* src, std::size_t size, std::vector<std::uint8_t>& out, std::string& error)
{
    out.clear();
    error.clear();
    std::size_t pos = 0;
    bool any = false;
    while (pos < size) {
        if (pos + 18 > size) {
            // Trailing padding (some writers pad to a block boundary) is fine
            // once at least one member was decoded.
            if (any) {
                break;
            }
            error = "gzip: input too short";
            return false;
        }
        if (src[pos] != 0x1F || src[pos + 1] != 0x8B) {
            if (any) {
                break;
            }
            error = "gzip: bad magic";
            return false;
        }
        if (src[pos + 2] != 8) {
            error = "gzip: unsupported compression method";
            return false;
        }
        const unsigned flags = src[pos + 3];
        std::size_t header = pos + 10;
        if ((flags & 0x04u) != 0) { // FEXTRA
            if (header + 2 > size) {
                error = "gzip: truncated extra field";
                return false;
            }
            const std::size_t extra
                = static_cast<std::size_t>(src[header]) | (static_cast<std::size_t>(src[header + 1]) << 8);
            header += 2 + extra;
        }
        if ((flags & 0x08u) != 0) { // FNAME
            while (header < size && src[header] != 0) {
                ++header;
            }
            ++header;
        }
        if ((flags & 0x10u) != 0) { // FCOMMENT
            while (header < size && src[header] != 0) {
                ++header;
            }
            ++header;
        }
        if ((flags & 0x02u) != 0) { // FHCRC
            header += 2;
        }
        if (header >= size) {
            error = "gzip: truncated header";
            return false;
        }

        std::vector<std::uint8_t> inflated;
        std::string deflateError;
        std::size_t used = 0;
        if (!raw(src + header, size - header, inflated, deflateError, &used)) {
            error = "gzip: " + deflateError;
            return false;
        }
        const std::size_t trailer = header + used;
        if (trailer + 8 > size) {
            error = "gzip: truncated trailer";
            return false;
        }
        const std::uint32_t isize = static_cast<std::uint32_t>(src[trailer + 4])
            | (static_cast<std::uint32_t>(src[trailer + 5]) << 8)
            | (static_cast<std::uint32_t>(src[trailer + 6]) << 16)
            | (static_cast<std::uint32_t>(src[trailer + 7]) << 24);
        if ((isize & 0xFFFFFFFFu) != (inflated.size() & 0xFFFFFFFFu)) {
            error = "gzip: size mismatch (file truncated?)";
            return false;
        }
        out.insert(out.end(), inflated.begin(), inflated.end());
        any = true;
        pos = trailer + 8;
    }
    if (!any) {
        error = "gzip: no member found";
        return false;
    }
    return true;
}

} // namespace platform::inflate
