// Limitless Tablet Camera - Media Foundation software virtual camera source.
//
// Windows 11 virtual camera COM source loaded by the Frame Server / reader apps. It exposes a single
// 1280x720@30 video stream supporting NV12 and RGB32. Frames are read from a local shared-memory
// buffer written by the Limitless host (decoded from the tablet camera JPEG stream). When no live
// frame is present (host off/disconnected) it emits black frames so apps keep working.
//
// Media-source structure follows the MIT-licensed VCamSample by Simon Mourier
// (https://github.com/smourier/VCamSample) adapted to plain WRL/COM and shared-memory frames.
#include <windows.h>
#include <unknwn.h>
#include <wrl/client.h>
#include <wrl/implements.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfobjects.h>
#include <mftransform.h>
#include <mfvirtualcamera.h>
#include <mferror.h>
#include <devicetopology.h>
#include <ks.h>
#include <ksmedia.h>
#include <propvarutil.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "cam_shared.h"

using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Make;
using Microsoft::WRL::RuntimeClass;
using Microsoft::WRL::RuntimeClassFlags;
using Microsoft::WRL::ClassicCom;
using Microsoft::WRL::ChainInterfaces;

// {7C3F8B52-4E1A-4D9E-9F2B-6A8D1C0E5B71}
static const GUID CLSID_LimitlessVCam = {0x7c3f8b52, 0x4e1a, 0x4d9e, {0x9f, 0x2b, 0x6a, 0x8d, 0x1c, 0x0e, 0x5b, 0x71}};
static const wchar_t* kClsidStr = L"{7C3F8B52-4E1A-4D9E-9F2B-6A8D1C0E5B71}";
static HMODULE g_module = nullptr;

#define ATTR_METHODS \
    STDMETHOD(GetItem)(REFGUID k, PROPVARIANT* v) override { return _attrs->GetItem(k, v); } \
    STDMETHOD(GetItemType)(REFGUID k, MF_ATTRIBUTE_TYPE* t) override { return _attrs->GetItemType(k, t); } \
    STDMETHOD(CompareItem)(REFGUID k, REFPROPVARIANT v, BOOL* r) override { return _attrs->CompareItem(k, v, r); } \
    STDMETHOD(Compare)(IMFAttributes* o, MF_ATTRIBUTES_MATCH_TYPE m, BOOL* r) override { return _attrs->Compare(o, m, r); } \
    STDMETHOD(GetUINT32)(REFGUID k, UINT32* v) override { return _attrs->GetUINT32(k, v); } \
    STDMETHOD(GetUINT64)(REFGUID k, UINT64* v) override { return _attrs->GetUINT64(k, v); } \
    STDMETHOD(GetDouble)(REFGUID k, double* v) override { return _attrs->GetDouble(k, v); } \
    STDMETHOD(GetGUID)(REFGUID k, GUID* v) override { return _attrs->GetGUID(k, v); } \
    STDMETHOD(GetStringLength)(REFGUID k, UINT32* v) override { return _attrs->GetStringLength(k, v); } \
    STDMETHOD(GetString)(REFGUID k, LPWSTR v, UINT32 n, UINT32* l) override { return _attrs->GetString(k, v, n, l); } \
    STDMETHOD(GetAllocatedString)(REFGUID k, LPWSTR* v, UINT32* l) override { return _attrs->GetAllocatedString(k, v, l); } \
    STDMETHOD(GetBlobSize)(REFGUID k, UINT32* s) override { return _attrs->GetBlobSize(k, s); } \
    STDMETHOD(GetBlob)(REFGUID k, UINT8* b, UINT32 n, UINT32* s) override { return _attrs->GetBlob(k, b, n, s); } \
    STDMETHOD(GetAllocatedBlob)(REFGUID k, UINT8** b, UINT32* s) override { return _attrs->GetAllocatedBlob(k, b, s); } \
    STDMETHOD(GetUnknown)(REFGUID k, REFIID i, LPVOID* p) override { return _attrs->GetUnknown(k, i, p); } \
    STDMETHOD(SetItem)(REFGUID k, REFPROPVARIANT v) override { return _attrs->SetItem(k, v); } \
    STDMETHOD(DeleteItem)(REFGUID k) override { return _attrs->DeleteItem(k); } \
    STDMETHOD(DeleteAllItems)() override { return _attrs->DeleteAllItems(); } \
    STDMETHOD(SetUINT32)(REFGUID k, UINT32 v) override { return _attrs->SetUINT32(k, v); } \
    STDMETHOD(SetUINT64)(REFGUID k, UINT64 v) override { return _attrs->SetUINT64(k, v); } \
    STDMETHOD(SetDouble)(REFGUID k, double v) override { return _attrs->SetDouble(k, v); } \
    STDMETHOD(SetGUID)(REFGUID k, REFGUID v) override { return _attrs->SetGUID(k, v); } \
    STDMETHOD(SetString)(REFGUID k, LPCWSTR v) override { return _attrs->SetString(k, v); } \
    STDMETHOD(SetBlob)(REFGUID k, const UINT8* b, UINT32 n) override { return _attrs->SetBlob(k, b, n); } \
    STDMETHOD(SetUnknown)(REFGUID k, IUnknown* v) override { return _attrs->SetUnknown(k, v); } \
    STDMETHOD(LockStore)() override { return _attrs->LockStore(); } \
    STDMETHOD(UnlockStore)() override { return _attrs->UnlockStore(); } \
    STDMETHOD(GetCount)(UINT32* c) override { return _attrs->GetCount(c); } \
    STDMETHOD(GetItemByIndex)(UINT32 i, GUID* k, PROPVARIANT* v) override { return _attrs->GetItemByIndex(i, k, v); } \
    STDMETHOD(CopyAllItems)(IMFAttributes* d) override { return _attrs->CopyAllItems(d); }

