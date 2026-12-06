/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <AK/Array.h>
#include <AK/Math.h>
#include <AK/NumericLimits.h>
#include <LibWebView/QRCode.h>

// The construction follows ISO/IEC 18004:2015: byte mode, Reed-Solomon error correction over GF(256), the eight masks
// and the penalty rules of section 7.8.3.

namespace WebView {

static constexpr int minimum_version = 1;
static constexpr int maximum_version = 40;

// Indexed by error correction (low, medium, quartile, high) and version.
static constexpr i8 ecc_codewords_per_block[4][41] = {
    { -1, 7, 10, 15, 20, 26, 18, 20, 24, 30, 18, 20, 24, 26, 30, 22, 24, 28, 30, 28, 28, 28, 28, 30, 30, 26, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30 },
    { -1, 10, 16, 26, 18, 24, 16, 18, 22, 22, 26, 30, 22, 22, 24, 24, 28, 28, 26, 26, 26, 26, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28, 28 },
    { -1, 13, 22, 18, 26, 18, 24, 18, 22, 20, 24, 28, 26, 24, 20, 30, 24, 28, 28, 26, 30, 28, 30, 30, 30, 30, 28, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30 },
    { -1, 17, 28, 22, 16, 22, 28, 26, 26, 24, 28, 24, 28, 22, 24, 24, 30, 28, 28, 26, 28, 30, 24, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30, 30 },
};

static constexpr i8 error_correction_blocks[4][41] = {
    { -1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 4, 4, 4, 4, 4, 6, 6, 6, 6, 7, 8, 8, 9, 9, 10, 12, 12, 12, 13, 14, 15, 16, 17, 18, 19, 19, 20, 21, 22, 24, 25 },
    { -1, 1, 1, 1, 2, 2, 4, 4, 4, 5, 5, 5, 8, 9, 9, 10, 10, 11, 13, 14, 16, 17, 17, 18, 20, 21, 23, 25, 26, 28, 29, 31, 33, 35, 37, 38, 40, 43, 45, 47, 49 },
    { -1, 1, 1, 2, 2, 4, 4, 6, 6, 8, 8, 8, 10, 12, 16, 12, 17, 16, 18, 21, 20, 23, 23, 25, 27, 29, 34, 34, 35, 38, 40, 43, 45, 48, 51, 53, 56, 59, 62, 65, 68 },
    { -1, 1, 1, 2, 4, 4, 4, 5, 6, 8, 8, 11, 11, 16, 16, 18, 16, 19, 21, 25, 25, 25, 34, 30, 32, 35, 37, 40, 42, 45, 48, 51, 54, 57, 60, 63, 66, 70, 74, 77, 81 },
};

static int format_bits_of(QRCode::ErrorCorrection error_correction)
{
    switch (error_correction) {
    case QRCode::ErrorCorrection::Low:
        return 1;
    case QRCode::ErrorCorrection::Medium:
        return 0;
    case QRCode::ErrorCorrection::Quartile:
        return 3;
    case QRCode::ErrorCorrection::High:
        return 2;
    }
    VERIFY_NOT_REACHED();
}

// The modules of a version that hold data and error correction, with the remainder bits.
static int raw_data_modules(int version)
{
    int result = (16 * version + 128) * version + 64;
    if (version >= 2) {
        int alignment_count = version / 7 + 2;
        result -= (25 * alignment_count - 10) * alignment_count - 55;
        if (version >= 7)
            result -= 36;
    }
    return result;
}

static int data_codewords(int version, QRCode::ErrorCorrection error_correction)
{
    auto level = to_underlying(error_correction);
    return raw_data_modules(version) / 8 - ecc_codewords_per_block[level][version] * error_correction_blocks[level][version];
}

static int byte_mode_count_bits(int version)
{
    return version <= 9 ? 8 : 16;
}

static u8 gf_multiply(u8 x, u8 y)
{
    int z = 0;
    for (int i = 7; i >= 0; --i) {
        z = (z << 1) ^ ((z >> 7) * 0x11D);
        z ^= ((y >> i) & 1) * x;
    }
    return static_cast<u8>(z);
}

static Vector<u8> reed_solomon_divisor(int degree)
{
    Vector<u8> result;
    result.resize(degree);
    result[degree - 1] = 1;
    u8 root = 1;
    for (int i = 0; i < degree; ++i) {
        for (int j = 0; j < degree; ++j) {
            result[j] = gf_multiply(result[j], root);
            if (j + 1 < degree)
                result[j] ^= result[j + 1];
        }
        root = gf_multiply(root, 0x02);
    }
    return result;
}

static Vector<u8> reed_solomon_remainder(ReadonlyBytes data, Vector<u8> const& divisor)
{
    Vector<u8> result;
    result.resize(divisor.size());
    for (auto byte : data) {
        u8 factor = byte ^ result[0];
        result.remove(0);
        result.append(0);
        for (size_t i = 0; i < result.size(); ++i)
            result[i] ^= gf_multiply(divisor[i], factor);
    }
    return result;
}

QRCode::QRCode(int version, ErrorCorrection error_correction)
    : m_version(version)
    , m_size(version * 4 + 17)
    , m_error_correction(error_correction)
{
    m_modules.resize(m_size * m_size);
    m_is_function.resize(m_size * m_size);
}

bool QRCode::module(int x, int y) const
{
    return x >= 0 && x < m_size && y >= 0 && y < m_size && at(x, y);
}

void QRCode::set_function_module(int x, int y, bool dark)
{
    at(x, y) = dark;
    m_is_function[y * m_size + x] = true;
}

Vector<int> QRCode::alignment_pattern_positions() const
{
    if (m_version == 1)
        return {};
    int count = m_version / 7 + 2;
    int step = m_version == 32 ? 26 : (m_version * 4 + count * 2 + 1) / (count * 2 - 2) * 2;
    Vector<int> result;
    for (int i = 0, position = m_size - 7; i < count - 1; ++i, position -= step)
        result.prepend(position);
    result.prepend(6);
    return result;
}

void QRCode::draw_finder_pattern(int x, int y)
{
    for (int dy = -4; dy <= 4; ++dy) {
        for (int dx = -4; dx <= 4; ++dx) {
            int distance = max(abs(dx), abs(dy));
            int xx = x + dx;
            int yy = y + dy;
            if (xx >= 0 && xx < m_size && yy >= 0 && yy < m_size)
                set_function_module(xx, yy, distance != 2 && distance != 4);
        }
    }
}

void QRCode::draw_alignment_pattern(int x, int y)
{
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx)
            set_function_module(x + dx, y + dy, max(abs(dx), abs(dy)) != 1);
    }
}

