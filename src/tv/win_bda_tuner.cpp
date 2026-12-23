#ifdef _WIN32

#include "tv/win_bda_tuner.hpp"
#include "tv/driver_manager.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif

#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <shellapi.h>
#include <setupapi.h>
#include <dshow.h>
#include <ks.h>
#include <ksmedia.h>
#include <bdatypes.h>
#include <bdamedia.h>
#include <bdaiface.h>
#include <tuner.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <cwctype>
#include <deque>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace nesdr {
namespace {

// Well-known DirectShow/BDA GUIDs kept explicit so MinGW-w64 static linking never
// depends on optional SDK GUID export tables.
// {62BE5D10-60EB-11d0-BD3B-00A0C911CE86}
constexpr GUID kClsidSystemDeviceEnum = {
    0x62be5d10, 0x60eb, 0x11d0, {0xbd, 0x3b, 0x00, 0xa0, 0xc9, 0x11, 0xce, 0x86}};
// {E436EBB3-524F-11CE-9F53-0020AF0BA770}
constexpr GUID kClsidFilterGraph = {
    0xe436ebb3, 0x524f, 0x11ce, {0x9f, 0x53, 0x00, 0x20, 0xaf, 0x0b, 0xa7, 0x70}};
// {B2F3A67C-29DA-4C78-8831-091ED509A475} Microsoft Network Provider (Vista+)
constexpr GUID kClsidNetworkProvider = {
    0xb2f3a67c, 0x29da, 0x4c78, {0x88, 0x31, 0x09, 0x1e, 0xd5, 0x09, 0xa4, 0x75}};
// {216C62DF-6D7F-4E9A-8571-05F14EDB766A} Legacy DVB-T Network Provider
constexpr GUID kClsidDvbtNetworkProvider = {
    0x216c62df, 0x6d7f, 0x4e9a, {0x85, 0x71, 0x05, 0xf1, 0x4e, 0xdb, 0x76, 0x6a}};
// {C6B14B32-76AA-4A86-A7AC-5C79AAF58DA7}
constexpr GUID kClsidDvbTuningSpace = {
    0xc6b14b32, 0x76aa, 0x4a86, {0xa7, 0xac, 0x5c, 0x79, 0xaa, 0xf5, 0x8d, 0xa7}};
// {9CD64701-BDF3-4D14-8E03-F12983D86664}
constexpr GUID kClsidDvbtLocator = {
    0x9cd64701, 0xbdf3, 0x4d14, {0x8e, 0x03, 0xf1, 0x29, 0x83, 0xd8, 0x66, 0x64}};
// {71985F48-1CA1-11D3-9CC8-00C04F7971E0} KSCATEGORY_BDA_NETWORK_TUNER
constexpr GUID kCategoryBdaNetworkTuner = {
    0x71985f48, 0x1ca1, 0x11d3, {0x9c, 0xc8, 0x00, 0xc0, 0x4f, 0x79, 0x71, 0xe0}};
// {FD0A5AF4-B41D-11D2-9C95-00C04F7971E0} KSCATEGORY_BDA_RECEIVER_COMPONENT
constexpr GUID kCategoryBdaReceiverComponent = {
    0xfd0a5af4, 0xb41d, 0x11d2, {0x9c, 0x95, 0x00, 0xc0, 0x4f, 0x79, 0x71, 0xe0}};
// {E436EB83-524F-11CE-9F53-0020AF0BA770} MEDIATYPE_Stream
constexpr GUID kMediaTypeStream = {
    0xe436eb83, 0x524f, 0x11ce, {0x9f, 0x53, 0x00, 0x20, 0xaf, 0x0b, 0xa7, 0x70}};
// {E06D8023-DB46-11CF-B4D1-00805F6CBBEA} MEDIASUBTYPE_MPEG2_TRANSPORT
constexpr GUID kMediaSubtypeMpeg2Transport = {
    0xe06d8023, 0xdb46, 0x11cf, {0xb4, 0xd1, 0x00, 0x80, 0x5f, 0x6c, 0xbb, 0xea}};
// {F4AEB342-0329-4FDD-A8FD-4AFF4926C978} KSDATAFORMAT_SUBTYPE_BDA_MPEG2_TRANSPORT
constexpr GUID kMediaSubtypeBdaMpeg2Transport = {
    0xf4aeb342, 0x0329, 0x4fdd, {0xa8, 0xfd, 0x4a, 0xff, 0x49, 0x26, 0xc9, 0x78}};
// Custom CLSID for our in-process MPEG-2 TS sink filter
// {5A79C5B1-3C4A-4B54-9D08-7E2E4A293283}
constexpr GUID kClsidNesdrTsSink = {
    0x5a79c5b1, 0x3c4a, 0x4b54, {0x9d, 0x08, 0x7e, 0x2e, 0x4a, 0x29, 0x32, 0x83}};

class ComInitGuard {
public:
    ComInitGuard() {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        shouldUninit_ = SUCCEEDED(hr);
    }
    ~ComInitGuard() {
        if (shouldUninit_) CoUninitialize();
    }
    ComInitGuard(const ComInitGuard&) = delete;
    ComInitGuard& operator=(const ComInitGuard&) = delete;

private:
    bool shouldUninit_ = false;
};

template <typename T>
void safeRelease(T*& ptr) {
    if (ptr) {
        ptr->Release();
        ptr = nullptr;
    }
}

std::string wideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    const int needed = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), out.data(), needed, nullptr, nullptr);
    return out;
}

std::wstring utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int needed = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), needed);
    return out;
}

