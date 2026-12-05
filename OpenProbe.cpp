#ifdef _MSC_VER
#pragma comment(linker, "/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup")
#endif

#include <Windows.h>
#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <dxgi1_6.h>
#include <iostream>
#include <fstream>
#include <cstring>
#include <string>
#include <vector>
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include <map>
#include "GpuInfo.h"
#include <fileapi.h>
#include <winioctl.h>
#include <ntddstor.h>
#include <optional>

static std::ofstream g_dbg_out;
static std::ofstream g_dbg_err;
static std::ofstream g_dbg_log;
static std::ifstream g_dbg_in;

static void attach_debug_console() {
    if (!AllocConsole()) {
        return;
    }

    g_dbg_out.open("CONOUT$");
    g_dbg_err.open("CONOUT$");
    g_dbg_log.open("CONOUT$");
    g_dbg_in.open("CONIN$");

    if (g_dbg_out.is_open()) {
        std::cout.rdbuf(g_dbg_out.rdbuf());
    }
    if (g_dbg_err.is_open()) {
        std::cout.rdbuf(g_dbg_err.rdbuf());
    }
    if (g_dbg_log.is_open()) {
        std::clog.rdbuf(g_dbg_log.rdbuf());
    }
    if (g_dbg_in.is_open()) {
        std::cin.rdbuf(g_dbg_in.rdbuf());
    }
}

static bool has_debug_flag(int argc, char** argv) {
    for (int i = 1; i < argc; i++) {
        if (std::strcmp(argv[i], "--debug") == 0) {
            return true;
        }
    }
    return false;
}

// init

const std::wstring g_winVersion = []() -> std::wstring {
    // 1. Check build number via RtlGetVersion to distinguish Win 10 vs Win 11
    std::wstring os = L"Windows";
    typedef NTSTATUS(WINAPI* RtlGetVersionPtr)(PRTL_OSVERSIONINFOW);
    if (HMODULE hMod = GetModuleHandleW(L"ntdll.dll")) {
        if (auto RtlGetVersion = (RtlGetVersionPtr)GetProcAddress(hMod, "RtlGetVersion")) {
            RTL_OSVERSIONINFOW rovi = { sizeof(rovi) };
            if (RtlGetVersion(&rovi) == 0 && rovi.dwMajorVersion == 10) {
                os = (rovi.dwBuildNumber >= 22000) ? L"Windows 11" : L"Windows 10";
            }
        }
    }

    // 2. Append DisplayVersion (e.g., "26H2") from the Registry
    wchar_t ver[64] = { 0 };
    DWORD size = sizeof(ver);
    if (RegGetValueW(
        HKEY_LOCAL_MACHINE,
        L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion",
        L"DisplayVersion",
        RRF_RT_REG_SZ,
        nullptr,
        ver,
        &size) == ERROR_SUCCESS) {
        return os + L" " + ver; // Returns L"Windows 11 26H2"
    }

    return os;
}();