class MediaSource;
class MediaStream;

class MediaStream final : public RuntimeClass<RuntimeClassFlags<ClassicCom>,
    ChainInterfaces<IMFMediaStream2, IMFMediaStream, IMFMediaEventGenerator>, IKsControl> {
public:
    MediaStream() { MFCreateAttributes(&_attrs, 8); }
    ~MediaStream() { Shutdown(); }

    HRESULT Initialize(IMFMediaSource* source, int index);
    HRESULT SetAllocator(IUnknown* allocator);
    MFSampleAllocatorUsage GetAllocatorUsage() const { return MFSampleAllocatorUsage_UsesProvidedAllocator; }
    HRESULT SetD3DManager(IUnknown*) { return S_OK; } // CPU system-memory samples only
    HRESULT Start(IMFMediaType* type);
    HRESULT Stop();
    void Shutdown();
    IMFAttributes* Attributes() const { return _attrs.Get(); }

    // IMFMediaEventGenerator
    STDMETHOD(BeginGetEvent)(IMFAsyncCallback* cb, IUnknown* state) override {
        std::lock_guard<std::mutex> lk(_mu);
        return _queue ? _queue->BeginGetEvent(cb, state) : MF_E_SHUTDOWN;
    }
    STDMETHOD(EndGetEvent)(IMFAsyncResult* res, IMFMediaEvent** ev) override {
        if (!ev) return E_POINTER;
        *ev = nullptr;
        std::lock_guard<std::mutex> lk(_mu);
        return _queue ? _queue->EndGetEvent(res, ev) : MF_E_SHUTDOWN;
    }
    STDMETHOD(GetEvent)(DWORD flags, IMFMediaEvent** ev) override {
        if (!ev) return E_POINTER;
        *ev = nullptr;
        std::lock_guard<std::mutex> lk(_mu);
        return _queue ? _queue->GetEvent(flags, ev) : MF_E_SHUTDOWN;
    }
    STDMETHOD(QueueEvent)(MediaEventType met, REFGUID ext, HRESULT hr, const PROPVARIANT* pv) override {
        std::lock_guard<std::mutex> lk(_mu);
        return _queue ? _queue->QueueEventParamVar(met, ext, hr, pv) : MF_E_SHUTDOWN;
    }

    // IMFMediaStream
    STDMETHOD(GetMediaSource)(IMFMediaSource** pp) override {
        if (!pp) return E_POINTER;
        *pp = nullptr;
        if (!_source) return MF_E_SHUTDOWN;
        return _source.CopyTo(pp);
    }
    STDMETHOD(GetStreamDescriptor)(IMFStreamDescriptor** pp) override {
        if (!pp) return E_POINTER;
        *pp = nullptr;
        std::lock_guard<std::mutex> lk(_mu);
        if (!_descriptor) return MF_E_SHUTDOWN;
        return _descriptor.CopyTo(pp);
    }
    STDMETHOD(RequestSample)(IUnknown* pToken) override;

    // IMFMediaStream2
    STDMETHOD(SetStreamState)(MF_STREAM_STATE streamState) override {
        std::lock_guard<std::mutex> lk(_mu);
        if (_state == streamState) return S_OK;
        if (streamState == MF_STREAM_STATE_RUNNING) return Start(nullptr);
        if (streamState == MF_STREAM_STATE_STOPPED) return Stop();
        if (streamState == MF_STREAM_STATE_PAUSED && _state == MF_STREAM_STATE_RUNNING) { _state = streamState; return S_OK; }
        return MF_E_INVALID_STATE_TRANSITION;
    }
    STDMETHOD(GetStreamState)(MF_STREAM_STATE* pState) override {
        if (!pState) return E_POINTER;
        std::lock_guard<std::mutex> lk(_mu);
        *pState = _state;
        return S_OK;
    }

    // IKsControl
    STDMETHODIMP_(NTSTATUS) KsProperty(PKSPROPERTY, ULONG, LPVOID, ULONG, ULONG* bytes) override {
        if (!bytes) return E_POINTER;
        *bytes = 0;
        return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
    }
    STDMETHODIMP_(NTSTATUS) KsMethod(PKSMETHOD, ULONG, LPVOID, ULONG, ULONG* bytes) override {
        if (!bytes) return E_POINTER;
        *bytes = 0;
        return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
    }
    STDMETHODIMP_(NTSTATUS) KsEvent(PKSEVENT, ULONG, LPVOID, ULONG, ULONG* bytes) override {
        if (!bytes) return E_POINTER;
        *bytes = 0;
        return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
    }

private:
    void fillFrame(BYTE* dst, uint32_t required, bool rgb32);
    bool readShared(uint8_t* nv12);

    std::mutex _mu;
    ComPtr<IMFAttributes> _attrs;
    ComPtr<IMFMediaEventQueue> _queue;
    ComPtr<IMFStreamDescriptor> _descriptor;
    ComPtr<IMFMediaSource> _source;
    ComPtr<IMFVideoSampleAllocatorEx> _allocator;
    GUID _format = MFVideoFormat_NV12;
    MF_STREAM_STATE _state = MF_STREAM_STATE_STOPPED;
    std::vector<uint8_t> _nv12;
    std::vector<uint8_t> _rgb;

};

