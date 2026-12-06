#include "QrGenerator.h"

#include <QByteArray>
#include <QVector>
#include <cstdint>

namespace lumix {

namespace {

struct VersionInfo {
    int version;
    int size;
    int totalCodewords;
    int eccCodewords;
    int dataCodewords;
    int alignPos; // 0 if version 1
};

// Versions 1..6, ECC Level L (single RS block for V1..V5; V6 uses 2 blocks so we support V1..V5 = up to 106 bytes)
constexpr VersionInfo kVersions[] = {
    {1, 21, 26, 7, 19, 0},
    {2, 25, 44, 10, 34, 18},
    {3, 29, 70, 15, 55, 22},
    {4, 33, 100, 20, 80, 26},
    {5, 37, 134, 26, 108, 30},
};

uint8_t gfMul(uint8_t x, uint8_t y) {
    uint8_t z = 0;
    for (int i = 7; i >= 0; --i) {
        z = static_cast<uint8_t>((z << 1) ^ ((z >> 7) * 0x11D));
        z ^= static_cast<uint8_t>(((y >> i) & 1) * x);
    }
    return z;
}

QVector<uint8_t> rsComputeGenerator(int degree) {
    QVector<uint8_t> gen(degree, 0);
    gen[degree - 1] = 1;
    uint8_t root = 1;
    for (int i = 0; i < degree; ++i) {
        for (int j = 0; j < degree; ++j) {
            gen[j] = gfMul(gen[j], root);
            if (j + 1 < degree) {
                gen[j] ^= gen[j + 1];
            }
        }
        root = gfMul(root, 0x02);
    }
    return gen;
}

QVector<uint8_t> rsComputeRemainder(const QVector<uint8_t> &data, int degree) {
    const auto gen = rsComputeGenerator(degree);
    QVector<uint8_t> rem(degree, 0);
    for (uint8_t b : data) {
        const uint8_t factor = b ^ rem[0];
        rem.removeFirst();
        rem.append(0);
        for (int i = 0; i < degree; ++i) {
            rem[i] ^= gfMul(gen[i], factor);
        }
    }
    return rem;
}

void drawFinder(QVector<int> &grid, QVector<bool> &isFunc, int size, int cx, int cy) {
    for (int dy = -4; dy <= 4; ++dy) {
        for (int dx = -4; dx <= 4; ++dx) {
            const int x = cx + dx;
            const int y = cy + dy;
            if (x < 0 || x >= size || y < 0 || y >= size) {
                continue;
            }
            const int dist = qMax(qAbs(dx), qAbs(dy));
            const int val = (dist != 2 && dist != 4) ? 1 : 0;
            grid[y * size + x] = val;
            isFunc[y * size + x] = true;
        }
    }
}

void drawAlignment(QVector<int> &grid, QVector<bool> &isFunc, int size, int cx, int cy) {
    for (int dy = -2; dy <= 2; ++dy) {
        for (int dx = -2; dx <= 2; ++dx) {
            const int x = cx + dx;
            const int y = cy + dy;
            const int dist = qMax(qAbs(dx), qAbs(dy));
            grid[y * size + x] = (dist != 1) ? 1 : 0;
            isFunc[y * size + x] = true;
        }
    }
}

void drawFormatBits(QVector<int> &grid, QVector<bool> &isFunc, int size, int mask) {
    // ECC Level L = 01 (binary) -> data = (1 << 3) | mask
    int data = (1 << 3) | mask;
    int rem = data;
    for (int i = 0; i < 10; ++i) {
        rem = (rem << 1) ^ ((rem >> 9) * 0x537);
    }
    const int bits = ((data << 10) | rem) ^ 0x5412;

    // ISO/IEC 18004: bit 14 is MSB (placed first), bit 0 is LSB (placed last)
    // Copy 1 (around top-left finder):
    //   horizontal (8,0..5), (8,7), (8,8) = bits 14..7
    //   vertical   (7,8), (5..0,8)        = bits 6..0
    for (int i = 0; i <= 5; ++i) {
        grid[8 * size + i] = (bits >> (14 - i)) & 1;
        isFunc[8 * size + i] = true;
    }
    grid[8 * size + 7] = (bits >> 8) & 1;
    grid[8 * size + 8] = (bits >> 7) & 1;
    grid[7 * size + 8] = (bits >> 6) & 1;
    isFunc[8 * size + 7] = isFunc[8 * size + 8] = isFunc[7 * size + 8] = true;

    for (int i = 0; i <= 5; ++i) {
        grid[(5 - i) * size + 8] = (bits >> (5 - i)) & 1;
        isFunc[(5 - i) * size + 8] = true;
    }

    // Copy 2 (bottom-left vertical + top-right horizontal):
    //   vertical   (size-1 .. size-7, 8) = bits 14..8
    //   dark module (size-8, 8)          = 1
    //   horizontal (8, size-8 .. size-1) = bits 7..0
    for (int i = 0; i < 7; ++i) {
        grid[(size - 1 - i) * size + 8] = (bits >> (14 - i)) & 1;
        isFunc[(size - 1 - i) * size + 8] = true;
    }
    grid[(size - 8) * size + 8] = 1;
    isFunc[(size - 8) * size + 8] = true;

    for (int i = 0; i < 8; ++i) {
        grid[8 * size + (size - 8 + i)] = (bits >> (7 - i)) & 1;
        isFunc[8 * size + (size - 8 + i)] = true;
    }
}

} // namespace

QImage QrGenerator::encodeToImage(const QString &text, int pixelScale, int quietZone) {
    const QByteArray utf8 = text.toUtf8();
    const VersionInfo *ver = nullptr;
    for (const auto &v : kVersions) {
        // 4 bits mode + 8 bits len + 8*N data bits <= dataCodewords*8
        if (utf8.size() <= v.dataCodewords - 2) {
            ver = &v;
            break;
        }
    }
    if (!ver) {
        return {};
    }

    // Build bit stream: Byte mode (0100), 8-bit length, payload, terminator, padding
    QVector<int> bits;
    auto pushBits = [&bits](int value, int count) {
        for (int i = count - 1; i >= 0; --i) {
            bits.append((value >> i) & 1);
        }
    };
    pushBits(0b0100, 4);
    pushBits(utf8.size(), 8);
    for (unsigned char c : utf8) {
        pushBits(c, 8);
    }
    const int maxDataBits = ver->dataCodewords * 8;
    const int term = qMin(4, maxDataBits - bits.size());
    pushBits(0, term);
    while (bits.size() % 8 != 0) {
        bits.append(0);
    }

    QVector<uint8_t> dataBytes;
    dataBytes.reserve(ver->dataCodewords);
    for (int i = 0; i < bits.size(); i += 8) {
        uint8_t b = 0;
        for (int j = 0; j < 8; ++j) {
            b = static_cast<uint8_t>((b << 1) | bits[i + j]);
        }
        dataBytes.append(b);
    }
    uint8_t padToggle = 0xEC;
    while (dataBytes.size() < ver->dataCodewords) {
        dataBytes.append(padToggle);
        padToggle = (padToggle == 0xEC) ? 0x11 : 0xEC;
    }

    const auto ecc = rsComputeRemainder(dataBytes, ver->eccCodewords);
    QVector<uint8_t> allCodewords = dataBytes;
    allCodewords.append(ecc);

    const int sz = ver->size;
    QVector<int> grid(sz * sz, 0);
    QVector<bool> isFunc(sz * sz, false);

    // Timing patterns
    for (int i = 0; i < sz; ++i) {
        grid[6 * sz + i] = (i % 2 == 0) ? 1 : 0;
        grid[i * sz + 6] = (i % 2 == 0) ? 1 : 0;
        isFunc[6 * sz + i] = true;
        isFunc[i * sz + 6] = true;
    }

    // Finder patterns
    drawFinder(grid, isFunc, sz, 3, 3);
    drawFinder(grid, isFunc, sz, sz - 4, 3);
    drawFinder(grid, isFunc, sz, 3, sz - 4);

    if (ver->alignPos > 0) {
        drawAlignment(grid, isFunc, sz, ver->alignPos, ver->alignPos);
    }

    // Reserve format area (mask 0: (r + c) % 2 == 0)
    constexpr int kMask = 0;
    drawFormatBits(grid, isFunc, sz, kMask);

    // Place data bits in zigzag columns
    int bitIdx = 0;
    const int totalBits = allCodewords.size() * 8;
    for (int right = sz - 1; right >= 1; right -= 2) {
        if (right == 6) {
            right = 5;
        }
        for (int vert = 0; vert < sz; ++vert) {
            const bool upward = (((right + 1) & 2) == 0);
            const int y = upward ? (sz - 1 - vert) : vert;
            for (int j = 0; j < 2; ++j) {
                const int x = right - j;
                if (isFunc[y * sz + x]) {
                    continue;
                }
                int bit = 0;
                if (bitIdx < totalBits) {
                    bit = (allCodewords[bitIdx >> 3] >> (7 - (bitIdx & 7))) & 1;
                    ++bitIdx;
                }
                // Apply mask 0: (y + x) % 2 == 0
                if (((y + x) & 1) == 0) {
                    bit ^= 1;
                }
                grid[y * sz + x] = bit;
            }
        }
    }

    const int imgDim = (sz + 2 * quietZone) * pixelScale;
    QImage img(imgDim, imgDim, QImage::Format_RGB32);
    img.fill(Qt::white);

    for (int y = 0; y < sz; ++y) {
        for (int x = 0; x < sz; ++x) {
            if (!grid[y * sz + x]) {
                continue;
            }
            const int px = (x + quietZone) * pixelScale;
            const int py = (y + quietZone) * pixelScale;
            for (int dy = 0; dy < pixelScale; ++dy) {
                QRgb *line = reinterpret_cast<QRgb *>(img.scanLine(py + dy));
                for (int dx = 0; dx < pixelScale; ++dx) {
                    line[px + dx] = qRgb(16, 18, 22);
                }
            }
        }
    }
    return img;
}

} // namespace lumix
