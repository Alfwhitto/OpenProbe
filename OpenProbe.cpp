#ifdef _MSC_VER
#ifdef _DEBUG
#pragma comment(linker, "/SUBSYSTEM:CONSOLE /ENTRY:mainCRTStartup")
#else
#pragma comment(linker, "/SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup")
#endif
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
#include <intrin.h>
#include <optional>
#include <chrono>
#include <utility>

static std::ofstream g_dbg_out;
static std::ofstream g_dbg_err;
static std::ofstream g_dbg_log;
static std::ifstream g_dbg_in;
static std::streambuf* g_original_out_buf = nullptr;
static std::streambuf* g_original_err_buf = nullptr;
static std::streambuf* g_original_log_buf = nullptr;
static std::streambuf* g_original_in_buf = nullptr;
static std::string g_glfwError;
static int g_glfwErrorCode = 0;
static std::string g_startupLogPath;
static std::map<std::string, std::pair<unsigned long long, unsigned long long>> g_repeatedErrors;

static void log_error(const std::string& message) {
    auto [entry, inserted] = g_repeatedErrors.emplace(message, std::make_pair(0ULL, 0ULL));
    ++entry->second.first;
    if (inserted) {
        std::cerr << "[ERROR] " << message << std::endl;
    }
}

static size_t g_cacheStatusLength = 0;

static void log_cache_refresh(const char* cacheName, unsigned long long refreshCount) {
    const std::string status = std::string("[TRACE][CACHE] ") + cacheName + " (" + std::to_string(refreshCount) + "x)";
    std::clog << '\r' << status;
    if (g_cacheStatusLength > status.size()) {
        std::clog << std::string(g_cacheStatusLength - status.size(), ' ');
    }
    std::clog << '\r' << status << std::flush;
    g_cacheStatusLength = status.size();
}

static void flush_repeated_errors() {
    for (auto& [message, counts] : g_repeatedErrors) {
        if (counts.first > counts.second && counts.first > 1) {
            std::cerr << "[ERROR] " << message << " (x" << counts.first << ")" << std::endl;
            counts.second = counts.first;
        }
    }
}

static void log_startup(const std::string& message) {
    std::clog << message << std::endl;

    if (g_startupLogPath.empty()) {
        return;
    }

    std::ofstream log(g_startupLogPath, std::ios::app);
    if (log) {
        log << message << std::endl;
    }
}

static void glfw_error_callback(int error, const char* description) {
    g_glfwErrorCode = error;
    g_glfwError = description ? description : "No error description was provided.";
    log_startup("GLFW error (" + std::to_string(error) + "): " + g_glfwError);
}

static void show_glfw_error(const char* operation) {
    std::string message = std::string("OpenProbe could not ") + operation + ".";
    if (!g_glfwError.empty()) {
        message += "\n\nGLFW error (" + std::to_string(g_glfwErrorCode) + "): " + g_glfwError;
    }
    else {
        message += "\n\nGLFW did not provide an error description.";
    }
    if (!g_startupLogPath.empty()) {
        message += "\n\nStartup log: " + g_startupLogPath;
    }

    std::cerr << "[ERROR] " << message << std::endl;
    log_startup("Startup failure: " + message);
    MessageBoxA(nullptr, message.c_str(), "OpenProbe - OpenGL Error", MB_OK | MB_ICONERROR);
}

static void attach_debug_console() {
    if (!AttachConsole(ATTACH_PARENT_PROCESS)) {
        DWORD attachError = GetLastError();
        if (attachError != ERROR_ACCESS_DENIED && !AllocConsole()) {
            DWORD allocError = GetLastError();
            std::cerr << "[ERROR] Could not attach to the parent console or create a debug console. AttachConsole error="
                << attachError << ", AllocConsole error=" << allocError << std::endl;
            log_startup("Could not attach to or create a debug console.");
            return;
        }
    }

    g_original_out_buf = std::cout.rdbuf();
    g_original_err_buf = std::cerr.rdbuf();
    g_original_log_buf = std::clog.rdbuf();
    g_original_in_buf = std::cin.rdbuf();

    g_dbg_out.open("CONOUT$");
    g_dbg_err.open("CONOUT$");
    g_dbg_log.open("CONOUT$");
    g_dbg_in.open("CONIN$");

    if (g_dbg_out.is_open()) {
        std::cout.rdbuf(g_dbg_out.rdbuf());
    }
    else {
        std::cerr << "[ERROR] Could not open CONOUT$ for std::cout." << std::endl;
    }
    if (g_dbg_err.is_open()) {
        std::cerr.rdbuf(g_dbg_err.rdbuf());
    }
    else {
        std::cerr << "[ERROR] Could not open CONOUT$ for std::cerr." << std::endl;
    }
    if (g_dbg_log.is_open()) {
        std::clog.rdbuf(g_dbg_log.rdbuf());
    }
    else {
        std::cerr << "[ERROR] Could not open CONOUT$ for std::clog." << std::endl;
    }
    if (g_dbg_in.is_open()) {
        std::cin.rdbuf(g_dbg_in.rdbuf());
    }
    else {
        std::cerr << "[ERROR] Could not open CONIN$ for std::cin." << std::endl;
    }
}