void QRCode::draw_format_bits(u8 mask)
{
    int data = format_bits_of(m_error_correction) << 3 | mask;
    int remainder = data;
    for (int i = 0; i < 10; ++i)
        remainder = (remainder << 1) ^ ((remainder >> 9) * 0x537);
    int bits = (data << 10 | remainder) ^ 0x5412;
    auto bit = [&](int i) { return ((bits >> i) & 1) != 0; };

    for (int i = 0; i <= 5; ++i)
        set_function_module(8, i, bit(i));
    set_function_module(8, 7, bit(6));
    set_function_module(8, 8, bit(7));
    set_function_module(7, 8, bit(8));
    for (int i = 9; i < 15; ++i)
        set_function_module(14 - i, 8, bit(i));

    for (int i = 0; i < 8; ++i)
        set_function_module(m_size - 1 - i, 8, bit(i));
    for (int i = 8; i < 15; ++i)
        set_function_module(8, m_size - 15 + i, bit(i));
    set_function_module(8, m_size - 8, true);
}

void QRCode::draw_version()
{
    if (m_version < 7)
        return;
    int remainder = m_version;
    for (int i = 0; i < 12; ++i)
        remainder = (remainder << 1) ^ ((remainder >> 11) * 0x1F25);
    long bits = static_cast<long>(m_version) << 12 | remainder;
    for (int i = 0; i < 18; ++i) {
        bool dark = ((bits >> i) & 1) != 0;
        int a = m_size - 11 + i % 3;
        int b = i / 3;
        set_function_module(a, b, dark);
        set_function_module(b, a, dark);
    }
}

void QRCode::draw_function_patterns()
{
    for (int i = 0; i < m_size; ++i) {
        set_function_module(6, i, i % 2 == 0);
        set_function_module(i, 6, i % 2 == 0);
    }

    draw_finder_pattern(3, 3);
    draw_finder_pattern(m_size - 4, 3);
    draw_finder_pattern(3, m_size - 4);

    auto positions = alignment_pattern_positions();
    auto count = static_cast<int>(positions.size());
    for (int i = 0; i < count; ++i) {
        for (int j = 0; j < count; ++j) {
            // NB: The three corners hold the finder patterns.
            if ((i == 0 && j == 0) || (i == 0 && j == count - 1) || (i == count - 1 && j == 0))
                continue;
            draw_alignment_pattern(positions[i], positions[j]);
        }
    }

    // The format bits are reserved now and written once the mask is known.
    draw_format_bits(0);
    draw_version();
}

