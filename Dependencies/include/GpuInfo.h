#pragma once

#include <windows.h>
#include <dxgi1_6.h>
#include <wrl/client.h>
#include <string>
#include <vector>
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

    const std::vector<GpuDetails>& GetGpus() const { return m_gpus; }

    const GpuDetails* GetPrimaryGpu() const {
        return m_gpus.empty() ? nullptr : &m_gpus[0];
    }

    GpuMemoryUsage GetLiveMemoryUsage(size_t gpuIndex = 0) const {
        GpuMemoryUsage usage{};
        if (gpuIndex >= m_gpus.size() || !m_gpus[gpuIndex].adapter) {
            return usage;
        }

        DXGI_QUERY_VIDEO_MEMORY_INFO info{};
        if (SUCCEEDED(m_gpus[gpuIndex].adapter->QueryVideoMemoryInfo(
            0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info))) {
            usage.budgetMB = info.Budget / (1024 * 1024);
            usage.currentUsageMB = info.CurrentUsage / (1024 * 1024);
        }
        return usage;
    }
    UINT64 GetSystemVramUsageMB(size_t gpuIndex = 0) const {
        if (gpuIndex >= m_gpus.size()) return 0;

        D3DKMT_QUERYSTATISTICS stats{};
        stats.Type = D3DKMT_QUERYSTATISTICS_ADAPTER;
        stats.AdapterLuid = m_gpus[gpuIndex].luid;

        if (NT_SUCCESS(D3DKMTQueryStatistics(&stats))) {
            // Sums dedicated video memory bytes used across all processes on this GPU
            UINT64 totalBytes = 0;
            for (ULONG i = 0; i < stats.QueryResult.AdapterInformation.NbSegments; ++i) {
                D3DKMT_QUERYSTATISTICS segStats{};
                segStats.Type = D3DKMT_QUERYSTATISTICS_SEGMENT;
                segStats.AdapterLuid = m_gpus[gpuIndex].luid;
                segStats.QuerySegment.SegmentId = i;

                if (NT_SUCCESS(D3DKMTQueryStatistics(&segStats))) {
                    // Aperture == 0 means dedicated VRAM (non-aperture)
                    if (segStats.QueryResult.SegmentInformation.Aperture == 0) {
                        totalBytes += segStats.QueryResult.SegmentInformation.BytesResident;
                    }
                }
            }
            return totalBytes / (1024 * 1024);
        }
        return 0;
    }

private:
    static std::string WideToUtf8(const WCHAR* wideStr) {
        if (!wideStr || !wideStr[0]) return {};
        int size = WideCharToMultiByte(CP_UTF8, 0, wideStr, -1, nullptr, 0, nullptr, nullptr);
        std::string result(size - 1, '\0');
        WideCharToMultiByte(CP_UTF8, 0, wideStr, -1, result.data(), size, nullptr, nullptr);
        return result;
    }

    GpuManager() {
        Microsoft::WRL::ComPtr<IDXGIFactory6> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) return;

        Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter1;
        for (UINT i = 0; factory->EnumAdapterByGpuPreference(
            i, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(&adapter1)) != DXGI_ERROR_NOT_FOUND; ++i) {

            DXGI_ADAPTER_DESC1 desc{};
            adapter1->GetDesc1(&desc);

            if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) {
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

            adapter1.As(&details.adapter);
            m_gpus.push_back(std::move(details));
            adapter1.Reset();
        }
    }

    std::vector<GpuDetails> m_gpus;
};