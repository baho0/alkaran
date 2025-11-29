#include "ConnectionManager.h"

using namespace mavsdk;

bool ConnectionManager::connect(Mavsdk& mavsdk) {
    
    auto connection_result = mavsdk.add_any_connection(this->connection_url);
    if (connection_result != ConnectionResult::Success) {
        std::cerr << "Connection failed: " << connection_result << "\n";
    }
    while (mavsdk.systems().empty()) {
        std::this_thread::sleep_for(std::chrono::seconds(1));
        std::cout << "Waiting for system...\n";
    }
    std::cout << "Connected!\n";
    bus.publish(DroneConnectedEvent{mavsdk.systems().at(0)->get_system_id()});
    isConnected = true;
    return isConnected;
}