std::string toLowerAscii(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

bool isPreferredTunerName(const std::string& name) {
    const std::string low = toLowerAscii(name);
    return low.find("realtek") != std::string::npos ||
           low.find("rtl2832") != std::string::npos ||
           low.find("2832") != std::string::npos ||
           low.find("2838") != std::string::npos ||
           low.find("dvb-t") != std::string::npos ||
           low.find("dvbt") != std::string::npos;
}

std::string readMonikerFriendlyName(IMoniker* moniker) {
    if (!moniker) return {};
    IPropertyBag* bag = nullptr;
    if (FAILED(moniker->BindToStorage(nullptr, nullptr, IID_IPropertyBag, reinterpret_cast<void**>(&bag))) || !bag) {
        return {};
    }
    VARIANT var;
    VariantInit(&var);
    std::string name;
    if (SUCCEEDED(bag->Read(L"FriendlyName", &var, nullptr)) && var.vt == VT_BSTR && var.bstrVal) {
        name = wideToUtf8(std::wstring(var.bstrVal, SysStringLen(var.bstrVal)));
    }
    VariantClear(&var);
    bag->Release();
    return name;
}

// ---------------------------------------------------------------------------
// Thread-safe MPEG-2 TS byte queue shared between DirectShow streaming thread
// and DvbtEngine scan/playback consumer threads.
// ---------------------------------------------------------------------------
class TsPacketQueue {
public:
    static constexpr size_t kMaxBytes = 4u * 1024u * 1024u;

    void push(const uint8_t* data, size_t len) {
        if (!data || len == 0) return;
        std::lock_guard<std::mutex> lock(mu_);
        if (closed_) return;
        if (buf_.size() + len > kMaxBytes) {
            const size_t drop = std::min(buf_.size(), (buf_.size() + len) - kMaxBytes);
            buf_.erase(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(drop));
        }
        buf_.insert(buf_.end(), data, data + len);
        totalBytes_ += len;
        cv_.notify_one();
    }

    size_t pop(uint8_t* dst, size_t maxBytes, int timeoutMs) {
        if (!dst || maxBytes == 0) return 0;
        std::unique_lock<std::mutex> lock(mu_);
        if (buf_.empty() && !closed_ && timeoutMs > 0) {
            cv_.wait_for(lock, std::chrono::milliseconds(timeoutMs), [this] { return !buf_.empty() || closed_; });
        }
        if (buf_.empty()) return 0;
        const size_t take = std::min(maxBytes, buf_.size());
        std::copy_n(buf_.begin(), take, dst);
        buf_.erase(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(take));
        return take;
    }

    void reset() {
        std::lock_guard<std::mutex> lock(mu_);
        buf_.clear();
        totalBytes_ = 0;
        closed_ = false;
    }

    void close() {
        std::lock_guard<std::mutex> lock(mu_);
        closed_ = true;
        cv_.notify_all();
    }

    uint64_t totalBytes() const {
        std::lock_guard<std::mutex> lock(mu_);
        return totalBytes_;
    }

private:
    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::deque<uint8_t> buf_;
    uint64_t totalBytes_ = 0;
    bool closed_ = false;
};

// ---------------------------------------------------------------------------
// Minimal DirectShow AM_MEDIA_TYPE helpers
// ---------------------------------------------------------------------------
void freeMediaTypeFields(AM_MEDIA_TYPE& mt) {
    if (mt.cbFormat != 0 && mt.pbFormat) {
        CoTaskMemFree(mt.pbFormat);
        mt.pbFormat = nullptr;
        mt.cbFormat = 0;
    }
    if (mt.pUnk) {
        mt.pUnk->Release();
        mt.pUnk = nullptr;
    }
}

void copyMediaTypeFields(AM_MEDIA_TYPE& dst, const AM_MEDIA_TYPE& src) {
    freeMediaTypeFields(dst);
    dst = src;
    dst.pbFormat = nullptr;
    dst.pUnk = nullptr;
    if (src.cbFormat > 0 && src.pbFormat) {
        dst.pbFormat = static_cast<BYTE*>(CoTaskMemAlloc(src.cbFormat));
        if (dst.pbFormat) {
            std::memcpy(dst.pbFormat, src.pbFormat, src.cbFormat);
        } else {
            dst.cbFormat = 0;
        }
    }
    if (src.pUnk) {
        dst.pUnk = src.pUnk;
        dst.pUnk->AddRef();
    }
}

AM_MEDIA_TYPE* allocTsMediaType(const GUID& subtype) {
    auto* mt = static_cast<AM_MEDIA_TYPE*>(CoTaskMemAlloc(sizeof(AM_MEDIA_TYPE)));
    if (!mt) return nullptr;
    std::memset(mt, 0, sizeof(AM_MEDIA_TYPE));
    mt->majortype = kMediaTypeStream;
    mt->subtype = subtype;
    mt->bFixedSizeSamples = FALSE;
    mt->bTemporalCompression = FALSE;
    mt->lSampleSize = 188;
    mt->formattype = GUID_NULL;
    return mt;
}

// ---------------------------------------------------------------------------
// Lightweight COM IEnumMediaTypes for TsSinkInputPin
// ---------------------------------------------------------------------------
class TsEnumMediaTypes final : public IEnumMediaTypes {
public:
    explicit TsEnumMediaTypes(ULONG pos = 0) : ref_(1), pos_(pos) {}

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IEnumMediaTypes) {
            *ppv = static_cast<IEnumMediaTypes*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(++ref_); }
    ULONG STDMETHODCALLTYPE Release() override {
        const long r = --ref_;
        if (r == 0) delete this;
        return static_cast<ULONG>(r);
    }

    HRESULT STDMETHODCALLTYPE Next(ULONG cMediaTypes, AM_MEDIA_TYPE** ppMediaTypes, ULONG* pcFetched) override {
        if (!ppMediaTypes) return E_POINTER;
        if (cMediaTypes != 1 && !pcFetched) return E_INVALIDARG;
        static const GUID kSubtypes[3] = {
            kMediaSubtypeMpeg2Transport,
            kMediaSubtypeBdaMpeg2Transport,
            GUID_NULL,
        };
        ULONG fetched = 0;
        while (fetched < cMediaTypes && pos_ < 3) {
            AM_MEDIA_TYPE* mt = allocTsMediaType(kSubtypes[pos_]);
            if (!mt) return E_OUTOFMEMORY;
            ppMediaTypes[fetched++] = mt;
            ++pos_;
        }
        if (pcFetched) *pcFetched = fetched;
        return fetched == cMediaTypes ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Skip(ULONG cMediaTypes) override {
        pos_ += cMediaTypes;
        return pos_ <= 3 ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Reset() override {
        pos_ = 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Clone(IEnumMediaTypes** ppEnum) override {
        if (!ppEnum) return E_POINTER;
        *ppEnum = new TsEnumMediaTypes(pos_);
        return S_OK;
    }

private:
    std::atomic<long> ref_;
    ULONG pos_ = 0;
};

class TsSinkFilter;

// ---------------------------------------------------------------------------
// Lightweight COM IPin + IMemInputPin receiving raw MPEG-2 TS samples
// ---------------------------------------------------------------------------
class TsSinkInputPin final : public IPin, public IMemInputPin {
public:
    TsSinkInputPin(TsSinkFilter* filter, std::shared_ptr<TsPacketQueue> queue)
        : filter_(filter), queue_(std::move(queue)) {
        std::memset(&mt_, 0, sizeof(mt_));
    }
    ~TsSinkInputPin() {
        safeRelease(connected_);
        safeRelease(allocator_);
        freeMediaTypeFields(mt_);
    }

    // IUnknown delegates lifetime to parent filter.
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override;
    ULONG STDMETHODCALLTYPE AddRef() override;
    ULONG STDMETHODCALLTYPE Release() override;

    // IPin
    HRESULT STDMETHODCALLTYPE Connect(IPin*, const AM_MEDIA_TYPE*) override { return E_UNEXPECTED; }

    HRESULT STDMETHODCALLTYPE ReceiveConnection(IPin* pConnector, const AM_MEDIA_TYPE* pmt) override {
        if (!pConnector || !pmt) return E_POINTER;
        std::lock_guard<std::mutex> lock(mu_);
        if (connected_) return VFW_E_ALREADY_CONNECTED;
        if (QueryAccept(pmt) != S_OK) return VFW_E_TYPE_NOT_ACCEPTED;
        connected_ = pConnector;
        connected_->AddRef();
        copyMediaTypeFields(mt_, *pmt);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Disconnect() override {
        std::lock_guard<std::mutex> lock(mu_);
        if (!connected_) return S_FALSE;
        safeRelease(connected_);
        safeRelease(allocator_);
        freeMediaTypeFields(mt_);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE ConnectedTo(IPin** pPin) override {
        if (!pPin) return E_POINTER;
        std::lock_guard<std::mutex> lock(mu_);
        *pPin = connected_;
        if (!connected_) return VFW_E_NOT_CONNECTED;
        connected_->AddRef();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE ConnectionMediaType(AM_MEDIA_TYPE* pmt) override {
        if (!pmt) return E_POINTER;
        std::lock_guard<std::mutex> lock(mu_);
        if (!connected_) return VFW_E_NOT_CONNECTED;
        std::memset(pmt, 0, sizeof(AM_MEDIA_TYPE));
        copyMediaTypeFields(*pmt, mt_);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE QueryPinInfo(PIN_INFO* pInfo) override;

    HRESULT STDMETHODCALLTYPE QueryDirection(PIN_DIRECTION* pPinDir) override {
        if (!pPinDir) return E_POINTER;
        *pPinDir = PINDIR_INPUT;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE QueryId(LPWSTR* Id) override {
        if (!Id) return E_POINTER;
        const wchar_t* name = L"TSIn";
        const size_t bytes = (std::wcslen(name) + 1) * sizeof(wchar_t);
        *Id = static_cast<LPWSTR>(CoTaskMemAlloc(bytes));
        if (!*Id) return E_OUTOFMEMORY;
        std::memcpy(*Id, name, bytes);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE QueryAccept(const AM_MEDIA_TYPE* pmt) override {
        if (!pmt) return E_POINTER;
        if (pmt->majortype == kMediaTypeStream || pmt->majortype == GUID_NULL) {
            if (pmt->subtype == kMediaSubtypeMpeg2Transport ||
                pmt->subtype == kMediaSubtypeBdaMpeg2Transport ||
                pmt->subtype == GUID_NULL) {
                return S_OK;
            }
        }
        return S_FALSE;
    }

    HRESULT STDMETHODCALLTYPE EnumMediaTypes(IEnumMediaTypes** ppEnum) override {
        if (!ppEnum) return E_POINTER;
        *ppEnum = new TsEnumMediaTypes(0);
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE QueryInternalConnections(IPin**, ULONG*) override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE EndOfStream() override { return S_OK; }
    HRESULT STDMETHODCALLTYPE BeginFlush() override {
        flushing_ = true;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE EndFlush() override {
        flushing_ = false;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE NewSegment(REFERENCE_TIME, REFERENCE_TIME, double) override { return S_OK; }

    // IMemInputPin
    HRESULT STDMETHODCALLTYPE GetAllocator(IMemAllocator** ppAllocator) override {
        if (!ppAllocator) return E_POINTER;
        std::lock_guard<std::mutex> lock(mu_);
        if (allocator_) {
            *ppAllocator = allocator_;
            allocator_->AddRef();
            return S_OK;
        }
        return VFW_E_NO_ALLOCATOR;
    }

    HRESULT STDMETHODCALLTYPE NotifyAllocator(IMemAllocator* pAllocator, BOOL) override {
        std::lock_guard<std::mutex> lock(mu_);
        safeRelease(allocator_);
        allocator_ = pAllocator;
        if (allocator_) allocator_->AddRef();
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE GetAllocatorRequirements(ALLOCATOR_PROPERTIES* pProps) override {
        if (!pProps) return E_POINTER;
        pProps->cBuffers = 16;
        pProps->cbBuffer = 188 * 256;
        pProps->cbAlign = 1;
        pProps->cbPrefix = 0;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE Receive(IMediaSample* pSample) override {
        if (!pSample) return E_POINTER;
        if (flushing_.load()) return S_FALSE;
        BYTE* data = nullptr;
        if (FAILED(pSample->GetPointer(&data)) || !data) return S_OK;
        const long len = pSample->GetActualDataLength();
        if (len > 0 && queue_) {
            queue_->push(reinterpret_cast<const uint8_t*>(data), static_cast<size_t>(len));
        }
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE ReceiveMultiple(IMediaSample** pSamples, long nSamples, long* nSamplesProcessed) override {
        long done = 0;
        for (long i = 0; i < nSamples; ++i) {
            if (FAILED(Receive(pSamples[i]))) break;
            ++done;
        }
        if (nSamplesProcessed) *nSamplesProcessed = done;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE ReceiveCanBlock() override { return S_FALSE; }

private:
    TsSinkFilter* filter_ = nullptr;
    std::shared_ptr<TsPacketQueue> queue_;
    mutable std::mutex mu_;
    IPin* connected_ = nullptr;
    IMemAllocator* allocator_ = nullptr;
    AM_MEDIA_TYPE mt_{};
    std::atomic<bool> flushing_{false};
};

class TsEnumPins final : public IEnumPins {
public:
    TsEnumPins(IPin* pin, ULONG pos = 0) : ref_(1), pin_(pin), pos_(pos) {
        if (pin_) pin_->AddRef();
    }
    ~TsEnumPins() { safeRelease(pin_); }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IEnumPins) {
            *ppv = static_cast<IEnumPins*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(++ref_); }
    ULONG STDMETHODCALLTYPE Release() override {
        const long r = --ref_;
        if (r == 0) delete this;
        return static_cast<ULONG>(r);
    }

    HRESULT STDMETHODCALLTYPE Next(ULONG cPins, IPin** ppPins, ULONG* pcFetched) override {
        if (!ppPins) return E_POINTER;
        if (cPins != 1 && !pcFetched) return E_INVALIDARG;
        ULONG fetched = 0;
        if (pos_ == 0 && cPins > 0 && pin_) {
            ppPins[0] = pin_;
            pin_->AddRef();
            fetched = 1;
            pos_ = 1;
        }
        if (pcFetched) *pcFetched = fetched;
        return fetched == cPins ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Skip(ULONG cPins) override {
        pos_ += cPins;
        return pos_ <= 1 ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Reset() override {
        pos_ = 0;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Clone(IEnumPins** ppEnum) override {
        if (!ppEnum) return E_POINTER;
        *ppEnum = new TsEnumPins(pin_, pos_);
        return S_OK;
    }

private:
    std::atomic<long> ref_;
    IPin* pin_ = nullptr;
    ULONG pos_ = 0;
};

// ---------------------------------------------------------------------------
// Lightweight COM IBaseFilter MPEG-2 TS Sink Filter
// ---------------------------------------------------------------------------
class TsSinkFilter final : public IBaseFilter {
public:
    explicit TsSinkFilter(std::shared_ptr<TsPacketQueue> queue)
        : ref_(1), pin_(this, std::move(queue)) {}
    ~TsSinkFilter() { safeRelease(clock_); }

    IPin* inputPin() { return &pin_; }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IPersist || riid == IID_IMediaFilter || riid == IID_IBaseFilter) {
            *ppv = static_cast<IBaseFilter*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return static_cast<ULONG>(++ref_); }
    ULONG STDMETHODCALLTYPE Release() override {
        const long r = --ref_;
        if (r == 0) delete this;
        return static_cast<ULONG>(r);
    }

    // IPersist
    HRESULT STDMETHODCALLTYPE GetClassID(CLSID* pClassID) override {
        if (!pClassID) return E_POINTER;
        *pClassID = kClsidNesdrTsSink;
        return S_OK;
    }

    // IMediaFilter
    HRESULT STDMETHODCALLTYPE Stop() override {
        state_ = State_Stopped;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Pause() override {
        state_ = State_Paused;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Run(REFERENCE_TIME) override {
        state_ = State_Running;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetState(DWORD, FILTER_STATE* State) override {
        if (!State) return E_POINTER;
        *State = state_;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetSyncSource(IReferenceClock* pClock) override {
        std::lock_guard<std::mutex> lock(mu_);
        safeRelease(clock_);
        clock_ = pClock;
        if (clock_) clock_->AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE GetSyncSource(IReferenceClock** pClock) override {
        if (!pClock) return E_POINTER;
        std::lock_guard<std::mutex> lock(mu_);
        *pClock = clock_;
        if (clock_) clock_->AddRef();
        return S_OK;
    }

    // IBaseFilter
    HRESULT STDMETHODCALLTYPE EnumPins(IEnumPins** ppEnum) override {
        if (!ppEnum) return E_POINTER;
        *ppEnum = new TsEnumPins(&pin_, 0);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE FindPin(LPCWSTR Id, IPin** ppPin) override {
        if (!ppPin) return E_POINTER;
        if (Id && std::wcscmp(Id, L"TSIn") == 0) {
            *ppPin = &pin_;
            pin_.AddRef();
            return S_OK;
        }
        *ppPin = nullptr;
        return VFW_E_NOT_FOUND;
    }
    HRESULT STDMETHODCALLTYPE QueryFilterInfo(FILTER_INFO* pInfo) override {
        if (!pInfo) return E_POINTER;
        std::lock_guard<std::mutex> lock(mu_);
        std::wcsncpy(pInfo->achName, name_.c_str(), MAX_FILTER_NAME - 1);
        pInfo->achName[MAX_FILTER_NAME - 1] = L'\0';
        pInfo->pGraph = graph_;
        if (graph_) graph_->AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE JoinFilterGraph(IFilterGraph* pGraph, LPCWSTR pName) override {
        std::lock_guard<std::mutex> lock(mu_);
        graph_ = pGraph;  // DirectShow spec: do not AddRef pGraph
        name_ = pName ? pName : L"NESDR MPEG-2 TS Sink";
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE QueryVendorInfo(LPWSTR* pVendorInfo) override {
        if (!pVendorInfo) return E_POINTER;
        *pVendorInfo = nullptr;
        return E_NOTIMPL;
    }

private:
    std::atomic<long> ref_;
    mutable std::mutex mu_;
    FILTER_STATE state_ = State_Stopped;
    IReferenceClock* clock_ = nullptr;
    IFilterGraph* graph_ = nullptr;
    std::wstring name_ = L"NESDR MPEG-2 TS Sink";
    TsSinkInputPin pin_;
};

HRESULT STDMETHODCALLTYPE TsSinkInputPin::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_IPin) {
        *ppv = static_cast<IPin*>(this);
        AddRef();
        return S_OK;
    }
    if (riid == IID_IMemInputPin) {
        *ppv = static_cast<IMemInputPin*>(this);
        AddRef();
        return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
}
ULONG STDMETHODCALLTYPE TsSinkInputPin::AddRef() { return filter_->AddRef(); }
ULONG STDMETHODCALLTYPE TsSinkInputPin::Release() { return filter_->Release(); }
HRESULT STDMETHODCALLTYPE TsSinkInputPin::QueryPinInfo(PIN_INFO* pInfo) {
    if (!pInfo) return E_POINTER;
    pInfo->pFilter = filter_;
    filter_->AddRef();
    pInfo->dir = PINDIR_INPUT;
    std::wcsncpy(pInfo->achName, L"TSIn", MAX_PIN_NAME - 1);
    pInfo->achName[MAX_PIN_NAME - 1] = L'\0';
    return S_OK;
}

// ---------------------------------------------------------------------------
// DirectShow pin connection helpers
// ---------------------------------------------------------------------------
bool connectFiltersDirect(IGraphBuilder* graph, IBaseFilter* upstream, IBaseFilter* downstream) {
    if (!graph || !upstream || !downstream) return false;
    IEnumPins* upEnum = nullptr;
    if (FAILED(upstream->EnumPins(&upEnum)) || !upEnum) return false;
    bool connected = false;
    IPin* upPin = nullptr;
    while (!connected && upEnum->Next(1, &upPin, nullptr) == S_OK) {
        PIN_DIRECTION upDir = PINDIR_INPUT;
        IPin* existing = nullptr;
        if (SUCCEEDED(upPin->QueryDirection(&upDir)) && upDir == PINDIR_OUTPUT &&
            FAILED(upPin->ConnectedTo(&existing))) {
            IEnumPins* downEnum = nullptr;
            if (SUCCEEDED(downstream->EnumPins(&downEnum)) && downEnum) {
                IPin* downPin = nullptr;
                while (!connected && downEnum->Next(1, &downPin, nullptr) == S_OK) {
                    PIN_DIRECTION downDir = PINDIR_OUTPUT;
                    IPin* downExisting = nullptr;
                    if (SUCCEEDED(downPin->QueryDirection(&downDir)) && downDir == PINDIR_INPUT &&
                        FAILED(downPin->ConnectedTo(&downExisting))) {
                        if (SUCCEEDED(graph->ConnectDirect(upPin, downPin, nullptr)) ||
                            SUCCEEDED(graph->Connect(upPin, downPin))) {
                            connected = true;
                        }
                    }
                    safeRelease(downExisting);
                    safeRelease(downPin);
                }
                downEnum->Release();
            }
        }
        safeRelease(existing);
        safeRelease(upPin);
    }
    upEnum->Release();
    return connected;
}

IBDA_SignalStatistics* findSignalStatistics(IBaseFilter* filter) {
    if (!filter) return nullptr;
    IBDA_Topology* topo = nullptr;
    if (FAILED(filter->QueryInterface(IID_IBDA_Topology, reinterpret_cast<void**>(&topo))) || !topo) {
        return nullptr;
    }
    ULONG nodeTypes[32]{};
    ULONG count = 0;
    IBDA_SignalStatistics* stats = nullptr;
    if (SUCCEEDED(topo->GetNodeTypes(&count, 32, nodeTypes))) {
        for (ULONG i = 0; i < count && !stats; ++i) {
            IUnknown* node = nullptr;
            if (SUCCEEDED(topo->GetControlNode(0, 1, nodeTypes[i], &node)) && node) {
                node->QueryInterface(IID_IBDA_SignalStatistics, reinterpret_cast<void**>(&stats));
                node->Release();
            }
        }
    }
    topo->Release();
    return stats;
}

std::filesystem::path appExeDir() {
    wchar_t buf[MAX_PATH]{};
    const DWORD len = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) return {};
    return std::filesystem::path(buf).parent_path();
}

// Short-TTL cache for device presence probes so ImGui 60 Hz refreshes stay cheap.
struct ProbeCache {
    std::mutex mu;
    std::chrono::steady_clock::time_point bdaTime{};
    bool bdaPresent = false;
    std::string bdaName;
    std::chrono::steady_clock::time_point usbTime{};
    bool usbPresent = false;
};

ProbeCache& probeCache() {
    static ProbeCache c;
    return c;
}

}  // namespace

std::vector<WinBdaTunerInfo> winBdaEnumerateTuners() {
    std::vector<WinBdaTunerInfo> out;
    ComInitGuard com;
    ICreateDevEnum* devEnum = nullptr;
    if (FAILED(CoCreateInstance(kClsidSystemDeviceEnum, nullptr, CLSCTX_INPROC_SERVER,
                                IID_ICreateDevEnum, reinterpret_cast<void**>(&devEnum))) || !devEnum) {
        return out;
    }
    IEnumMoniker* enumMon = nullptr;
    const HRESULT hr = devEnum->CreateClassEnumerator(kCategoryBdaNetworkTuner, &enumMon, 0);
    if (hr == S_OK && enumMon) {
        IMoniker* mon = nullptr;
        while (enumMon->Next(1, &mon, nullptr) == S_OK) {
            WinBdaTunerInfo info;
            info.friendlyName = readMonikerFriendlyName(mon);
            info.preferred = isPreferredTunerName(info.friendlyName);
            if (!info.friendlyName.empty()) out.push_back(std::move(info));
            safeRelease(mon);
        }
        enumMon->Release();
    }
    devEnum->Release();
    return out;
}

bool winBdaTunerPresent(bool forceRefresh) {
    auto& cache = probeCache();
    std::lock_guard<std::mutex> lock(cache.mu);
    const auto now = std::chrono::steady_clock::now();
    if (!forceRefresh && cache.bdaTime.time_since_epoch().count() != 0 &&
        now - cache.bdaTime < std::chrono::milliseconds(500)) {
        return cache.bdaPresent;
    }
    const auto tuners = winBdaEnumerateTuners();
    cache.bdaTime = now;
    cache.bdaPresent = !tuners.empty();
    cache.bdaName.clear();
    for (const auto& t : tuners) {
        if (t.preferred) {
            cache.bdaName = t.friendlyName;
            break;
        }
    }
    if (cache.bdaName.empty() && !tuners.empty()) cache.bdaName = tuners.front().friendlyName;
    return cache.bdaPresent;
}

std::string winBdaPreferredTunerName(bool forceRefresh) {
    winBdaTunerPresent(forceRefresh);
    auto& cache = probeCache();
    std::lock_guard<std::mutex> lock(cache.mu);
    return cache.bdaName;
}

bool winRtlUsbDevicePresent(bool forceRefresh) {
    auto& cache = probeCache();
    std::lock_guard<std::mutex> lock(cache.mu);
    const auto now = std::chrono::steady_clock::now();
    if (!forceRefresh && cache.usbTime.time_since_epoch().count() != 0 &&
        now - cache.usbTime < std::chrono::milliseconds(500)) {
        return cache.usbPresent;
    }

    bool found = false;
    HDEVINFO devInfo = SetupDiGetClassDevsW(nullptr, L"USB", nullptr, DIGCF_ALLCLASSES | DIGCF_PRESENT);
    if (devInfo != INVALID_HANDLE_VALUE) {
        SP_DEVINFO_DATA devData{};
        devData.cbSize = sizeof(devData);
        for (DWORD idx = 0; !found && SetupDiEnumDeviceInfo(devInfo, idx, &devData); ++idx) {
            wchar_t hwid[1024]{};
            DWORD regType = 0;
            if (!SetupDiGetDeviceRegistryPropertyW(devInfo, &devData, SPDRP_HARDWAREID, &regType,
                                                   reinterpret_cast<PBYTE>(hwid), sizeof(hwid) - sizeof(wchar_t), nullptr)) {
                continue;
            }
            for (const wchar_t* p = hwid; *p && !found; p += std::wcslen(p) + 1) {
                std::wstring up(p);
                for (wchar_t& ch : up) ch = static_cast<wchar_t>(std::towupper(ch));
                for (const auto& id : rtl2832UsbIds()) {
                    wchar_t needle[32];
                    std::swprintf(needle, 32, L"VID_%04X&PID_%04X", id.first, id.second);
                    if (up.find(needle) != std::wstring::npos) {
                        found = true;
                        break;
                    }
                }
            }
        }
        SetupDiDestroyDeviceInfoList(devInfo);
    }
    cache.usbTime = now;
    cache.usbPresent = found;
    return found;
}

bool winLaunchDriverHelper(const std::string& relativePath, bool elevate, std::string& message) {
    const auto base = appExeDir();
    const auto target = base / utf8ToWide(relativePath);
    std::error_code ec;
    if (!std::filesystem::exists(target, ec)) {
        message = "Driver helper not found: " + target.string();
        return false;
    }
    const std::wstring targetW = target.wstring();
    const std::wstring dirW = target.parent_path().wstring();
    const wchar_t* verb = elevate ? L"runas" : L"open";
    const HINSTANCE res = ShellExecuteW(nullptr, verb, targetW.c_str(), nullptr, dirW.c_str(), SW_SHOWNORMAL);
    if (reinterpret_cast<intptr_t>(res) <= 32) {
        message = "Could not launch " + relativePath;
        return false;
    }
    message = "Launched " + relativePath;
    return true;
}

std::string winFindExecutable(const std::string& exeName) {
    const std::wstring exeW = utf8ToWide(exeName);
    const auto local = appExeDir() / exeW;
    std::error_code ec;
    if (std::filesystem::is_regular_file(local, ec)) return wideToUtf8(local.wstring());
    wchar_t found[MAX_PATH]{};
    const DWORD n = SearchPathW(nullptr, exeW.c_str(), nullptr, MAX_PATH, found, nullptr);
    if (n > 0 && n < MAX_PATH) return wideToUtf8(std::wstring(found, n));
    return {};
}

// ---------------------------------------------------------------------------
// WinBdaTuner::Impl
// ---------------------------------------------------------------------------
struct WinBdaTuner::Impl {
    mutable std::mutex mu;
    std::unique_ptr<ComInitGuard> com;
    IGraphBuilder* graph = nullptr;
    IMediaControl* control = nullptr;
    IBaseFilter* netProvider = nullptr;
    ITuner* tuner = nullptr;
    IDVBTuningSpace2* tuningSpace = nullptr;
    IBaseFilter* tunerFilter = nullptr;
    IBaseFilter* captureFilter = nullptr;
    TsSinkFilter* sinkFilter = nullptr;
    IBDA_SignalStatistics* sigStats = nullptr;
    std::shared_ptr<TsPacketQueue> queue = std::make_shared<TsPacketQueue>();
    bool open = false;
    std::string lastError;

    void closeLocked() {
        open = false;
        if (queue) queue->close();
        if (control) control->Stop();
        safeRelease(sigStats);
        safeRelease(sinkFilter);
        safeRelease(captureFilter);
        safeRelease(tunerFilter);
        safeRelease(tuningSpace);
        safeRelease(tuner);
        safeRelease(netProvider);
        safeRelease(control);
        safeRelease(graph);
        com.reset();
    }

    bool bindPreferredTuner(IBaseFilter** outFilter, std::string& outName) {
        ICreateDevEnum* devEnum = nullptr;
        if (FAILED(CoCreateInstance(kClsidSystemDeviceEnum, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_ICreateDevEnum, reinterpret_cast<void**>(&devEnum))) || !devEnum) {
            return false;
        }
        IEnumMoniker* enumMon = nullptr;
        IMoniker* chosen = nullptr;
        std::string chosenName;
        if (devEnum->CreateClassEnumerator(kCategoryBdaNetworkTuner, &enumMon, 0) == S_OK && enumMon) {
            IMoniker* mon = nullptr;
            while (enumMon->Next(1, &mon, nullptr) == S_OK) {
                const std::string name = readMonikerFriendlyName(mon);
                if (!chosen) {
                    chosen = mon;
                    chosen->AddRef();
                    chosenName = name;
                }
                if (isPreferredTunerName(name)) {
                    safeRelease(chosen);
                    chosen = mon;
                    chosen->AddRef();
                    chosenName = name;
                    safeRelease(mon);
                    break;
                }
                safeRelease(mon);
            }
            enumMon->Release();
        }
        devEnum->Release();
        if (!chosen) return false;
        const HRESULT hr = chosen->BindToObject(nullptr, nullptr, IID_IBaseFilter, reinterpret_cast<void**>(outFilter));
        chosen->Release();
        if (FAILED(hr) || !*outFilter) return false;
        outName = chosenName;
        return true;
    }

    bool connectCaptureAndSink() {
        // First try connecting Tuner -> BDA Receiver/Capture Component -> TsSinkFilter.
        ICreateDevEnum* devEnum = nullptr;
        if (SUCCEEDED(CoCreateInstance(kClsidSystemDeviceEnum, nullptr, CLSCTX_INPROC_SERVER,
                                       IID_ICreateDevEnum, reinterpret_cast<void**>(&devEnum))) && devEnum) {
            IEnumMoniker* enumMon = nullptr;
            if (devEnum->CreateClassEnumerator(kCategoryBdaReceiverComponent, &enumMon, 0) == S_OK && enumMon) {
                IMoniker* mon = nullptr;
                while (enumMon->Next(1, &mon, nullptr) == S_OK) {
                    IBaseFilter* cap = nullptr;
                    const std::string capName = readMonikerFriendlyName(mon);
                    if (SUCCEEDED(mon->BindToObject(nullptr, nullptr, IID_IBaseFilter, reinterpret_cast<void**>(&cap))) && cap) {
                        const std::wstring wname = utf8ToWide(capName.empty() ? "BDA Capture" : capName);
                        if (SUCCEEDED(graph->AddFilter(cap, wname.c_str()))) {
                            if (connectFiltersDirect(graph, tunerFilter, cap) &&
                                connectFiltersDirect(graph, cap, sinkFilter)) {
                                captureFilter = cap;
                                safeRelease(mon);
                                enumMon->Release();
                                devEnum->Release();
                                return true;
                            }
                            graph->RemoveFilter(cap);
                        }
                        cap->Release();
                    }
                    safeRelease(mon);
                }
                enumMon->Release();
            }
            devEnum->Release();
        }
        // Fallback: some BDA drivers (e.g. combined RTL2832U tuner+capture) output TS directly from the tuner filter.
        return connectFiltersDirect(graph, tunerFilter, sinkFilter);
    }

    bool readStatsLocked(WinBdaStats& out) const {
        out = {};
        if (!open) return false;
        if (sigStats) {
            BOOLEAN locked = FALSE;
            BOOLEAN present = FALSE;
            LONG strength = 0;
            LONG quality = 0;
            if (SUCCEEDED(sigStats->get_SignalPresent(&present))) out.hasSignal = (present != FALSE);
            if (SUCCEEDED(sigStats->get_SignalLocked(&locked))) {
                out.hasLock = (locked != FALSE);
                out.hasCarrier = out.hasLock || out.hasSignal;
                out.hasViterbi = out.hasLock;
                out.hasSync = out.hasLock;
            }
            if (SUCCEEDED(sigStats->get_SignalStrength(&strength))) {
                // BDA SignalStrength is either dB*1000 (e.g. -45000), dBm (-90..0), or 0..100.
                if (strength < -1000) out.signalDb = static_cast<float>(strength) / 1000.0f;
                else if (strength <= 0 && strength >= -120) out.signalDb = static_cast<float>(strength);
                else out.signalDb = -100.0f + std::clamp(static_cast<float>(strength), 0.0f, 100.0f) * 0.7f;
            }
            if (SUCCEEDED(sigStats->get_SignalQuality(&quality))) {
                out.snrDb = std::clamp(static_cast<float>(quality), 0.0f, 100.0f) * 0.3f;
            }
            return true;
        }
        // If driver does not expose IBDA_SignalStatistics, infer lock from live TS arrival.
        if (queue && queue->totalBytes() >= 188 * 16) {
            out.hasSignal = true;
            out.hasCarrier = true;
            out.hasViterbi = true;
            out.hasSync = true;
            out.hasLock = true;
            out.signalDb = -50.0f;
            out.snrDb = 20.0f;
            return true;
        }
        return true;
    }
};

WinBdaTuner::WinBdaTuner() : impl_(std::make_unique<Impl>()) {}
WinBdaTuner::~WinBdaTuner() { close(); }

bool WinBdaTuner::openAndTune(double centerHz, int bandwidthHz, const std::function<bool()>& cancelled) {
    {
        std::lock_guard<std::mutex> lock(impl_->mu);
        impl_->closeLocked();
        impl_->lastError.clear();
        impl_->com = std::make_unique<ComInitGuard>();
        impl_->queue->reset();

        if (FAILED(CoCreateInstance(kClsidFilterGraph, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_IGraphBuilder, reinterpret_cast<void**>(&impl_->graph))) || !impl_->graph) {
            impl_->lastError = "DirectShow FilterGraph unavailable";
            impl_->closeLocked();
            return false;
        }
        if (FAILED(impl_->graph->QueryInterface(IID_IMediaControl, reinterpret_cast<void**>(&impl_->control))) || !impl_->control) {
            impl_->lastError = "DirectShow IMediaControl unavailable";
            impl_->closeLocked();
            return false;
        }

        // Prefer modern Microsoft Network Provider, fall back to legacy DVB-T Network Provider.
        HRESULT hr = CoCreateInstance(kClsidNetworkProvider, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_IBaseFilter, reinterpret_cast<void**>(&impl_->netProvider));
        if (FAILED(hr) || !impl_->netProvider) {
            hr = CoCreateInstance(kClsidDvbtNetworkProvider, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_IBaseFilter, reinterpret_cast<void**>(&impl_->netProvider));
        }
        if (FAILED(hr) || !impl_->netProvider) {
            impl_->lastError = "Windows BDA DVB-T Network Provider unavailable";
            impl_->closeLocked();
            return false;
        }
        if (FAILED(impl_->graph->AddFilter(impl_->netProvider, L"DVB-T Network Provider"))) {
            impl_->lastError = "Failed to add BDA Network Provider to graph";
            impl_->closeLocked();
            return false;
        }
        if (FAILED(impl_->netProvider->QueryInterface(IID_ITuner, reinterpret_cast<void**>(&impl_->tuner))) || !impl_->tuner) {
            impl_->lastError = "BDA Network Provider missing ITuner";
            impl_->closeLocked();
            return false;
        }

        // Configure IDVBTuningSpace2 + IDVBTLocator for DVB-T terrestrial tuning.
        if (FAILED(CoCreateInstance(kClsidDvbTuningSpace, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_IDVBTuningSpace2, reinterpret_cast<void**>(&impl_->tuningSpace))) || !impl_->tuningSpace) {
            impl_->lastError = "Failed to create IDVBTuningSpace2";
            impl_->closeLocked();
            return false;
        }
        BSTR bUnique = SysAllocString(L"NESDR DVB-T");
        BSTR bFriendly = SysAllocString(L"NESDR DVB-T");
        impl_->tuningSpace->put_UniqueName(bUnique);
        impl_->tuningSpace->put_FriendlyName(bFriendly);
        SysFreeString(bUnique);
        SysFreeString(bFriendly);
        impl_->tuningSpace->put_SystemType(DVB_Terrestrial);
        BSTR bNetType = SysAllocString(L"{216C62DF-6D7F-4E9A-8571-05F14EDB766A}");
        impl_->tuningSpace->put_NetworkType(bNetType);
        SysFreeString(bNetType);

        IDVBTLocator* locator = nullptr;
        if (FAILED(CoCreateInstance(kClsidDvbtLocator, nullptr, CLSCTX_INPROC_SERVER,
                                    IID_IDVBTLocator, reinterpret_cast<void**>(&locator))) || !locator) {
            impl_->lastError = "Failed to create IDVBTLocator";
            impl_->closeLocked();
            return false;
        }
        const long freqKhz = static_cast<long>(std::llround(centerHz / 1000.0));
        const long bwMhz = std::max<long>(6, static_cast<long>(std::llround(static_cast<double>(bandwidthHz) / 1e6)));
        locator->put_CarrierFrequency(freqKhz);
        locator->put_Bandwidth(bwMhz);
        locator->put_Modulation(BDA_MOD_NOT_SET);
        locator->put_InnerFEC(BDA_FEC_METHOD_NOT_SET);
        locator->put_InnerFECRate(BDA_BCC_RATE_NOT_SET);
        locator->put_Guard(BDA_GUARD_NOT_SET);
        locator->put_Mode(BDA_XMIT_MODE_NOT_SET);
        locator->put_HAlpha(BDA_HALPHA_NOT_SET);
        locator->put_LPInnerFEC(BDA_FEC_METHOD_NOT_SET);
        locator->put_LPInnerFECRate(BDA_BCC_RATE_NOT_SET);
        locator->put_OtherFrequencyInUse(VARIANT_FALSE);

        impl_->tuningSpace->put_DefaultLocator(locator);
        impl_->tuner->put_TuningSpace(impl_->tuningSpace);

        ITuneRequest* tuneReq = nullptr;
        if (FAILED(impl_->tuningSpace->CreateTuneRequest(&tuneReq)) || !tuneReq) {
            locator->Release();
            impl_->lastError = "Failed to create DVB-T tune request";
            impl_->closeLocked();
            return false;
        }
        IDVBTuneRequest* dvbReq = nullptr;
        if (SUCCEEDED(tuneReq->QueryInterface(IID_IDVBTuneRequest, reinterpret_cast<void**>(&dvbReq))) && dvbReq) {
            dvbReq->put_ONID(-1);
            dvbReq->put_TSID(-1);
            dvbReq->put_SID(-1);
            dvbReq->Release();
        }
        tuneReq->put_Locator(locator);
        locator->Release();

        std::string tunerName;
        if (!impl_->bindPreferredTuner(&impl_->tunerFilter, tunerName)) {
            tuneReq->Release();
            impl_->lastError = "No Windows BDA DVB-T tuner found";
            impl_->closeLocked();
            return false;
        }
        const std::wstring tunerNameW = utf8ToWide(tunerName.empty() ? "BDA Network Tuner" : tunerName);
        if (FAILED(impl_->graph->AddFilter(impl_->tunerFilter, tunerNameW.c_str()))) {
            tuneReq->Release();
            impl_->lastError = "Failed to add BDA tuner filter to graph";
            impl_->closeLocked();
            return false;
        }
        if (!connectFiltersDirect(impl_->graph, impl_->netProvider, impl_->tunerFilter)) {
            tuneReq->Release();
            impl_->lastError = "Failed to connect BDA Network Provider to tuner";
            impl_->closeLocked();
            return false;
        }

        impl_->sinkFilter = new TsSinkFilter(impl_->queue);
        if (FAILED(impl_->graph->AddFilter(impl_->sinkFilter, L"NESDR MPEG-2 TS Sink"))) {
            tuneReq->Release();
            impl_->lastError = "Failed to add MPEG-2 TS sink filter to graph";
            impl_->closeLocked();
            return false;
        }
        if (!impl_->connectCaptureAndSink()) {
            tuneReq->Release();
            impl_->lastError = "Failed to connect BDA tuner/capture to MPEG-2 TS sink";
            impl_->closeLocked();
            return false;
        }

        impl_->sigStats = findSignalStatistics(impl_->tunerFilter);
        if (!impl_->sigStats && impl_->captureFilter) {
            impl_->sigStats = findSignalStatistics(impl_->captureFilter);
        }

        impl_->tuner->put_TuneRequest(tuneReq);
        if (FAILED(impl_->control->Run())) {
            tuneReq->Release();
            impl_->lastError = "Failed to start BDA filter graph";
            impl_->closeLocked();
            return false;
        }
        // Some BDA drivers apply the tune request cleanly once the graph is running.
        impl_->tuner->put_TuneRequest(tuneReq);
        tuneReq->Release();
        impl_->open = true;
    }

    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1800);
    while (std::chrono::steady_clock::now() < deadline) {
        if (cancelled && cancelled()) return false;
        WinBdaStats st;
        if (readStats(st) && st.hasLock) return true;
        if (impl_->queue && impl_->queue->totalBytes() >= 188 * 16) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
    }
    return false;
}

bool WinBdaTuner::readStats(WinBdaStats& out) const {
    std::lock_guard<std::mutex> lock(impl_->mu);
    return impl_->readStatsLocked(out);
}

size_t WinBdaTuner::readTs(uint8_t* dst, size_t maxBytes, int timeoutMs) {
    if (!impl_->queue) return 0;
    return impl_->queue->pop(dst, maxBytes, timeoutMs);
}

bool WinBdaTuner::isOpen() const {
    std::lock_guard<std::mutex> lock(impl_->mu);
    return impl_->open;
}

std::string WinBdaTuner::lastError() const {
    std::lock_guard<std::mutex> lock(impl_->mu);
    return impl_->lastError;
}

void WinBdaTuner::close() {
    std::lock_guard<std::mutex> lock(impl_->mu);
    impl_->closeLocked();
}

}  // namespace nesdr

#endif  // _WIN32