class MediaSource final : public RuntimeClass<RuntimeClassFlags<ClassicCom>,
    ChainInterfaces<IMFMediaSourceEx, IMFMediaSource, IMFMediaEventGenerator>, IMFGetService, IKsControl, IMFSampleAllocatorControl> {
public:
    MediaSource() { MFCreateAttributes(&_attrs, 8); }
    ~MediaSource() { Shutdown(); }

    HRESULT Initialize(IMFAttributes* activatorAttrs);

    // IMFMediaEventGenerator
    STDMETHOD(BeginGetEvent)(IMFAsyncCallback* cb, IUnknown* state) override {
        std::lock_guard<std::mutex> lk(_mu);
        return _queue ? _queue->BeginGetEvent(cb, state) : MF_E_SHUTDOWN;
    }
    STDMETHOD(EndGetEvent)(IMFAsyncResult* res, IMFMediaEvent** ev) override {
        if (!ev) return E_POINTER;
        *ev = nullptr;
        std::lock_guard<std::mutex> lk(_mu);
        return _queue ? _queue->EndGetEvent(res, ev) : MF_E_SHUTDOWN;
    }
    STDMETHOD(GetEvent)(DWORD flags, IMFMediaEvent** ev) override {
        if (!ev) return E_POINTER;
        *ev = nullptr;
        std::lock_guard<std::mutex> lk(_mu);
        return _queue ? _queue->GetEvent(flags, ev) : MF_E_SHUTDOWN;
    }
    STDMETHOD(QueueEvent)(MediaEventType met, REFGUID ext, HRESULT hr, const PROPVARIANT* pv) override {
        std::lock_guard<std::mutex> lk(_mu);
        return _queue ? _queue->QueueEventParamVar(met, ext, hr, pv) : MF_E_SHUTDOWN;
    }

    // IMFMediaSource
    STDMETHOD(CreatePresentationDescriptor)(IMFPresentationDescriptor** pp) override {
        if (!pp) return E_POINTER;
        *pp = nullptr;
        std::lock_guard<std::mutex> lk(_mu);
        if (!_descriptor) return MF_E_SHUTDOWN;
        return _descriptor.CopyTo(pp);
    }
    STDMETHOD(GetCharacteristics)(DWORD* chars) override {
        if (!chars) return E_POINTER;
        *chars = MFMEDIASOURCE_IS_LIVE;
        return S_OK;
    }
    STDMETHOD(Pause)() override { return MF_E_INVALID_STATE_TRANSITION; }
    STDMETHOD(Shutdown)() override;
    STDMETHOD(Start)(IMFPresentationDescriptor* pd, const GUID* timeFormat, const PROPVARIANT* startPos) override;
    STDMETHOD(Stop)() override;

    // IMFMediaSourceEx
    STDMETHOD(GetSourceAttributes)(IMFAttributes** pp) override {
        if (!pp) return E_POINTER;
        *pp = nullptr;
        if (!_attrs) return MF_E_SHUTDOWN;
        return _attrs.CopyTo(pp);
    }
    STDMETHOD(GetStreamAttributes)(DWORD id, IMFAttributes** pp) override {
        if (!pp) return E_POINTER;
        *pp = nullptr;
        if (!_stream || id != 0) return E_INVALIDARG;
        *pp = _stream->Attributes();
        (*pp)->AddRef();
        return S_OK;
    }
    STDMETHOD(SetD3DManager)(IUnknown*) override { return S_OK; }

    // IMFGetService
    STDMETHOD(GetService)(REFGUID, REFIID, LPVOID*) override { return MF_E_UNSUPPORTED_SERVICE; }

    // IMFSampleAllocatorControl
    STDMETHOD(SetDefaultAllocator)(DWORD id, IUnknown* allocator) override {
        if (id != 0 || !allocator) return E_INVALIDARG;
        return _stream ? _stream->SetAllocator(allocator) : MF_E_SHUTDOWN;
    }
    STDMETHOD(GetAllocatorUsage)(DWORD id, DWORD* inputId, MFSampleAllocatorUsage* usage) override {
        if (!inputId || !usage) return E_POINTER;
        if (id != 0) return E_INVALIDARG;
        *inputId = 0;
        *usage = _stream ? _stream->GetAllocatorUsage() : MFSampleAllocatorUsage_UsesProvidedAllocator;
        return S_OK;
    }

    // IKsControl
    STDMETHODIMP_(NTSTATUS) KsProperty(PKSPROPERTY, ULONG, LPVOID, ULONG, ULONG* bytes) override {
        if (!bytes) return E_POINTER;
        *bytes = 0;
        return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
    }
    STDMETHODIMP_(NTSTATUS) KsMethod(PKSMETHOD, ULONG, LPVOID, ULONG, ULONG* bytes) override {
        if (!bytes) return E_POINTER;
        *bytes = 0;
        return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
    }
    STDMETHODIMP_(NTSTATUS) KsEvent(PKSEVENT, ULONG, LPVOID, ULONG, ULONG* bytes) override {
        if (!bytes) return E_POINTER;
        *bytes = 0;
        return HRESULT_FROM_WIN32(ERROR_SET_NOT_FOUND);
    }

private:
    std::mutex _mu;
    ComPtr<IMFAttributes> _attrs;
    ComPtr<IMFMediaEventQueue> _queue;
    ComPtr<IMFPresentationDescriptor> _descriptor;
    ComPtr<MediaStream> _stream;

};

