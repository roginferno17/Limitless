#pragma once
#include <cstdint>
#include <cstddef>

// Shared frame contract between the Limitless host (writer, JPEG decoder thread) and the
// Media Foundation virtual camera source DLL (reader, loaded by the Windows Frame Server).
// Uses a file-backed section in ProgramData (cross-session; LocalService/Frame Server can open it)
// with a seqlock header so no named kernel object / privilege is needed.
namespace limitless_cam {

constexpr uint32_t kWidth = 1280;
constexpr uint32_t kHeight = 720;
constexpr uint32_t kMagic = 0x4C43414Du; // "LCAM" internal id
constexpr uint32_t kVersion = 1;
constexpr uint32_t kFormatNv12 = 1;
constexpr size_t kFrameBytes = (size_t)kWidth * kHeight * 3 / 2;

constexpr wchar_t kFrameFilePath[] = L"C:\\ProgramData\\Limitless\\cam_frames.dat";

struct alignas(64) SharedHeader {
    uint64_t seq; // even = stable, odd = writer updating; seqlock
    uint32_t magic;
    uint32_t version;
    uint32_t width;
    uint32_t height;
    uint32_t format;
    uint32_t active;
    uint64_t timestampUs;
    uint32_t reserved[22];
};
static_assert(sizeof(SharedHeader) == 128, "shared header must stay 128 bytes");
constexpr size_t kHeaderBytes = sizeof(SharedHeader);
constexpr size_t kMappingBytes = kHeaderBytes + kFrameBytes;

} // namespace limitless_cam