void QRCode::draw_codewords(ReadonlyBytes codewords)
{
    size_t bit_index = 0;
    for (int right = m_size - 1; right >= 1; right -= 2) {
        if (right == 6)
            right = 5;
        for (int vertical = 0; vertical < m_size; ++vertical) {
            for (int j = 0; j < 2; ++j) {
                int x = right - j;
                bool upward = ((right + 1) & 2) == 0;
                int y = upward ? m_size - 1 - vertical : vertical;
                if (is_function(x, y) || bit_index >= codewords.size() * 8)
                    continue;
                at(x, y) = ((codewords[bit_index >> 3] >> (7 - (bit_index & 7))) & 1) != 0;
                ++bit_index;
            }
        }
    }
}

void QRCode::apply_mask(u8 mask)
{
    for (int y = 0; y < m_size; ++y) {
        for (int x = 0; x < m_size; ++x) {
            bool invert = false;
            switch (mask) {
            case 0:
                invert = (x + y) % 2 == 0;
                break;
            case 1:
                invert = y % 2 == 0;
                break;
            case 2:
                invert = x % 3 == 0;
                break;
            case 3:
                invert = (x + y) % 3 == 0;
                break;
            case 4:
                invert = (x / 3 + y / 2) % 2 == 0;
                break;
            case 5:
                invert = x * y % 2 + x * y % 3 == 0;
                break;
            case 6:
                invert = (x * y % 2 + x * y % 3) % 2 == 0;
                break;
            case 7:
                invert = ((x + y) % 2 + x * y % 3) % 2 == 0;
                break;
            default:
                VERIFY_NOT_REACHED();
            }
            if (invert && !is_function(x, y))
                at(x, y) = !at(x, y);
        }
    }
}

long QRCode::penalty_score() const
{
    static constexpr long penalty_run = 3;
    static constexpr long penalty_block = 3;
    static constexpr long penalty_finder = 40;
    static constexpr long penalty_balance = 10;

    using History = Array<int, 7>;
    auto add_history = [&](int run_length, History& history) {
        // NB: The light border around the code counts as part of the first run.
        if (history[0] == 0)
            run_length += m_size;
        for (size_t i = history.size() - 1; i > 0; --i)
            history[i] = history[i - 1];
        history[0] = run_length;
    };
    auto count_patterns = [](History const& history) {
        int n = history[1];
        bool core = n > 0 && history[2] == n && history[3] == n * 3 && history[4] == n && history[5] == n;
        return (core && history[0] >= n * 4 && history[6] >= n ? 1 : 0) + (core && history[6] >= n * 4 && history[0] >= n ? 1 : 0);
    };
    auto terminate_and_count = [&](bool run_is_dark, int run_length, History& history) {
        if (run_is_dark) {
            add_history(run_length, history);
            run_length = 0;
        }
        run_length += m_size;
        add_history(run_length, history);
        return count_patterns(history);
    };

    long result = 0;
    for (int pass = 0; pass < 2; ++pass) {
        bool rows = pass == 0;
        for (int line = 0; line < m_size; ++line) {
            bool run_is_dark = false;
            int run_length = 0;
            History history {};
            for (int position = 0; position < m_size; ++position) {
                bool dark = rows ? at(position, line) : at(line, position);
                if (dark == run_is_dark) {
                    ++run_length;
                    if (run_length == 5)
                        result += penalty_run;
                    else if (run_length > 5)
                        ++result;
                } else {
                    add_history(run_length, history);
                    if (!run_is_dark)
                        result += count_patterns(history) * penalty_finder;
                    run_is_dark = dark;
                    run_length = 1;
                }
            }
            result += terminate_and_count(run_is_dark, run_length, history) * penalty_finder;
        }
    }

    for (int y = 0; y < m_size - 1; ++y) {
        for (int x = 0; x < m_size - 1; ++x) {
            bool dark = at(x, y);
            if (dark == at(x + 1, y) && dark == at(x, y + 1) && dark == at(x + 1, y + 1))
                result += penalty_block;
        }
    }

    long dark_count = 0;
    for (auto dark : m_modules)
        dark_count += dark ? 1 : 0;
    long total = static_cast<long>(m_size) * m_size;
    long imbalance = dark_count * 20 - total * 10;
    if (imbalance < 0)
        imbalance = -imbalance;
    long k = (imbalance + total - 1) / total - 1;
    result += k * penalty_balance;
    return result;
}