// ------------------------------------------------------------------------------------------------ MediaStream impl

static bool createVideoType(REFGUID subtype, uint32_t width, uint32_t height, IMFMediaType** out) {
    ComPtr<IMFMediaType> mt;
    if (FAILED(MFCreateMediaType(&mt))) return false;
    mt->SetGUID(MF_MT_MAJOR_TYPE, MFMediaType_Video);
    mt->SetGUID(MF_MT_SUBTYPE, subtype);
    MFSetAttributeSize(mt.Get(), MF_MT_FRAME_SIZE, width, height);
    MFSetAttributeRatio(mt.Get(), MF_MT_FRAME_RATE, 30, 1);
    MFSetAttributeRatio(mt.Get(), MF_MT_PIXEL_ASPECT_RATIO, 1, 1);
    mt->SetUINT32(MF_MT_INTERLACE_MODE, MFVideoInterlace_Progressive);
    mt->SetUINT32(MF_MT_ALL_SAMPLES_INDEPENDENT, TRUE);
    mt->SetUINT32(MF_MT_DEFAULT_STRIDE, subtype == MFVideoFormat_NV12 ? width : width * 4);
    mt->SetUINT32(MF_MT_AVG_BITRATE, width * height * (subtype == MFVideoFormat_NV12 ? 12 : 32));
    *out = mt.Detach();
    return true;
}

