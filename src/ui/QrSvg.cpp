#include "QrSvg.h"

#include <QByteArray>
#include <QUrl>
#include <array>
#include <cstdint>
#include <vector>

namespace zendrop {

namespace {

// GF(256) with primitive polynomial 0x11D
uint8_t gfMul(uint8_t x, uint8_t y) {
    uint8_t z = 0;
    for (int i = 7; i >= 0; --i) {
        z = static_cast<uint8_t>((z << 1) ^ ((z >> 7) * 0x11D));
        z ^= static_cast<uint8_t>(((y >> i) & 1) * x);
    }
    return z;
}

std::vector<uint8_t> rsGenerator(int degree) {
    std::vector<uint8_t> res(static_cast<size_t>(degree), 0);
    res.back() = 1;
    uint8_t root = 1;
    for (int i = 0; i < degree; ++i) {
        for (int j = 0; j < degree; ++j) {
            res[j] = gfMul(res[j], root);
            if (j + 1 < degree)
                res[j] ^= res[j + 1];
        }
        root = gfMul(root, 0x02);
    }
    return res;
}

std::vector<uint8_t> rsRemainder(const std::vector<uint8_t>& data, const std::vector<uint8_t>& gen) {
    std::vector<uint8_t> rem(gen.size(), 0);
    for (uint8_t b : data) {
        uint8_t factor = b ^ rem[0];
        rem.erase(rem.begin());
        rem.push_back(0);
        for (size_t i = 0; i < gen.size(); ++i)
            rem[i] ^= gfMul(gen[i], factor);
    }
    return rem;
}

struct VersionSpec {
    int version;
    int totalDataCodewords;
    int eccPerBlock;
    int numBlocks;
    int alignPos[3]; // 0-terminated
};

// ECC Level L specifications for Versions 1..10 (up to 271 bytes capacity)
constexpr VersionSpec kSpecs[] = {
    {1,  19,  7, 1, {0, 0, 0}},
    {2,  34, 10, 1, {6, 18, 0}},
    {3,  55, 15, 1, {6, 22, 0}},
    {4,  80, 20, 1, {6, 26, 0}},
    {5, 108, 26, 1, {6, 30, 0}},
    {6, 136, 18, 2, {6, 34, 0}},
    {7, 156, 20, 2, {6, 22, 38}},
    {8, 194, 24, 2, {6, 24, 42}},
    {9, 232, 30, 2, {6, 26, 46}},
    {10, 274, 18, 4, {6, 28, 50}},
};

struct QrMatrix {
    int size = 0;
    std::vector<uint8_t> mod;
    std::vector<uint8_t> func;

