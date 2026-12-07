/*
 * Read the UINT channel from the HTJ2K NLT type 0 issue fixtures.
 * Copyright (c) 2014-2026 Syoyo Fujita and TinyEXR authors
 * SPDX-License-Identifier: BSD-3-Clause
 */

#include <OpenEXR/ImfChannelList.h>
#include <OpenEXR/ImfFrameBuffer.h>
#include <OpenEXR/ImfHeader.h>
#include <OpenEXR/ImfInputFile.h>
#include <OpenEXR/ImfOutputFile.h>

#include <algorithm>
#include <array>
#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace Imf = OPENEXR_IMF_NAMESPACE;

int main(int argc, char **argv) {
    constexpr int width = 16, height = 16;
    constexpr std::uint32_t expected = 0x12345678;
    std::array<std::uint32_t, width * height> pixels;
    Imf::FrameBuffer frame;
    frame.insert("id", Imf::Slice(Imf::UINT,
        reinterpret_cast<char *>(pixels.data()), sizeof(pixels[0]),
        width * sizeof(pixels[0])));

    try {
        if (argc == 3 && std::strcmp(argv[1], "--write-control") == 0) {
            pixels.fill(expected);
            Imf::Header header(width, height);
            header.channels().insert("id", Imf::Channel(Imf::UINT));
            header.compression() = Imf::HTJ2K256_COMPRESSION;
            Imf::OutputFile out(argv[2], header);
            out.setFrameBuffer(frame);
            out.writePixels(height);
            return 0;
        }
        if (argc < 2) {
            std::fprintf(stderr, "usage: %s FILE... | --write-control FILE\n", argv[0]);
            return 2;
        }
        bool all_match = true;
        for (int i = 1; i < argc; ++i) {
            Imf::InputFile in(argv[i]);
            const auto &window = in.header().dataWindow();
            const auto *channel = in.header().channels().findChannel("id");
            if (window.min.x != 0 || window.min.y != 0 ||
                window.max.x != width - 1 || window.max.y != height - 1 ||
                !channel || channel->type != Imf::UINT ||
                channel->xSampling != 1 || channel->ySampling != 1)
                throw std::runtime_error("expected a 16x16 UINT id channel at the origin");

            pixels.fill(0xdeadbeef);
            in.setFrameBuffer(frame);
            in.readPixels(0, height - 1);
            const auto matches = std::count(pixels.begin(), pixels.end(), expected);
            const auto zeros = std::count(pixels.begin(), pixels.end(), 0u);
            all_match &= matches == width * height;
            std::printf("%s first=0x%08" PRIx32 " matches=%td/%d zeros=%td\n",
                        argv[i], pixels[0], matches, width * height, zeros);
        }
        return all_match ? 0 : 1;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 2;
    }
}
