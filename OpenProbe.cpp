#include <Windows.h>
#include <glad/gl.h>
#include <GLFW/glfw3.h>
#include <dxgi1_6.h>
#include <iostream>
#include <string>
#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include <map>
#include "GpuInfo.h"
#include <fileapi.h>
#include <optional>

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

int main() {
    if (!glfwInit()) return -1;

    // get the system information
    SYSTEM_INFO sysInfo;
	GetNativeSystemInfo(&sysInfo);
	DWORD logProc = sysInfo.dwNumberOfProcessors;
    DWORD procArchDword = sysInfo.wProcessorArchitecture;
    std::cout << "Logical processors: " << logProc << std::endl;
    std::string archName = std::map<DWORD, std::string>{
        { PROCESSOR_ARCHITECTURE_AMD64, "x64" },
        { PROCESSOR_ARCHITECTURE_ARM64, "ARM64" },
        { PROCESSOR_ARCHITECTURE_INTEL, "x86" }
    } [procArchDword] ;

    // Optional fallback if it wasn't one of the 3 above
    if (archName.empty()) archName = "Unknown";

    std::cout << "Architecture: " << archName << "\n";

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

    // storage info

    auto getStorageInfo = []() -> std::optional<std::string> {
        ULARGE_INTEGER freeBytes{};
        BOOL result = GetDiskFreeSpaceExA(nullptr, &freeBytes, nullptr, nullptr);

        if (result != 0) {
            double freeGB = static_cast<double>(freeBytes.QuadPart) / (1024.0 * 1024.0 * 1024.0);
            ImGui::Text("Free Disk Space: %.2f GiB", freeGB);
        }
        else {
            ImGui::Text("Failed to retrieve disk space information.");
        }
        return std::nullopt;
    };

    // storage device type
    auto getStorageDeviceType = []() {
        UINT type = GetDriveTypeA(nullptr);
        switch (type) {
            case DRIVE_REMOVABLE:
                ImGui::Text("Drive Type: Removable");
                break;
            case DRIVE_FIXED:
                ImGui::Text("Drive Type: Fixed");
                break;
                case DRIVE_REMOTE:
                ImGui::Text("Drive Type: Network");
                break;
            case DRIVE_CDROM:
                ImGui::Text("Drive Type: CD-ROM");
                break;
            case DRIVE_RAMDISK:
                ImGui::Text("Drive Type: RAM Disk");
                break;
            default:
                ImGui::Text("Drive Type: Unknown");
                break;
        }
    };

    // volume info

	auto getVolumeInfo = [](const std::string& path) -> std::optional<std::string> {
		char volumeName[MAX_PATH + 1] = { 0 };
		char fileSystemName[MAX_PATH + 1] = { 0 };
		DWORD serialNumber = 0;
		DWORD maxComponentLength = 0;
		DWORD fileSystemFlags = 0;
		if (GetVolumeInformationA(
			path.c_str(),
			volumeName,
			sizeof(volumeName),
			&serialNumber,
			&maxComponentLength,
			&fileSystemFlags,
			fileSystemName,
			sizeof(fileSystemName))) {
			return std::string(volumeName);
		}
		return std::nullopt; // Return empty optional if failed
		};


    std::string currentDrive;

    // OpenGL 4.6 Core
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
	glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 6);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

	GLFWwindow* window = glfwCreateWindow(1280, 720, "OpenGL 4.6 + ImGui", nullptr, nullptr); // Create a windowed mode window and its OpenGL context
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
        
        // get drive name

        DWORD drives = GetLogicalDrives();

        for (char letter = 'A'; letter <= 'Z'; letter++) {
            if (drives & (1 << (letter - 'A'))) {
                currentDrive = std::string(1, letter) + ":\\";
                break;
            }
        }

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
                getStorageInfo();
                ImGui::Text("Current Drive: %s", currentDrive.c_str());
				getStorageDeviceType();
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