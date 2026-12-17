cmake_minimum_required(VERSION 3.15)

project(MarsRoverSim)



# Use modern C++17

set(CMAKE_CXX_STANDARD 17)

set(CMAKE_CXX_STANDARD_REQUIRED ON)



# 1. CRITICAL FOR M4 MACS: Tell CMake where Homebrew installs its packages

list(APPEND CMAKE_PREFIX_PATH "/opt/homebrew")



# 2. Find external packages (GLFW, GLM, Apple's OpenGL Framework, and Assimp)

find_package(glfw3 REQUIRED)

find_package(glm REQUIRED)

find_package(OpenGL REQUIRED)

find_package(assimp REQUIRED)



# 3. Define all source files to compile (pure ASCII spaces, no non-breaking spaces)

set(SOURCES

    main.cpp

    glad/src/glad.c

    imgui/imgui.cpp

    imgui/imgui_draw.cpp

    imgui/imgui_tables.cpp

    imgui/imgui_widgets.cpp

    imgui/imgui_demo.cpp

    imgui/backends/imgui_impl_glfw.cpp

    imgui/backends/imgui_impl_opengl3.cpp

)



# 4. Create the executable

add_executable(${PROJECT_NAME} ${SOURCES})



# 5. Tell the compiler where to find the header files (#include <...>)

target_include_directories(${PROJECT_NAME} PRIVATE

    ${CMAKE_CURRENT_SOURCE_DIR}

    glad/include

    imgui

    imgui/backends

)



# 6. Link everything together

target_link_libraries(${PROJECT_NAME} PRIVATE

    glfw

    glm::glm

    OpenGL::GL

    assimp::assimp

)



# 7. Auto-copy assets (models/Perseverance.glb and mars.jpg) into the build directory

# so running ./MarsRoverSim from inside build/ always finds your 3D model and texture

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/models")

    file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/models" DESTINATION "${CMAKE_CURRENT_BINARY_DIR}")

endif()



if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/mars.jpg")

    file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/mars.jpg" DESTINATION "${CMAKE_CURRENT_BINARY_DIR}")

endif()