Optional<QRCode> QRCode::encode(ReadonlyBytes data, ErrorCorrection minimum_error_correction, Optional<u8> mask)
{
    if (mask.has_value() && *mask > 7)
        return {};

    auto bits_needed = [&](int version) { return 4 + byte_mode_count_bits(version) + static_cast<long>(data.size()) * 8; };

    int version = minimum_version;
    for (;; ++version) {
        if (version > maximum_version)
            return {};
        // NB: The count of bytes must fit in its field too.
        if (data.size() >= (1u << byte_mode_count_bits(version)))
            continue;
        if (bits_needed(version) <= data_codewords(version, minimum_error_correction) * 8L)
            break;
    }

    auto error_correction = minimum_error_correction;
    for (auto higher : { ErrorCorrection::Medium, ErrorCorrection::Quartile, ErrorCorrection::High }) {
        if (to_underlying(higher) > to_underlying(error_correction) && bits_needed(version) <= data_codewords(version, higher) * 8L)
            error_correction = higher;
    }

    // The data codewords: the mode, the count of bytes, the bytes, a terminator, and padding.
    Vector<bool> bits;
    auto append_bits = [&](u32 value, int count) {
        for (int i = count - 1; i >= 0; --i)
            bits.append(((value >> i) & 1) != 0);
    };
    append_bits(0b0100, 4);
    append_bits(static_cast<u32>(data.size()), byte_mode_count_bits(version));
    for (auto byte : data)
        append_bits(byte, 8);

    auto capacity_bits = static_cast<size_t>(data_codewords(version, error_correction)) * 8;
    append_bits(0, static_cast<int>(min<size_t>(4, capacity_bits - bits.size())));
    append_bits(0, static_cast<int>((8 - bits.size() % 8) % 8));
    for (u8 pad = 0xEC; bits.size() < capacity_bits; pad ^= 0xEC ^ 0x11)
        append_bits(pad, 8);

    Vector<u8> codewords;
    codewords.resize(bits.size() / 8);
    for (size_t i = 0; i < bits.size(); ++i)
        codewords[i >> 3] |= (bits[i] ? 1 : 0) << (7 - (i & 7));

    // Split into blocks, add the error correction of each, and interleave them.
    auto level = to_underlying(error_correction);
    int block_count = error_correction_blocks[level][version];
    int block_ecc_length = ecc_codewords_per_block[level][version];
    int raw_codewords = raw_data_modules(version) / 8;
    int short_block_count = block_count - raw_codewords % block_count;
    int short_block_length = raw_codewords / block_count;

    auto divisor = reed_solomon_divisor(block_ecc_length);
    Vector<Vector<u8>> blocks;
    size_t offset = 0;
    for (int i = 0; i < block_count; ++i) {
        size_t data_length = short_block_length - block_ecc_length + (i < short_block_count ? 0 : 1);
        auto block_data = codewords.span().slice(offset, data_length);
        offset += data_length;
        auto ecc = reed_solomon_remainder(block_data, divisor);
        Vector<u8> block;
        block.append(block_data.data(), block_data.size());
        if (i < short_block_count)
            block.append(0);
        block.extend(move(ecc));
        blocks.append(move(block));
    }

    Vector<u8> interleaved;
    for (size_t i = 0; i < blocks[0].size(); ++i) {
        for (int j = 0; j < block_count; ++j) {
            // NB: The short blocks carry a placeholder where the long ones have one more data codeword.
            if (i != static_cast<size_t>(short_block_length - block_ecc_length) || j >= short_block_count)
                interleaved.append(blocks[j][i]);
        }
    }
    VERIFY(interleaved.size() == static_cast<size_t>(raw_codewords));

    QRCode code { version, error_correction };
    code.draw_function_patterns();
    code.draw_codewords(interleaved);

    u8 chosen_mask = mask.value_or(0);
    if (!mask.has_value()) {
        long lowest_penalty = NumericLimits<long>::max();
        for (u8 candidate = 0; candidate < 8; ++candidate) {
            code.apply_mask(candidate);
            code.draw_format_bits(candidate);
            auto penalty = code.penalty_score();
            if (penalty < lowest_penalty) {
                chosen_mask = candidate;
                lowest_penalty = penalty;
            }
            code.apply_mask(candidate);
        }
    }
    code.apply_mask(chosen_mask);
    code.draw_format_bits(chosen_mask);
    code.m_mask = chosen_mask;
    return code;
}

}
