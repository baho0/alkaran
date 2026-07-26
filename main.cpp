#include <iostream>
#include <exception>
#include "src/ApplicationManager.h"

int main(int argc, char* argv[]){
    // Son savunma hatti: buraya kadar ulasan bir exception'in std::terminate ile
    // "terminate called after throwing..." seklinde cokmesini engeller.
    try {
        ApplicationManager app;
        app.run();
    } catch (const std::exception& e) {
        std::cerr << "Alkaran: fatal error: " << e.what() << "\n";
        return 1;
    } catch (...) {
        std::cerr << "Alkaran: fatal unknown error\n";
        return 1;
    }
    return 0;
}
