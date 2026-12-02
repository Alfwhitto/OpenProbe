#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"
#include <Windows.h>
#include <map>

#include <iostream>
#include <string>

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
		ImGui::Begin("System Info");
		ImGui::Text("Logical Processors: %d", logProc);
		ImGui::Text("Architecture: %s", archName.c_str());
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