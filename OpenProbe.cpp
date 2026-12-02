#include <glad/gl.h>
#include <GLFW/glfw3.h>

#include "imgui.h"
#include "imgui_impl_glfw.h"
#include "imgui_impl_opengl3.h"

#include <iostream>
#include <string>

int main() {
    if (!glfwInit()) return -1;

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

	while (!glfwWindowShouldClose(window)) { // basically just int main but we dont do that cuz we use glfw and stuff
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

        // idk man im gonna try and make a window.
        ImGui::Begin("Window");
        ImGui::Text("Something is happening here");
        if (ImGui::Button("Thing")) {
            std::cout << "Button pressed!" << std::endl;
        }
		ImGui::InputText("string", buf, IM_ARRAYSIZE(buf));
        if (buf != last_buf) {
            system("cls");
            std::cout << buf << std::endl;
            last_buf = buf;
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