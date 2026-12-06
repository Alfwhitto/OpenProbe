#pragma once

#include <windows.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <string>
#include <vector>
#include <iostream>
#include <map>
#include <d3dkmthk.h>

#pragma comment(lib, "dxgi.lib")

#ifndef NT_SUCCESS
#define NT_SUCCESS(Status) (((NTSTATUS)(Status)) >= 0)
#endif

struct GpuDetails {
    std::string name; // Now standard UTF-8 std::string for ImGui
    UINT vendorId = 0;
    UINT deviceId = 0;
    SIZE_T dedicatedVramMB = 0;
    SIZE_T sharedSystemRamMB = 0;
    LUID luid{};
    Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter;
};

struct GpuMemoryUsage {
    UINT64 budgetMB = 0;
    UINT64 currentUsageMB = 0;
};

class GpuManager {
public:
    static GpuManager& Get() {
        static GpuManager instance;
        return instance;
    }

    GpuManager(const GpuManager&) = delete;
    GpuManager& operator=(const GpuManager&) = delete;
    ~GpuManager() { FlushErrorSummaries(); }

    const std::vector<GpuDetails>& GetGpus() const { return m_gpus; }

    void FlushErrorSummaries() const {
        for (auto& [message, counts] : m_repeatedErrors) {
            if (counts.first > counts.second && counts.first > 1) {
                std::cerr << "[ERROR][GPU] " << message << " (x" << counts.first << ")" << std::endl;
                counts.second = counts.first;
            }
        }
    }

    const GpuDetails* GetPrimaryGpu() const {
        return m_gpus.empty() ? nullptr : &m_gpus[0];
    }

    GpuMemoryUsage GetLiveMemoryUsage(size_t gpuIndex = 0) const {
        GpuMemoryUsage usage{};
        if (gpuIndex >= m_gpus.size()) {
            LogError("GetLiveMemoryUsage index " + std::to_string(gpuIndex) + " is out of range; GPU count=" + std::to_string(m_gpus.size()));
            return usage;
        }
        if (!m_gpus[gpuIndex].adapter) {
            LogError("No DXGI adapter interface is available for GPU index " + std::to_string(gpuIndex));
            return usage;
        }

        DXGI_QUERY_VIDEO_MEMORY_INFO info{};
        HRESULT result = m_gpus[gpuIndex].adapter->QueryVideoMemoryInfo(
            0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info);
        if (SUCCEEDED(result)) {
            usage.budgetMB = info.Budget / (1024 * 1024);
            usage.currentUsageMB = info.CurrentUsage / (1024 * 1024);
        }
        else {
            LogError("QueryVideoMemoryInfo failed. HRESULT=" + std::to_string(static_cast<unsigned long>(result)));
        }
        return usage;
    }
    UINT64 GetSystemVramUsageMB(size_t gpuIndex = 0) const {
        if (gpuIndex >= m_gpus.size()) {
            LogError("GetSystemVramUsageMB index " + std::to_string(gpuIndex) + " is out of range; GPU count=" + std::to_string(m_gpus.size()));
            return 0;
        }

        D3DKMT_QUERYSTATISTICS stats{};
        stats.Type = D3DKMT_QUERYSTATISTICS_ADAPTER;
        stats.AdapterLuid = m_gpus[gpuIndex].luid;
        NTSTATUS adapterStatus = D3DKMTQueryStatistics(&stats);

        if (NT_SUCCESS(adapterStatus)) {
            // Sums dedicated video memory bytes used across all processes on this GPU
            UINT64 totalBytes = 0;
            for (ULONG i = 0; i < stats.QueryResult.AdapterInformation.NbSegments; ++i) {
                D3DKMT_QUERYSTATISTICS segStats{};
                segStats.Type = D3DKMT_QUERYSTATISTICS_SEGMENT;
                segStats.AdapterLuid = m_gpus[gpuIndex].luid;
                segStats.QuerySegment.SegmentId = i;

                NTSTATUS segmentStatus = D3DKMTQueryStatistics(&segStats);
                if (NT_SUCCESS(segmentStatus)) {
                    // Aperture == 0 means dedicated VRAM (non-aperture)
                    if (segStats.QueryResult.SegmentInformation.Aperture == 0) {
                        totalBytes += segStats.QueryResult.SegmentInformation.BytesResident;
                    }
                }
                else {
                    LogError("D3DKMTQueryStatistics(segment " + std::to_string(i) + ") failed. NTSTATUS=" + std::to_string(static_cast<unsigned long>(segmentStatus)));
                }
            }
            return totalBytes / (1024 * 1024);
        }
        else {
            LogError("D3DKMTQueryStatistics(adapter) failed. NTSTATUS=" + std::to_string(static_cast<unsigned long>(adapterStatus)));
        }
        return 0;
    }

private:
    void LogError(const std::string& message) const {
        auto [entry, inserted] = m_repeatedErrors.emplace(message, std::make_pair(0ULL, 0ULL));
        ++entry->second.first;
        if (inserted) {
            std::cerr << "[ERROR][GPU] " << message << std::endl;
        }
    }

