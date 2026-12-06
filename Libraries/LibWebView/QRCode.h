/*
 * Copyright (c) 2026-present, the Dumango Browser developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <AK/Optional.h>
#include <AK/Span.h>
#include <AK/Vector.h>
#include <LibWebView/Export.h>

namespace WebView {

// A QR code (ISO/IEC 18004) of some bytes, such as the address of a page, in byte mode. It is made on this device.
class WEBVIEW_API QRCode {
public:
    enum class ErrorCorrection : u8 {
        Low,
        Medium,
        Quartile,
        High,
    };

    // The smallest code that holds the bytes, with at least the given error correction, which is raised as far as the
    // code's size allows. A mask can be given for tests; otherwise the one the standard rates best is used. Fails for
    // more bytes than the largest code holds.
    static Optional<QRCode> encode(ReadonlyBytes, ErrorCorrection = ErrorCorrection::Medium, Optional<u8> mask = {});

    int version() const { return m_version; }
    int size() const { return m_size; }
    ErrorCorrection error_correction() const { return m_error_correction; }
    u8 mask() const { return m_mask; }
    // Whether the module at the column x and row y is dark. Outside the code, every module is light.
    bool module(int x, int y) const;

private:
    QRCode(int version, ErrorCorrection);

    void draw_function_patterns();
    void draw_format_bits(u8 mask);
    void draw_version();
    void draw_finder_pattern(int x, int y);
    void draw_alignment_pattern(int x, int y);
    void set_function_module(int x, int y, bool dark);
    void draw_codewords(ReadonlyBytes);
    void apply_mask(u8 mask);
    long penalty_score() const;
    Vector<int> alignment_pattern_positions() const;

    bool& at(int x, int y) { return m_modules[y * m_size + x]; }
    bool at(int x, int y) const { return m_modules[y * m_size + x]; }
    bool is_function(int x, int y) const { return m_is_function[y * m_size + x]; }

    int m_version { 1 };
    int m_size { 21 };
    ErrorCorrection m_error_correction { ErrorCorrection::Medium };
    u8 m_mask { 0 };
    Vector<bool> m_modules;
    Vector<bool> m_is_function;
};

}