int main(int argc, char** argv) {
    if (has_debug_flag(argc, argv)) {
        attach_debug_console();
        std::cout << "[debug] Console Attached\n";
    }
    std::cout << "[LOG] int main started" << std::endl;
    if (!glfwInit()) return -1;

    // get the system information
    SYSTEM_INFO sysInfo;
	GetNativeSystemInfo(&sysInfo);
	DWORD logProc = sysInfo.dwNumberOfProcessors;
    DWORD procArchDword = sysInfo.wProcessorArchitecture;
    std::clog << "[LOG] Logical processors: " << logProc << std::endl;
    std::string archName = std::map<DWORD, std::string>{
        { PROCESSOR_ARCHITECTURE_AMD64, "x64" },
        { PROCESSOR_ARCHITECTURE_ARM64, "ARM64" },
        { PROCESSOR_ARCHITECTURE_INTEL, "x86" }
    } [procArchDword] ;

    // Optional fallback if it wasn't one of the 3 above
    if (archName.empty()) {
        archName = "Unknown";
        std::cerr << "[LOG] Architecture invalid" << std::endl;
    }

    std::cout << "Architecture: " << archName << std::endl;

    RTL_OSVERSIONINFOW osInfo = { sizeof(osInfo) };
    typedef NTSTATUS(WINAPI* RtlGetVersionPtr)(PRTL_OSVERSIONINFOW);
    if (HMODULE hMod = GetModuleHandleW(L"ntdll.dll")) {
        if (auto RtlGetVersion = (RtlGetVersionPtr)GetProcAddress(hMod, "RtlGetVersion")) {
            RtlGetVersion(&osInfo);
        }
    }

    // ram info
    MEMORYSTATUSEX memInfo = { sizeof(memInfo) };
    GlobalMemoryStatusEx(&memInfo);


    std::string currentDrive;
    std::string currentDrive1;
    std::string currentDrive2;

    // OpenGL 4.6 Core
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
	glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

	GLFWwindow* window = glfwCreateWindow(1280, 720, "OpenProbe DEVELOPMENT BUILD", nullptr, nullptr); // Create a windowed mode window and its OpenGL context
    if (!window) { // if the window wasnt made we destroy glfw and return -1
        glfwTerminate();
        return -1;
    }
	glfwMakeContextCurrent(window);
    glfwSwapInterval(1); // Enable vsync

	if (!gladLoadGL((GLADloadfunc)glfwGetProcAddress)) { // if glad fails to load the GLAD library we lowkey just die and return -1
        std::cerr << "Failed to initialize GLAD\n";
        return -1;
    }

    // Setup Dear ImGui context and stuff
    IMGUI_CHECKVERSION();
	ImGui::CreateContext();
    ImGui::StyleColorsDark(); 

    // Setup Platform/Renderer backends
    ImGui_ImplGlfw_InitForOpenGL(window, true);
    ImGui_ImplOpenGL3_Init("#version 460");

    char buf[256] = "";
    std::string last_buf;

	while (!glfwWindowShouldClose(window)) { // basically just int main but glfw and stuff

        //init

        // get drive name

        DWORD drives = GetLogicalDrives();

        std::vector<std::string> detectedDrives;

        for (char letter = 'A'; letter <= 'Z'; letter++) {
            if (drives & (1u << (letter - 'A'))) {
                detectedDrives.push_back(std::string(1, letter) + ":\\");
            }
        }

        // storage info

        auto getStorageInfo = [](const std::string& drive) -> std::optional<double> {
            ULARGE_INTEGER freeBytes{};
            BOOL result = GetDiskFreeSpaceExA(drive.c_str(), &freeBytes, nullptr, nullptr);

            if (result != 0) {
                double freeGB = static_cast<double>(freeBytes.QuadPart)
                    / (1024.0 * 1024.0 * 1024.0);

                return freeGB;
            }
            return std::nullopt;
            };

        // storage device type
        auto getStorageDeviceType = [](const std::string& drive) -> std::string {
            UINT type = GetDriveTypeA(nullptr);
            switch (type) {
            case DRIVE_REMOVABLE:
                return "Removable";
            case DRIVE_FIXED:
                return "Fixed";
            case DRIVE_REMOTE:
                return "Network";
            case DRIVE_CDROM:
                return "CD-ROM";
            case DRIVE_RAMDISK:
                return "RAM Disk";
            default:
                return "Unknown";
            }
            };

        auto getStorageBusType = [](const std::string& drive) -> std::string {

            std::string devicePath = "\\\\.\\" + drive.substr(0, 2);

            HANDLE hDevice = CreateFileA(
                devicePath.c_str(),
                0,
                FILE_SHARE_READ | FILE_SHARE_WRITE,
                nullptr,
                OPEN_EXISTING,
                0,
                nullptr
            );

            if (hDevice == INVALID_HANDLE_VALUE) {
                return "Unavailable";
            }

            STORAGE_PROPERTY_QUERY query{};
            query.PropertyId = StorageDeviceProperty;
            query.QueryType = PropertyStandardQuery;

            STORAGE_DESCRIPTOR_HEADER header{};
            DWORD bytesReturned = 0;

            if (!DeviceIoControl(
                hDevice,
                IOCTL_STORAGE_QUERY_PROPERTY,
                &query,
                sizeof(query),
                &header,
                sizeof(header),
                &bytesReturned,
                nullptr
            )) {
                CloseHandle(hDevice);
                return "Unavailable";
            }

            std::vector<BYTE> buffer(header.Size);

            auto descriptor = reinterpret_cast<STORAGE_DEVICE_DESCRIPTOR*>(buffer.data());

            if (!DeviceIoControl(
                hDevice,
                IOCTL_STORAGE_QUERY_PROPERTY,
                &query,
                sizeof(query),
                descriptor,
                header.Size,
                &bytesReturned,
                nullptr
            )) {
                CloseHandle(hDevice);
                return "Unavailable";
            }

            CloseHandle(hDevice);

            switch (descriptor->BusType) {
            case BusTypeUsb: return "USB";
            case BusTypeSata: return "SATA";
            case BusTypeNvme: return "NVME";
            case BusTypeAta: return "ATA";
            case BusTypeScsi: return "SCSI";
            case BusTypeSd: return "SD";
            case BusTypeMmc: return "MMC";
            case BusTypeVirtual: return "Virtual";
            case BusTypeFileBackedVirtual: return "File-backed Virtual";
            default: return "Other / Unknown";
            }
            };

        glfwPollEvents();

        // Start Dear ImGui frame
        ImGui_ImplOpenGL3_NewFrame();
        ImGui_ImplGlfw_NewFrame();
        ImGui::NewFrame();

        // Demo window
        ImGui::Begin("Hello, OpenGL 4.6!");
        ImGui::Text("Application average %.3f ms/frame (%.1f FPS)",
            1000.0f / ImGui::GetIO().Framerate, ImGui::GetIO().Framerate);
        ImGui::End();

        // system info
        ImGui::Begin("System Info", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
        if (ImGui::BeginMainMenuBar()) {
            if (ImGui::BeginMenu("File")) {
                if (ImGui::MenuItem("Exit")) {
                    glfwSetWindowShouldClose(window, GLFW_TRUE);
                }
                ImGui::EndMenu();
            }
            ImGui::EndMainMenuBar();
        }
        if (ImGui::BeginTabBar("Tab Bar")) {
            if (ImGui::BeginTabItem("CPU")) {
                ImGui::Text("Logical Processors: %d", logProc);
                ImGui::Text("Architecture: %s", archName.c_str());
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("OS")) {
                ImGui::Text("OS: %ls", g_winVersion.c_str());
                ImGui::Text("Major: %d", osInfo.dwMajorVersion);
                ImGui::Text("Minor: %d", osInfo.dwMinorVersion);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("RAM")) {
                GlobalMemoryStatusEx(&memInfo); // keeps it live
                double totalGB = memInfo.ullTotalPhys / (1024.0 * 1024.0 * 1024.0);
                double availGB = memInfo.ullAvailPhys / (1024.0 * 1024.0 * 1024.0);

                ImGui::Text("Total: %.2f GB", totalGB);
                ImGui::Text("Available: %.2f GB", availGB);
                ImGui::Text("Load: %lu%%", memInfo.dwMemoryLoad);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("GPU")) {
                if (const auto* gpu = GpuManager::Get().GetPrimaryGpu()) {
                    ImGui::Text("GPU: %s", gpu->name.c_str());
                    ImGui::Text("Total VRAM: %zu MB", gpu->dedicatedVramMB);

                    auto appMem = GpuManager::Get().GetLiveMemoryUsage(0);
                    UINT64 sysUsedMB = GpuManager::Get().GetSystemVramUsageMB(0);
                    ImGui::Text("System VRAM Used: %llu / %zu MB", sysUsedMB, gpu->dedicatedVramMB);
                    ImGui::Text("App VRAM used: %llu / %llu MB", appMem.currentUsageMB, appMem.budgetMB);
                }
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Storage")) {
                if (ImGui::BeginTable("Storage", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                    ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingFixedFit)) {
                    ImGui::TableSetupColumn("Drive");
                    ImGui::TableSetupColumn("Info");
                    ImGui::TableSetupColumn("Type");
                    ImGui::TableSetupColumn("Bus");
                    ImGui::TableHeadersRow();

                    for (const auto& drive : detectedDrives) {
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        ImGui::Text("%s", drive.c_str());

                        ImGui::TableNextColumn();
                        auto freeGB = getStorageInfo(drive);
                        if (freeGB.has_value()) {
                            ImGui::Text("Free Disk Space: %.2f GiB", freeGB.value());
                        }
                        else {
                            ImGui::Text("Free Disk Space: Unavailable");
                        }

                        ImGui::TableNextColumn();
                        std::string driveType = getStorageDeviceType(drive);
                        ImGui::Text("%s", driveType.c_str());

                        ImGui::TableNextColumn();
                        ImGui::Text("%s", getStorageBusType(drive).c_str());
                    }
                    ImGui::EndTable();
                }
                ImGui::EndTabItem();
            }
			ImGui::EndTabBar();
        }
        ImGui::End();

        // Render
        ImGui::Render();
        int display_w, display_h;
        glfwGetFramebufferSize(window, &display_w, &display_h);
        glViewport(0, 0, display_w, display_h);
        glClearColor(0.15f, 0.15f, 0.18f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

        glfwSwapBuffers(window);
    }

    // Cleanup
    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();

    glfwDestroyWindow(window);
    glfwTerminate();
    return 0;
}