static void restore_debug_streams() {
    std::cout.flush();
    std::cerr.flush();
    std::clog.flush();

    if (g_original_out_buf) {
        std::cout.rdbuf(g_original_out_buf);
    }
    if (g_original_err_buf) {
        std::cerr.rdbuf(g_original_err_buf);
    }
    if (g_original_log_buf) {
        std::clog.rdbuf(g_original_log_buf);
    }
    if (g_original_in_buf) {
        std::cin.rdbuf(g_original_in_buf);
    }

    g_dbg_out.close();
    g_dbg_err.close();
    g_dbg_log.close();
    g_dbg_in.close();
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
    const bool debugEnabled = has_debug_flag(argc, argv);
    if (debugEnabled) {
        attach_debug_console();
        std::clog << "[TRACE] Entering main; argc=" << argc << std::endl;
    }
    else {
        std::clog.setstate(std::ios::failbit);
    }

    char tempPath[MAX_PATH] = {};
    DWORD tempPathLength = GetTempPathA(MAX_PATH, tempPath);
    std::clog << "[TRACE] GetTempPathA returned " << tempPathLength << ": " << tempPath << std::endl;
    if (tempPathLength > 0 && tempPathLength < MAX_PATH) {
        g_startupLogPath = tempPath;
        if (g_startupLogPath.back() != '\\' && g_startupLogPath.back() != '/') {
            g_startupLogPath += '\\';
        }
        g_startupLogPath += "OpenProbe-startup.log";
        std::clog << "[TRACE] Startup log path: " << g_startupLogPath << std::endl;
    }
    else {
        std::cerr << "[ERROR] Could not determine a valid temporary directory; file logging is unavailable. GetLastError=" << GetLastError() << std::endl;
    }

    if (!g_startupLogPath.empty()) {
        std::ofstream log(g_startupLogPath, std::ios::trunc);
        if (log) {
            log << "OpenProbe entered main." << std::endl;
            std::clog << "[TRACE] Opened startup log for a new run." << std::endl;
        }
        else {
            std::cerr << "[ERROR] Could not create startup log at " << g_startupLogPath << std::endl;
        }
    }

    std::clog << "[LOG] Console output is active; main started." << std::endl;
    std::clog << "[TRACE] Registering GLFW error callback." << std::endl;
    glfwSetErrorCallback(glfw_error_callback);
    std::clog << "[TRACE] Calling glfwInit()." << std::endl;
    if (!glfwInit()) {
        std::cerr << "[ERROR] glfwInit() failed." << std::endl;
        show_glfw_error("initialize GLFW");
        return -1;
    }
    log_startup("GLFW initialized.");

    // get the system information
	SYSTEM_INFO sysInfo{};
	std::clog << "[TRACE] Calling GetNativeSystemInfo()." << std::endl;
	GetNativeSystemInfo(&sysInfo);
	DWORD logProc = sysInfo.dwNumberOfProcessors;
	DWORD procArchDword = sysInfo.wProcessorArchitecture;
	std::clog << "[LOG] Logical processors: " << logProc << "; processor architecture code=" << procArchDword << std::endl;
	std::string archName = (std::map<DWORD, std::string>{
		{ PROCESSOR_ARCHITECTURE_AMD64, "x64" },
		{ PROCESSOR_ARCHITECTURE_ARM64, "ARM64" },
		{ PROCESSOR_ARCHITECTURE_INTEL, "x86" }
	})[procArchDword];

	// Optional fallback if it wasn't one of the 3 above
	if (archName.empty()) {
        archName = "Unknown";
        std::cerr << "[WARN] Unrecognized processor architecture code=" << procArchDword << std::endl;
    }

    std::clog << "[LOG] Architecture: " << archName << std::endl;

    RTL_OSVERSIONINFOW osInfo = { sizeof(osInfo) };
    typedef NTSTATUS(WINAPI* RtlGetVersionPtr)(PRTL_OSVERSIONINFOW);
    if (HMODULE hMod = GetModuleHandleW(L"ntdll.dll")) {
        std::clog << "[TRACE] ntdll.dll handle=" << hMod << std::endl;
        if (auto RtlGetVersion = (RtlGetVersionPtr)GetProcAddress(hMod, "RtlGetVersion")) {
            std::clog << "[TRACE] Calling RtlGetVersion()." << std::endl;
            NTSTATUS status = RtlGetVersion(&osInfo);
            std::clog << "[TRACE] RtlGetVersion status=" << status << ", version=" << osInfo.dwMajorVersion << "." << osInfo.dwMinorVersion << ", build=" << osInfo.dwBuildNumber << std::endl;
        }
        else {
            std::cerr << "[ERROR] GetProcAddress(RtlGetVersion) failed. GetLastError=" << GetLastError() << std::endl;
        }
    }
    else {
        std::cerr << "[ERROR] GetModuleHandleW(ntdll.dll) failed. GetLastError=" << GetLastError() << std::endl;
    }

    // ram info
    MEMORYSTATUSEX memInfo = { sizeof(memInfo) };
    std::clog << "[TRACE] Calling GlobalMemoryStatusEx() for initial memory snapshot." << std::endl;
    if (!GlobalMemoryStatusEx(&memInfo)) {
        std::cerr << "[ERROR] Initial GlobalMemoryStatusEx() failed. GetLastError=" << GetLastError() << std::endl;
    }
    else {
        std::clog << "[LOG] Physical memory total=" << memInfo.ullTotalPhys << " bytes, available=" << memInfo.ullAvailPhys << " bytes, load=" << memInfo.dwMemoryLoad << "%" << std::endl;
    }

    auto getComputerName = []() {
        DWORD size = 0;
        GetComputerNameExA(ComputerNameNetBIOS, nullptr, &size);

        std::vector<char> buffer(size);

        if (!GetComputerNameExA(ComputerNameNetBIOS, buffer.data(), &size)) {
            log_error("GetComputerNameExA() failed. GetLastError=" + std::to_string(GetLastError()));
        }
        else {
            std::clog << "[LOG] Computer Name: " << buffer.data() << std::endl;
        }
    };

    auto getCpuBrand = []() {
        int info[4] = {0};
        __cpuid(info, 0x80000000);
        if (static_cast<unsigned int>(info[0]) < 0x80000004) {
            return std::string{};
        }

        char brand[49] = {0};
        for (int i = 0; i < 3; ++i) {
            __cpuid(info, 0x80000002 + i);
            std::memcpy(brand + i * 16, info, sizeof(info));
        }
        return std::string(brand);
    };

    std::string cpuBrand = std::string(getCpuBrand());
    std::clog << "[LOG] CPU: " << cpuBrand << std::endl;

    std::string currentDrive;
    std::string currentDrive1;
	std::string currentDrive2;

	// Request OpenGL 3.3 Core, which is supported by a wider range of drivers.
	std::clog << "[TRACE] Configuring GLFW for OpenGL 3.3 core profile." << std::endl;
	glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);
	glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 3);
	glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);

	g_glfwError.clear();
	g_glfwErrorCode = 0;
	std::clog << "[TRACE] Creating 1280x720 OpenGL window." << std::endl;
	GLFWwindow* window = glfwCreateWindow(1280, 720, "OpenProbe DEVELOPMENT BUILD", nullptr, nullptr); // Create a windowed mode window and its OpenGL context
	if (!window) {
		std::cerr << "[ERROR] Failed to create the OpenGL window and context." << std::endl;
		show_glfw_error("create the OpenGL window and context");
		glfwTerminate();
		return -1;
	}
	log_startup("OpenGL window and context created.");
	std::clog << "[TRACE] Making OpenGL context current and enabling vsync." << std::endl;
	glfwMakeContextCurrent(window);
	glfwSwapInterval(1); // Enable vsync

	std::clog << "[TRACE] Loading OpenGL function pointers." << std::endl;
	if (!gladLoadGL((GLADloadfunc)glfwGetProcAddress)) {
		const std::string message = "OpenProbe created the window, but failed to load OpenGL functions.\n\nStartup log: " + g_startupLogPath;
		std::cerr << "[ERROR] Failed to load OpenGL functions." << std::endl;
		log_startup("Startup failure: " + message);
		MessageBoxA(nullptr, message.c_str(), "OpenProbe - OpenGL Error", MB_OK | MB_ICONERROR);
		glfwDestroyWindow(window);
		glfwTerminate();
		return -1;
	}
	log_startup("OpenGL functions loaded.");
	std::clog << "[LOG] OpenGL version=" << reinterpret_cast<const char*>(glGetString(GL_VERSION))
		<< ", renderer=" << reinterpret_cast<const char*>(glGetString(GL_RENDERER))
		<< ", vendor=" << reinterpret_cast<const char*>(glGetString(GL_VENDOR)) << std::endl;

	// Setup Dear ImGui context and stuff
	std::clog << "[TRACE] Checking ImGui version and creating context." << std::endl;
	IMGUI_CHECKVERSION();
	ImGui::CreateContext();
	ImGui::StyleColorsDark();
	std::clog << "[LOG] ImGui context created and dark style applied." << std::endl;

	// Setup Platform/Renderer backends
	std::clog << "[TRACE] Initializing ImGui GLFW backend." << std::endl;
	if (!ImGui_ImplGlfw_InitForOpenGL(window, true)) {
		const std::string message = "OpenProbe created the window, but failed to initialize the GLFW interface.\n\nStartup log: " + g_startupLogPath;
		std::cerr << "[ERROR] Failed to initialize the GLFW ImGui backend." << std::endl;
		log_startup("Startup failure: " + message);
		MessageBoxA(nullptr, message.c_str(), "OpenProbe - Startup Error", MB_OK | MB_ICONERROR);
		ImGui::DestroyContext();
		glfwDestroyWindow(window);
		glfwTerminate();
		return -1;
	}
	std::clog << "[TRACE] Initializing ImGui OpenGL backend with GLSL #version 330." << std::endl;
	if (!ImGui_ImplOpenGL3_Init("#version 330")) {
		const std::string message = "OpenProbe created the window, but failed to initialize the OpenGL renderer.\n\nStartup log: " + g_startupLogPath;
		std::cerr << "[ERROR] Failed to initialize the OpenGL ImGui backend." << std::endl;
		log_startup("Startup failure: " + message);
		MessageBoxA(nullptr, message.c_str(), "OpenProbe - Startup Error", MB_OK | MB_ICONERROR);
		ImGui_ImplGlfw_Shutdown();
		ImGui::DestroyContext();
		glfwDestroyWindow(window);
		glfwTerminate();
		return -1;
	}
	std::clog << "[LOG] ImGui GLFW and OpenGL backends initialized." << std::endl;

	char buf[256] = "";
	std::string last_buf;
	unsigned long long frameNumber = 0;

	struct StorageDriveInfo {
		std::string name;
		std::optional<double> freeGB;
		std::string type;
		std::string bus;
	};

	std::vector<StorageDriveInfo> storageDrives;
	SYSTEMTIME st{}, lt{};
	auto lastClockRefresh = std::chrono::steady_clock::now();
	auto lastRamRefresh = lastClockRefresh;
	auto lastGpuRefresh = lastClockRefresh;
	auto lastStorageRefresh = lastClockRefresh;
	bool clockNeedsRefresh = true;
	bool ramNeedsRefresh = true;
	bool gpuNeedsRefresh = true;
	bool storageNeedsRefresh = true;
	unsigned long long clockRefreshCount = 0;
	unsigned long long ramRefreshCount = 0;
	unsigned long long gpuRefreshCount = 0;
	unsigned long long storageRefreshCount = 0;
	const GpuDetails* cachedGpu = nullptr;
	GpuMemoryUsage cachedGpuMemory{};
	UINT64 cachedSystemVramUsageMB = 0;

	while (!glfwWindowShouldClose(window)) { // basically just int main but glfw and stuff
		++frameNumber;
		const auto now = std::chrono::steady_clock::now();

		if (clockNeedsRefresh || now - lastClockRefresh >= std::chrono::seconds(1)) {
			GetSystemTime(&st);
			GetLocalTime(&lt);
			lastClockRefresh = now;
			clockNeedsRefresh = false;
			log_cache_refresh("Clock", ++clockRefreshCount);
		}

		// Storage probes are run only when the Storage tab is open.

        auto getStorageInfo = [](const std::string& drive) -> std::optional<double> {
            ULARGE_INTEGER freeBytes{};
            BOOL result = GetDiskFreeSpaceExA(drive.c_str(), &freeBytes, nullptr, nullptr);

            if (result != 0) {
                double freeGB = static_cast<double>(freeBytes.QuadPart)
                    / (1024.0 * 1024.0 * 1024.0);
                return freeGB;
            }
            log_error("GetDiskFreeSpaceExA(" + drive + ") failed. GetLastError=" + std::to_string(GetLastError()));
            return std::nullopt;
            };

        // storage device type
        auto getStorageDeviceType = [](const std::string& drive) -> std::string {
            UINT type = GetDriveTypeA(drive.c_str());
            if (type == DRIVE_UNKNOWN || type == DRIVE_NO_ROOT_DIR) {
                log_error("Could not resolve drive type for " + drive + ". Return code=" + std::to_string(type));
            }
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
                log_error("CreateFileA(" + devicePath + ") failed. GetLastError=" + std::to_string(GetLastError()));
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
                DWORD error = GetLastError();
                log_error("DeviceIoControl(header) failed for " + drive + ". GetLastError=" + std::to_string(error));
                if (!CloseHandle(hDevice)) {
                    log_error("CloseHandle failed. GetLastError=" + std::to_string(GetLastError()));
                }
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
                DWORD error = GetLastError();
                log_error("DeviceIoControl(descriptor) failed for " + drive + ". GetLastError=" + std::to_string(error));
                if (!CloseHandle(hDevice)) {
                    log_error("CloseHandle failed. GetLastError=" + std::to_string(GetLastError()));
                }
                return "Unavailable";
            }
            if (!CloseHandle(hDevice)) {
                log_error("CloseHandle failed. GetLastError=" + std::to_string(GetLastError()));
            }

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
        ImGui::Begin("OpenProbe DEVELOPMENT BUILD");
        ImGui::Text("Application average %.3f ms/frame (%.1f FPS)",
            1000.0f / ImGui::GetIO().Framerate, ImGui::GetIO().Framerate);
        ImGui::Text("System time: %02d:%02d:%02d",
            st.wHour,
            st.wMinute,
            st.wSecond
        );
        ImGui::Text("Local time: %02d:%02d:%02d",
            lt.wHour,
            lt.wMinute,
            lt.wSecond
        );
        ImGui::End();

        // system info
        ImGui::Begin("System Info", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
        if (ImGui::BeginMainMenuBar()) {
            if (ImGui::BeginMenu("File")) {
                if (ImGui::MenuItem("Exit")) {
                    std::clog << "[EVENT] Exit menu item selected; requesting window close." << std::endl;
                    glfwSetWindowShouldClose(window, GLFW_TRUE);
                }
                ImGui::EndMenu();
            }
            ImGui::EndMainMenuBar();
        }
        if (ImGui::BeginTabBar("Tab Bar")) {
            if (ImGui::BeginTabItem("CPU")) {
                ImGui::Text("Processor name: %s", cpuBrand.c_str());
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
                if (ramNeedsRefresh || now - lastRamRefresh >= std::chrono::seconds(1)) {
                    if (!GlobalMemoryStatusEx(&memInfo)) {
                        log_error("GlobalMemoryStatusEx() failed. GetLastError=" + std::to_string(GetLastError()));
                    }
                    else {
                        log_cache_refresh("RAM", ++ramRefreshCount);
                    }
                    lastRamRefresh = now;
                    ramNeedsRefresh = false;
                }
                double totalGB = memInfo.ullTotalPhys / (1024.0 * 1024.0 * 1024.0);
                double availGB = memInfo.ullAvailPhys / (1024.0 * 1024.0 * 1024.0);

                ImGui::Text("Total: %.2f GB", totalGB);
                ImGui::Text("Available: %.2f GB", availGB);
                ImGui::Text("Load: %lu%%", memInfo.dwMemoryLoad);
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("GPU")) {
                if (gpuNeedsRefresh || now - lastGpuRefresh >= std::chrono::seconds(1)) {
                    auto& gpuManager = GpuManager::Get();
                    cachedGpu = gpuManager.GetPrimaryGpu();
                    if (cachedGpu) {
                        cachedGpuMemory = gpuManager.GetLiveMemoryUsage();
                        cachedSystemVramUsageMB = gpuManager.GetSystemVramUsageMB();
                        log_cache_refresh("GPU", ++gpuRefreshCount);
                    }
                    else {
                        log_error("No primary GPU adapter was detected.");
                    }
                    lastGpuRefresh = now;
                    gpuNeedsRefresh = false;
                }
                if (cachedGpu) {
                    ImGui::Text("GPU: %s", cachedGpu->name.c_str());
                    ImGui::Text("Total VRAM: %zu MB", cachedGpu->dedicatedVramMB);
                    ImGui::Text("System VRAM Used: %llu / %zu MB", cachedSystemVramUsageMB, cachedGpu->dedicatedVramMB);
                    ImGui::Text("App VRAM used: %llu / %llu MB", cachedGpuMemory.currentUsageMB, cachedGpuMemory.budgetMB);
                }
                ImGui::EndTabItem();
            }
            if (ImGui::BeginTabItem("Storage")) {
                if (storageNeedsRefresh || now - lastStorageRefresh >= std::chrono::seconds(5)) {
                    DWORD drives = GetLogicalDrives();
                    if (drives == 0) {
                        log_error("GetLogicalDrives() failed. GetLastError=" + std::to_string(GetLastError()));
                    }
                    else {
                        std::vector<StorageDriveInfo> refreshedDrives;
                        for (char letter = 'A'; letter <= 'Z'; ++letter) {
                            if (drives & (1u << (letter - 'A'))) {
                                StorageDriveInfo drive;
                                drive.name = std::string(1, letter) + ":\\";
                                drive.freeGB = getStorageInfo(drive.name);
                                drive.type = getStorageDeviceType(drive.name);
                                drive.bus = getStorageBusType(drive.name);
                                refreshedDrives.push_back(std::move(drive));
                            }
                        }
                        storageDrives = std::move(refreshedDrives);
                        log_cache_refresh("Storage", ++storageRefreshCount);
                    }
                    lastStorageRefresh = now;
                    storageNeedsRefresh = false;
                }
                if (ImGui::BeginTable("Storage", 4, ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg |
                    ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingFixedFit)) {
                    ImGui::TableSetupColumn("Drive");
                    ImGui::TableSetupColumn("Info");
                    ImGui::TableSetupColumn("Type");
                    ImGui::TableSetupColumn("Bus");
                    ImGui::TableHeadersRow();

                    for (const auto& drive : storageDrives) {
                        ImGui::TableNextRow();
                        ImGui::TableNextColumn();
                        ImGui::Text("%s", drive.name.c_str());

                        ImGui::TableNextColumn();
                        if (drive.freeGB.has_value()) {
                            ImGui::Text("Free Disk Space: %.2f GiB", drive.freeGB.value());
                        }
                        else {
                            ImGui::Text("Free Disk Space: Unavailable");
                        }

                        ImGui::TableNextColumn();
                        ImGui::Text("%s", drive.type.c_str());

                        ImGui::TableNextColumn();
                        ImGui::Text("%s", drive.bus.c_str());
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
        int display_w = 0, display_h = 0;
        glfwGetFramebufferSize(window, &display_w, &display_h);
        glViewport(0, 0, display_w, display_h);
        glClearColor(0.15f, 0.15f, 0.18f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        GLenum glError = GL_NO_ERROR;
        while ((glError = glGetError()) != GL_NO_ERROR) {
            log_error("OpenGL glGetError()=0x" + std::to_string(glError));
        }

        glfwSwapBuffers(window);
    }
    if (g_cacheStatusLength > 0) {
        std::clog << std::endl;
    }
    flush_repeated_errors();
    std::clog << "[LOG] Window close requested after " << frameNumber << " rendered frames." << std::endl;

    // Cleanup
    std::clog << "[TRACE] Shutting down ImGui OpenGL backend." << std::endl;
    ImGui_ImplOpenGL3_Shutdown();
    std::clog << "[TRACE] Shutting down ImGui GLFW backend." << std::endl;
    ImGui_ImplGlfw_Shutdown();
    std::clog << "[TRACE] Destroying ImGui context." << std::endl;
    ImGui::DestroyContext();

    log_startup("OpenProbe shutdown complete.");
    std::clog << "[TRACE] Destroying GLFW window." << std::endl;
    glfwDestroyWindow(window);
    std::clog << "[TRACE] Terminating GLFW." << std::endl;
    glfwTerminate();
    std::clog << "[TRACE] GLFW terminated; restoring debug console streams." << std::endl;
    restore_debug_streams();
    return 0;
}