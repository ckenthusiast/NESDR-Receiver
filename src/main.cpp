#include "gui/main_window.hpp"

#include <iostream>

int main() {
    nesdr::MainWindow app;
    if (!app.init()) {
        std::cerr << "Failed to initialise NESDR Receiver (OpenGL/GLFW window).\n";
        return 1;
    }
    app.run();
    return 0;
}