    static std::string WideToUtf8(const WCHAR* wideStr) {
        if (!wideStr || !wideStr[0]) return {};
        int size = WideCharToMultiByte(CP_UTF8, 0, wideStr, -1, nullptr, 0, nullptr, nullptr);
        std::string result(size - 1, '\0');
        WideCharToMultiByte(CP_UTF8, 0, wideStr, -1, result.data(), size, nullptr, nullptr);
        return result;
    }

    GpuManager() {
        std::clog << "[TRACE][GPU] Creating DXGI factory." << std::endl;
        Microsoft::WRL::ComPtr<IDXGIFactory6> factory;
        HRESULT factoryResult = CreateDXGIFactory1(IID_PPV_ARGS(&factory));
        if (FAILED(factoryResult)) {
            std::cerr << "[ERROR][GPU] CreateDXGIFactory1 failed. HRESULT=0x" << std::hex << static_cast<unsigned long>(factoryResult) << std::dec << std::endl;
            return;
        }

        Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter1;
        for (UINT i = 0;; ++i) {
            HRESULT enumResult = factory->EnumAdapterByGpuPreference(
                i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter1));
            if (enumResult == DXGI_ERROR_NOT_FOUND) {
                std::clog << "[TRACE][GPU] Adapter enumeration complete." << std::endl;
                break;
            }
            if (FAILED(enumResult)) {
                std::cerr << "[ERROR][GPU] EnumAdapterByGpuPreference(" << i << ") failed. HRESULT=0x" << std::hex << static_cast<unsigned long>(enumResult) << std::dec << std::endl;
                break;
            }

            DXGI_ADAPTER_DESC1 desc{};
            HRESULT descResult = adapter1->GetDesc1(&desc);
            if (FAILED(descResult)) {
                std::cerr << "[ERROR][GPU] GetDesc1 for adapter " << i << " failed. HRESULT=0x" << std::hex << static_cast<unsigned long>(descResult) << std::dec << std::endl;
                adapter1.Reset();
                continue;
            }

            if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) {
                std::clog << "[TRACE][GPU] Skipping software adapter at index " << i << "." << std::endl;
                adapter1.Reset();
                continue;
            }

            GpuDetails details;
            details.name = WideToUtf8(desc.Description);
            details.vendorId = desc.VendorId;
            details.deviceId = desc.DeviceId;
            details.dedicatedVramMB = desc.DedicatedVideoMemory / (1024 * 1024);
            details.sharedSystemRamMB = desc.SharedSystemMemory / (1024 * 1024);
            details.luid = desc.AdapterLuid;

            HRESULT adapterResult = adapter1.As(&details.adapter);
            if (FAILED(adapterResult)) {
                std::cerr << "[ERROR][GPU] Querying IDXGIAdapter3 for " << details.name << " failed. HRESULT=0x" << std::hex << static_cast<unsigned long>(adapterResult) << std::dec << std::endl;
            }
            std::clog << "[LOG][GPU] Found adapter " << details.name << ", vendor=0x" << std::hex << details.vendorId << ", device=0x" << details.deviceId << std::dec << ", dedicated VRAM=" << details.dedicatedVramMB << " MiB." << std::endl;
            m_gpus.push_back(std::move(details));
            adapter1.Reset();
        }

        if (m_gpus.empty()) {
            std::cerr << "[ERROR][GPU] DXGI enumeration completed without a usable hardware adapter." << std::endl;
        }
        else {
            std::clog << "[LOG][GPU] GPU enumeration complete; usable adapter count=" << m_gpus.size() << std::endl;
        }
    }

    std::vector<GpuDetails> m_gpus;
    mutable std::map<std::string, std::pair<unsigned long long, unsigned long long>> m_repeatedErrors;
};
