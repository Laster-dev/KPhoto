#include "app/crash_handler.hpp"
#include "app/photo_app.hpp"

int main(int argc, char** argv) {
    kphoto::install_crash_handler();
    kphoto::PhotoApp app;
    return app.run(argc, argv);
}