HRESULT MediaStream::Initialize(IMFMediaSource* source, int index) {
    _source = source;
    _attrs->SetGUID(MF_DEVICESTREAM_STREAM_CATEGORY, PINNAME_VIDEO_CAPTURE);
    _attrs->SetUINT32(MF_DEVICESTREAM_STREAM_ID, (UINT32)index);
    _attrs->SetUINT32(MF_DEVICESTREAM_FRAMESERVER_SHARED, 1);
    _attrs->SetUINT32(MF_DEVICESTREAM_ATTRIBUTE_FRAMESOURCE_TYPES, MFFrameSourceTypes_Color);
    HRESULT hr = MFCreateEventQueue(&_queue);
    if (FAILED(hr)) { return hr; }
    ComPtr<IMFMediaType> nv12, rgb;
    if (!createVideoType(MFVideoFormat_NV12, limitless_cam::kWidth, limitless_cam::kHeight, &nv12)) return E_FAIL;
    if (!createVideoType(MFVideoFormat_RGB32, limitless_cam::kWidth, limitless_cam::kHeight, &rgb)) return E_FAIL;
    IMFMediaType* types[2] = {nv12.Get(), rgb.Get()};
    hr = MFCreateStreamDescriptor((DWORD)index, 2, types, &_descriptor);
    if (FAILED(hr)) { return hr; }
    ComPtr<IMFMediaTypeHandler> handler;
    hr = _descriptor->GetMediaTypeHandler(&handler);
    if (FAILED(hr)) { return hr; }
    hr = handler->SetCurrentMediaType(nv12.Get());
    return hr;
}

HRESULT MediaStream::SetAllocator(IUnknown* allocator) {
    std::lock_guard<std::mutex> lk(_mu);
    _allocator.Reset();
    if (!allocator) return S_OK;
    return allocator->QueryInterface(IID_PPV_ARGS(&_allocator));
}

HRESULT MediaStream::Start(IMFMediaType* type) {
    if (!_queue) return MF_E_SHUTDOWN;
    if (type) type->GetGUID(MF_MT_SUBTYPE, &_format);
    if (_allocator) {
        if (!type) {
            ComPtr<IMFMediaTypeHandler> handler;
            ComPtr<IMFMediaType> cur;
            if (_descriptor && SUCCEEDED(_descriptor->GetMediaTypeHandler(&handler)) && SUCCEEDED(handler->GetCurrentMediaType(&cur)))
                type = cur.Get();
        }
        if (type) {
            HRESULT hr = _allocator->InitializeSampleAllocator(10, type);
            if (FAILED(hr)) return hr;
        }
    }
    _queue->QueueEventParamVar(MEStreamStarted, GUID_NULL, S_OK, nullptr);
    _state = MF_STREAM_STATE_RUNNING;
    return S_OK;
}

HRESULT MediaStream::Stop() {
    if (!_queue) return MF_E_SHUTDOWN;
    if (_allocator) _allocator->UninitializeSampleAllocator();
    _queue->QueueEventParamVar(MEStreamStopped, GUID_NULL, S_OK, nullptr);
    _state = MF_STREAM_STATE_STOPPED;
    return S_OK;
}

void MediaStream::Shutdown() {
    if (_queue) {
        _queue->Shutdown();
        _queue.Reset();
    }
    _allocator.Reset();
    _descriptor.Reset();
    _source.Reset();
    _attrs.Reset();
}