    QrMatrix(int s) : size(s), mod(static_cast<size_t>(s * s), 0), func(static_cast<size_t>(s * s), 0) {}
    void setFunc(int x, int y, bool dark) {
        if (x < 0 || y < 0 || x >= size || y >= size) return;
        mod[static_cast<size_t>(y * size + x)] = dark ? 1 : 0;
        func[static_cast<size_t>(y * size + x)] = 1;
    }
    bool get(int x, int y) const { return mod[static_cast<size_t>(y * size + x)] != 0; }
    bool isFunc(int x, int y) const { return func[static_cast<size_t>(y * size + x)] != 0; }
};

void drawFinder(QrMatrix& m, int cx, int cy) {
    for (int dy = -4; dy <= 4; ++dy) {
        for (int dx = -4; dx <= 4; ++dx) {
            int dist = std::max(std::abs(dx), std::abs(dy));
            m.setFunc(cx + dx, cy + dy, dist != 2 && dist != 4);
        }
    }
}

void drawAlignment(QrMatrix& m, int cx, int cy) {
    for (int dy = -2; dy <= 2; ++dy)
        for (int dx = -2; dx <= 2; ++dx)
            m.setFunc(cx + dx, cy + dy, std::max(std::abs(dx), std::abs(dy)) != 1);
}

void drawFormatBits(QrMatrix& m, int mask) {
    // ECC L = 01
    int data = (1 << 3) | mask;
    int rem = data;
    for (int i = 0; i < 10; ++i)
        rem = (rem << 1) ^ ((rem >> 9) * 0x537);
    int bits = ((data << 10) | rem) ^ 0x5412;

    for (int i = 0; i <= 5; ++i) m.setFunc(8, i, ((bits >> i) & 1) != 0);
    m.setFunc(8, 7, ((bits >> 6) & 1) != 0);
    m.setFunc(8, 8, ((bits >> 7) & 1) != 0);
    m.setFunc(7, 8, ((bits >> 8) & 1) != 0);
    for (int i = 9; i < 15; ++i) m.setFunc(14 - i, 8, ((bits >> i) & 1) != 0);

    for (int i = 0; i < 8; ++i) m.setFunc(m.size - 1 - i, 8, ((bits >> i) & 1) != 0);
    for (int i = 8; i < 15; ++i) m.setFunc(8, m.size - 15 + i, ((bits >> i) & 1) != 0);
    m.setFunc(8, m.size - 8, true);
}

void drawVersionBits(QrMatrix& m, int version) {
    if (version < 7) return;
    int rem = version;
    for (int i = 0; i < 12; ++i)
        rem = (rem << 1) ^ ((rem >> 11) * 0x1F25);
    int bits = (version << 12) | rem;
    for (int i = 0; i < 18; ++i) {
        bool dark = ((bits >> i) & 1) != 0;
        int a = m.size - 11 + i % 3;
        int b = i / 3;
        m.setFunc(a, b, dark);
        m.setFunc(b, a, dark);
    }
}

} // namespace

QString QrSvg::encodeToSvgDataUri(const QString& text, const QString& fgHex, const QString& bgHex) {
    const QByteArray utf8 = text.toUtf8();
    const VersionSpec* spec = nullptr;
    for (const auto& s : kSpecs) {
        const int lenFieldBytes = (s.version >= 10) ? 2 : 1;
        const int cap = s.totalDataCodewords - 1 - lenFieldBytes;
        if (utf8.size() <= cap) {
            spec = &s;
            break;
        }
    }
    if (!spec)
        return {};

    // Build bitstream in Byte mode (0100)
    std::vector<uint8_t> bits;
    auto pushBits = [&](uint32_t val, int len) {
        for (int i = len - 1; i >= 0; --i)
            bits.push_back(static_cast<uint8_t>((val >> i) & 1));
    };
    pushBits(0x4, 4);
    pushBits(static_cast<uint32_t>(utf8.size()), spec->version >= 10 ? 16 : 8);
    for (unsigned char c : utf8)
        pushBits(c, 8);

    const int maxBits = spec->totalDataCodewords * 8;
    const int term = std::min(4, maxBits - static_cast<int>(bits.size()));
    pushBits(0, term);
    while (bits.size() % 8 != 0)
        bits.push_back(0);

    std::vector<uint8_t> dataCw;
    for (size_t i = 0; i < bits.size(); i += 8) {
        uint8_t b = 0;
        for (int k = 0; k < 8; ++k)
            b = static_cast<uint8_t>((b << 1) | bits[i + k]);
        dataCw.push_back(b);
    }
    static constexpr uint8_t kPad[2] = {0xEC, 0x11};
    int padIdx = 0;
    while (static_cast<int>(dataCw.size()) < spec->totalDataCodewords)
        dataCw.push_back(kPad[(padIdx++) & 1]);

    // Split into blocks & compute Reed-Solomon ECC
    const int numBlocks = spec->numBlocks;
    const int shortBlockLen = spec->totalDataCodewords / numBlocks;
    const int longBlocks = spec->totalDataCodewords % numBlocks;
    const int shortBlocks = numBlocks - longBlocks;
    const auto gen = rsGenerator(spec->eccPerBlock);

    std::vector<std::vector<uint8_t>> blocks;
    std::vector<std::vector<uint8_t>> eccs;
    int offset = 0;
    for (int b = 0; b < numBlocks; ++b) {
        const int blen = shortBlockLen + (b >= shortBlocks ? 1 : 0);
        std::vector<uint8_t> blk(dataCw.begin() + offset, dataCw.begin() + offset + blen);
        offset += blen;
        eccs.push_back(rsRemainder(blk, gen));
        blocks.push_back(std::move(blk));
    }

    // Interleave data and ECC codewords
    std::vector<uint8_t> codewords;
    const int maxBlkLen = shortBlockLen + (longBlocks > 0 ? 1 : 0);
    for (int i = 0; i < maxBlkLen; ++i)
        for (int b = 0; b < numBlocks; ++b)
            if (i < static_cast<int>(blocks[b].size()))
                codewords.push_back(blocks[b][i]);
    for (int i = 0; i < spec->eccPerBlock; ++i)
        for (int b = 0; b < numBlocks; ++b)
            codewords.push_back(eccs[b][i]);

    const int sz = spec->version * 4 + 17;
    QrMatrix m(sz);

    // Timing patterns
    for (int i = 0; i < sz; ++i) {
        m.setFunc(6, i, (i % 2) == 0);
        m.setFunc(i, 6, (i % 2) == 0);
    }
    drawFinder(m, 3, 3);
    drawFinder(m, sz - 4, 3);
    drawFinder(m, 3, sz - 4);

    // Alignment patterns
    std::vector<int> apos;
    for (int p : spec->alignPos)
        if (p > 0) apos.push_back(p);
    for (size_t i = 0; i < apos.size(); ++i) {
        for (size_t j = 0; j < apos.size(); ++j) {
            if ((i == 0 && j == 0) || (i == 0 && j == apos.size() - 1) || (i == apos.size() - 1 && j == 0))
                continue;
            drawAlignment(m, apos[i], apos[j]);
        }
    }

    constexpr int kMask = 0; // (x + y) % 2 == 0
    drawFormatBits(m, kMask);
    drawVersionBits(m, spec->version);

    // Place data bits in zigzag order with mask 0
    size_t bitIdx = 0;
    const size_t totalBits = codewords.size() * 8;
    for (int right = sz - 1; right >= 1; right -= 2) {
        if (right == 6) right = 5;
        for (int vert = 0; vert < sz; ++vert) {
            for (int j = 0; j < 2; ++j) {
                int x = right - j;
                bool upward = ((right + 1) & 2) == 0;
                int y = upward ? (sz - 1 - vert) : vert;
                if (!m.isFunc(x, y)) {
                    bool dark = false;
                    if (bitIdx < totalBits) {
                        dark = ((codewords[bitIdx >> 3] >> (7 - (bitIdx & 7))) & 1) != 0;
                        ++bitIdx;
                    }
                    if (((x + y) % 2) == 0)
                        dark = !dark;
                    m.mod[static_cast<size_t>(y * sz + x)] = dark ? 1 : 0;
                }
            }
        }
    }

    const int border = 2;
    const int vb = sz + border * 2;
    QString path;
    path.reserve(sz * sz * 6);
    for (int y = 0; y < sz; ++y) {
        for (int x = 0; x < sz; ++x) {
            if (m.get(x, y))
                path += QStringLiteral("M%1 %2h1v1h-1z").arg(x + border).arg(y + border);
        }
    }
    const QString svg = QStringLiteral(
        "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 %1 %1' shape-rendering='crispEdges'>"
        "<rect width='%1' height='%1' fill='%2'/>"
        "<path d='%3' fill='%4'/></svg>")
        .arg(vb)
        .arg(bgHex, path, fgHex);
    return QStringLiteral("data:image/svg+xml;utf8,") + QString::fromUtf8(QUrl::toPercentEncoding(svg));
}

} // namespace zendrop
