#include "gui/main_window.hpp"

#include <cstring>
#include <iostream>
#ifndef _WIN32
#include <csignal>
#endif

int main(int argc, char** argv) {
#ifndef _WIN32
    // A closed ffmpeg/ffplay pipe must not take down the GUI.
    std::signal(SIGPIPE, SIG_IGN);
#endif
    nesdr::MainWindow app;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--demo-v3") == 0) app.setDemoV3(true);
        if (std::strcmp(argv[i], "--demo-v4") == 0) app.setDemoV4(true);
        if (std::strcmp(argv[i], "--demo-v5") == 0) app.setDemoV5(true);
        if (std::strcmp(argv[i], "--demo-v6") == 0) app.setDemoV6(true);
    }
    if (!app.init()) {
        std::cerr << "Failed to initialise NESDR Receiver (OpenGL/GLFW window).\n";
        return 1;
    }
    app.run();
    return 0;
}