bool MediaStream::readShared(uint8_t* nv12) {
    HANDLE file = CreateFileW(limitless_cam::kFrameFilePath, GENERIC_READ,
                              FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    HANDLE map = CreateFileMappingW(file, nullptr, PAGE_READONLY, 0, 0, nullptr);
    CloseHandle(file);
    if (!map) return false;
    const uint8_t* view = (const uint8_t*)MapViewOfFile(map, FILE_MAP_READ, 0, 0, limitless_cam::kMappingBytes);
    CloseHandle(map);
    if (!view) return false;
    bool ok = false;
    const auto* hdr = (const limitless_cam::SharedHeader*)view;
    auto* seqPtr = const_cast<uint64_t*>(&hdr->seq);
    for (int attempt = 0; attempt < 4 && !ok; attempt++) {
        std::atomic_ref<uint64_t> seq(*seqPtr);
        uint64_t s1 = seq.load(std::memory_order_acquire);
        if (s1 == 0 || (s1 & 1ULL)) continue;
        if (hdr->magic == limitless_cam::kMagic && hdr->version == limitless_cam::kVersion &&
            hdr->width == limitless_cam::kWidth && hdr->height == limitless_cam::kHeight &&
            hdr->format == limitless_cam::kFormatNv12 && hdr->active != 0) {
            memcpy(nv12, view + limitless_cam::kHeaderBytes, limitless_cam::kFrameBytes);
            std::atomic_thread_fence(std::memory_order_acquire);
            uint64_t s2 = seq.load(std::memory_order_acquire);
            if (s1 == s2) ok = true;
        } else {
            break;
        }
    }
    UnmapViewOfFile(view);
    return ok;
}

void MediaStream::fillFrame(BYTE* dst, uint32_t required, bool rgb32) {
    const uint32_t W = limitless_cam::kWidth, H = limitless_cam::kHeight;
    _nv12.resize(limitless_cam::kFrameBytes);
    const bool have = readShared(_nv12.data());
    if (!rgb32) {
        if (have) memcpy(dst, _nv12.data(), std::min<uint32_t>(required, (uint32_t)limitless_cam::kFrameBytes));
        else memset(dst, 0, std::min<uint32_t>(required, (uint32_t)limitless_cam::kFrameBytes));
        if (!have && required >= W * H) {
            // Studio-range black NV12 (Y=16, UV=128) instead of zero if reader expects valid range.
            memset(dst, 16, W * H);
            memset(dst + W * H, 128, required - W * H);
        }
        return;
    }
    _rgb.resize((size_t)W * H * 4);
    if (!have) memset(_rgb.data(), 16, W * H);
    else memcpy(_rgb.data(), _nv12.data(), W * H); // temp luma store (same size prefix)
    const uint8_t* Y = _rgb.data();
    const uint8_t* UV = have ? (_nv12.data() + W * H) : nullptr;
    uint8_t* out = dst;
    for (uint32_t y = 0; y < H; y++) {
        const uint8_t* yrow = Y + (size_t)y * W;
        const uint8_t* uvrow = UV ? (UV + (size_t)(y >> 1) * W) : nullptr;
        uint8_t* orow = out + (size_t)y * W * 4;
        for (uint32_t x = 0; x < W; x++) {
            int c = yrow[x] - 16;
            if (c < 0) c = 0;
            int d = 128, e = 128;
            if (uvrow) {
                d = (int)uvrow[(x & ~1u)] - 128;
                e = (int)uvrow[(x & ~1u) + 1] - 128;
            }
            int r = (298 * c + 409 * e + 128) >> 8;
            int g = (298 * c - 100 * d - 208 * e + 128) >> 8;
            int b = (298 * c + 516 * d + 128) >> 8;
            r = std::clamp(r, 0, 255);
            g = std::clamp(g, 0, 255);
            b = std::clamp(b, 0, 255);
            orow[x * 4 + 0] = (uint8_t)b;
            orow[x * 4 + 1] = (uint8_t)g;
            orow[x * 4 + 2] = (uint8_t)r;
            orow[x * 4 + 3] = 255;
        }
    }
    memcpy(dst, _rgb.data(), 0); // no-op; _rgb used as temp luma above; actual output written directly to dst
    (void)required;
}

STDMETHODIMP MediaStream::RequestSample(IUnknown* pToken) {
    std::lock_guard<std::mutex> lk(_mu);
    if (!_queue) return MF_E_SHUTDOWN;
    const bool rgb32 = (_format == MFVideoFormat_RGB32);
    const uint32_t need = rgb32 ? limitless_cam::kWidth * limitless_cam::kHeight * 4 : (uint32_t)limitless_cam::kFrameBytes;

    ComPtr<IMFSample> sample;
    ComPtr<IMFMediaBuffer> buf;
    BYTE* ptr = nullptr;
    DWORD maxLen = 0, curLen = 0;
    if (_allocator) {
        if (SUCCEEDED(_allocator->AllocateSample(&sample)) && sample &&
            SUCCEEDED(sample->GetBufferByIndex(0, &buf)) && buf &&
            SUCCEEDED(buf->Lock(&ptr, &maxLen, &curLen)) && ptr && maxLen >= need) {
            // use provided sample/buffer
        } else {
            if (buf && ptr) { buf->Unlock(); ptr = nullptr; }
            buf.Reset();
            sample.Reset();
        }
    }
    if (!sample) {
        if (FAILED(MFCreateSample(&sample))) return E_FAIL;
        if (FAILED(MFCreateMemoryBuffer(need, &buf))) return E_FAIL;
        if (FAILED(sample->AddBuffer(buf.Get()))) return E_FAIL;
        if (FAILED(buf->Lock(&ptr, &maxLen, &curLen)) || !ptr || maxLen < need) return E_FAIL;
    }
    fillFrame(ptr, need, rgb32);
    buf->Unlock();
    buf->SetCurrentLength(need);
    sample->SetSampleTime(MFGetSystemTime());
    sample->SetSampleDuration(333333);
    if (pToken) sample->SetUnknown(MFSampleExtension_Token, pToken);
    return _queue->QueueEventParamUnk(MEMediaSample, GUID_NULL, S_OK, sample.Get());
}

// ------------------------------------------------------------------------------------------------ MediaSource impl

static bool makeSensorProfile(REFGUID profileId, int streamId, const wchar_t* filter, ComPtr<IMFSensorProfileCollection> coll) {
    ComPtr<IMFSensorProfile> prof;
    if (FAILED(MFCreateSensorProfile(profileId, 0, nullptr, &prof)) || !prof) return false;
    if (filter) {
        HRESULT hr = prof->AddProfileFilter((DWORD)streamId, filter);
        if (FAILED(hr)) return false;
    }
    return SUCCEEDED(coll->AddProfile(prof.Get()));
}

HRESULT MediaSource::Initialize(IMFAttributes* activatorAttrs) {
    if (activatorAttrs) activatorAttrs->CopyAllItems(_attrs.Get());
    ComPtr<IMFSensorProfileCollection> coll;
    if (SUCCEEDED(MFCreateSensorProfileCollection(&coll)) && coll) {
        makeSensorProfile(KSCAMERAPROFILE_Legacy, 0, L"((RES==;FRT<=30,1;SUT==))", coll);
        makeSensorProfile(KSCAMERAPROFILE_HighFrameRate, 0, L"((RES==;FRT>=60,1;SUT==))", coll);
        _attrs->SetUnknown(MF_DEVICEMFT_SENSORPROFILE_COLLECTION, coll.Get());
    }
    _stream = Make<MediaStream>();
    if (!_stream) { return E_OUTOFMEMORY; }
    HRESULT hr = _stream->Initialize(static_cast<IMFMediaSource*>(this), 0);
    if (FAILED(hr)) { return hr; }
    ComPtr<IMFStreamDescriptor> sd;
    hr = _stream->GetStreamDescriptor(&sd);
    if (FAILED(hr)) { return hr; }
    IMFStreamDescriptor* sds[1] = {sd.Get()};
    hr = MFCreatePresentationDescriptor(1, sds, &_descriptor);
    if (FAILED(hr)) { return hr; }
    hr = MFCreateEventQueue(&_queue);
    if (FAILED(hr)) { return hr; }
    hr = _descriptor->SelectStream(0);
    return hr;
}

STDMETHODIMP MediaSource::Shutdown() {
    std::lock_guard<std::mutex> lk(_mu);
    if (!_queue) return MF_E_SHUTDOWN;
    _queue->Shutdown();
    _queue.Reset();
    if (_stream) _stream->Shutdown();
    _stream.Reset();
    _descriptor.Reset();
    _attrs.Reset();
    return S_OK;
}

STDMETHODIMP MediaSource::Start(IMFPresentationDescriptor* pd, const GUID* timeFormat, const PROPVARIANT* startPos) {
    if (!pd || !startPos) return E_POINTER;
    if (timeFormat && *timeFormat != GUID_NULL) return E_INVALIDARG;
    std::lock_guard<std::mutex> lk(_mu);
    if (!_queue || !_descriptor || !_stream) return MF_E_SHUTDOWN;
    DWORD count = 0;
    HRESULT hr = pd->GetStreamDescriptorCount(&count);
    if (FAILED(hr)) return hr;
    if (count != 1) return E_INVALIDARG;
    BOOL selected = FALSE;
    ComPtr<IMFStreamDescriptor> desc;
    hr = pd->GetStreamDescriptorByIndex(0, &selected, &desc);
    if (FAILED(hr)) return hr;
    if (selected) {
        _descriptor->SelectStream(0);
        ComPtr<IUnknown> unk;
        hr = _stream->QueryInterface(IID_PPV_ARGS(&unk));
        if (FAILED(hr)) return hr;
        hr = _queue->QueueEventParamUnk(MENewStream, GUID_NULL, S_OK, unk.Get());
        if (FAILED(hr)) return hr;
        ComPtr<IMFMediaTypeHandler> handler;
        ComPtr<IMFMediaType> type;
        if (SUCCEEDED(desc->GetMediaTypeHandler(&handler)) && SUCCEEDED(handler->GetCurrentMediaType(&type)))
            hr = _stream->Start(type.Get());
        else
            hr = _stream->Start(nullptr);
        if (FAILED(hr)) return hr;
        _stream->SetStreamState(MF_STREAM_STATE_RUNNING);
    } else {
        _descriptor->DeselectStream(0);
        _stream->Stop();
    }
    PROPVARIANT time;
    PropVariantInit(&time);
    time.vt = VT_I8;
    time.hVal.QuadPart = MFGetSystemTime();
    hr = _queue->QueueEventParamVar(MESourceStarted, GUID_NULL, S_OK, &time);
    PropVariantClear(&time);
    return hr;
}

STDMETHODIMP MediaSource::Stop() {
    std::lock_guard<std::mutex> lk(_mu);
    if (!_queue || !_descriptor) return MF_E_SHUTDOWN;
    if (_stream) _stream->Stop();
    _descriptor->DeselectStream(0);
    PROPVARIANT time;
    PropVariantInit(&time);
    time.vt = VT_I8;
    time.hVal.QuadPart = MFGetSystemTime();
    HRESULT hr = _queue->QueueEventParamVar(MESourceStopped, GUID_NULL, S_OK, &time);
    PropVariantClear(&time);
    return hr;
}

// ------------------------------------------------------------------------------------------------ Activator / COM

class MediaActivator final : public RuntimeClass<RuntimeClassFlags<ClassicCom>,
    ChainInterfaces<IMFActivate, IMFAttributes>> {
public:
    MediaActivator() { MFCreateAttributes(&_attrs, 8); }

    HRESULT Initialize() {
        _attrs->SetUINT32(MF_VIRTUALCAMERA_PROVIDE_ASSOCIATED_CAMERA_SOURCES, 1);
        _attrs->SetGUID(MFT_TRANSFORM_CLSID_Attribute, CLSID_LimitlessVCam);
        _source = Make<MediaSource>();
        if (!_source) return E_OUTOFMEMORY;
        return _source->Initialize(_attrs.Get());
    }

    STDMETHODIMP ActivateObject(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (!_source) return E_FAIL;
        return _source->QueryInterface(riid, ppv);
    }
    STDMETHODIMP ShutdownObject() override { return S_OK; }
    STDMETHODIMP DetachObject() override { _source.Reset(); return S_OK; }

private:
    ComPtr<IMFAttributes> _attrs;
    ComPtr<MediaSource> _source;

public:
    ATTR_METHODS
};

class ClassFactory final : public RuntimeClass<RuntimeClassFlags<ClassicCom>, IClassFactory> {
public:
    STDMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        *ppv = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        auto act = Make<MediaActivator>();
        if (!act) return E_OUTOFMEMORY;
        HRESULT hr = act->Initialize();
        if (FAILED(hr)) return hr;
        return act->QueryInterface(riid, ppv);
    }
    STDMETHODIMP LockServer(BOOL) override { return S_OK; }
};

BOOL APIENTRY DllMain(HMODULE mod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = mod;
        DisableThreadLibraryCalls(mod);
    }
    return TRUE;
}

STDAPI DllCanUnloadNow() { return S_FALSE; }

STDAPI DllGetClassObject(REFCLSID clsid, REFIID riid, LPVOID* ppv) {
    if (!ppv) return E_POINTER;
    *ppv = nullptr;
    if (clsid != CLSID_LimitlessVCam) return CLASS_E_CLASSNOTAVAILABLE;
    auto cf = Make<ClassFactory>();
    if (!cf) return E_OUTOFMEMORY;
    return cf->QueryInterface(riid, ppv);
}

STDAPI DllRegisterServer() {
    wchar_t path[MAX_PATH] = {};
    DWORD n = GetModuleFileNameW(g_module, path, MAX_PATH);
    if (!n || n >= MAX_PATH) return E_FAIL;
    std::wstring key = std::wstring(L"Software\\Classes\\CLSID\\") + kClsidStr + L"\\InprocServer32";
    HKEY hk = nullptr;
    LONG rc = RegCreateKeyExW(HKEY_LOCAL_MACHINE, key.c_str(), 0, nullptr, 0, KEY_WRITE, nullptr, &hk, nullptr);
    if (rc != ERROR_SUCCESS) return HRESULT_FROM_WIN32(rc);
    DWORD bytes = (DWORD)((wcslen(path) + 1) * sizeof(wchar_t));
    rc = RegSetValueExW(hk, nullptr, 0, REG_SZ, (const BYTE*)path, bytes);
    const wchar_t* threading = L"Both";
    if (rc == ERROR_SUCCESS)
        rc = RegSetValueExW(hk, L"ThreadingModel", 0, REG_SZ, (const BYTE*)threading, (DWORD)((wcslen(threading) + 1) * sizeof(wchar_t)));
    RegCloseKey(hk);
    return rc == ERROR_SUCCESS ? S_OK : HRESULT_FROM_WIN32(rc);
}

STDAPI DllUnregisterServer() {
    std::wstring key = std::wstring(L"Software\\Classes\\CLSID\\") + kClsidStr;
    LONG rc = RegDeleteTreeW(HKEY_LOCAL_MACHINE, key.c_str());
    return (rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND) ? S_OK : HRESULT_FROM_WIN32(rc);
}
